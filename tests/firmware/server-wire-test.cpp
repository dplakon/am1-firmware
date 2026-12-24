#include <CapturedSerial.h>
#include "../../MessageReceiver.h"
#include "../../MessageUploader.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

using std::filesystem::path;
using std::string;
const string testCredential(64, 'a');

string readExample(const path& file) {
  std::ifstream input(file, std::ios::binary);
  if (!input) throw std::runtime_error("Cannot open " + file.string());
  return string(std::istreambuf_iterator<char>(input), {});
}

am1app::Allowlist readSnapshot(const path& file) {
  const string json = readExample(file);
  am1app::Allowlist contacts;
  am1app::SnapshotEnvelope envelope;
  auto error = am1app::parseSnapshotAllowlist({json.data(), json.data() + json.size()}, envelope, contacts);
  assert(error == am1app::AllowlistError::None);
  // The producer uses two reciprocal households, each with one linked Box.
  assert(contacts.entryCount == 1 && contacts.boxCount == 1);
  return contacts;
}

void checkSend(const string& accepted, const string& wav, const string& key,
               const char* senderDevice, const char* recipientOwner) {
  const int recordingNumber = std::stoi(key.substr(37, key.rfind('-') - 37));
  am1::Message draft;
  draft.id = recordingNumber;
  am1store::pathFor(draft.id, draft.path, sizeof(draft.path));
  File file = SD.open(draft.path, FILE_WRITE);
  assert(file.write(reinterpret_cast<const uint8_t*>(wav.data()), wav.size()) == wav.size());
  file.close();

  am1message::TransferBuffers buffers{};
  MessageUploader uploader{buffers};
  scripted::response = accepted;
  assert(uploader.begin(draft, senderDevice, testCredential.c_str(), recipientOwner, 0));
  for (uint32_t now = 1; now <= am1audio::transferTimeoutMs && !uploader.finished(); ++now)
    uploader.service(now);
  assert(uploader.delivered() && scripted::requests.size() == 1);
  const string& request = scripted::requests.back();
  assert(request.find("POST /api/device/box/messages HTTP/1.1\r\n") == 0);
  assert(request.find("\r\nX-AM1-Device: " + string(senderDevice) + "\r\n") != string::npos);
  assert(request.find("\r\nX-AM1-To: " + string(recipientOwner) + "\r\n") != string::npos);
  assert(request.find("\r\nIdempotency-Key: " + key + "\r\n") != string::npos);
  assert(request.substr(request.find("\r\n\r\n") + 4) == wav);
}

struct RecipientBox {
  const char* deviceId;
  am1::Experience device;
  ContactBook contacts;
  Storage storage;
  am1message::TransferBuffers buffers{};
  MessageReceiver receiver{buffers};
  uint32_t now = 0;

  explicit RecipientBox(const char* uuid) : deviceId(uuid) {
    assert(storage.begin(device) && contacts.begin(uuid));
  }
  void exchange(const string& response, const string& expectedRequestLine) {
    scripted::response = response;
    const auto previousRequests = scripted::requests.size();
    const auto started = now;
    do {
      receiver.service(++now, device, storage, contacts, true, deviceId, testCredential.c_str());
    } while (receiver.busy() && now - started <= am1audio::transferTimeoutMs);
    assert(!receiver.busy() && !*receiver.error() && scripted::requests.size() == previousRequests + 1);
    const string& request = scripted::requests.back();
    assert(request.find(expectedRequestLine + " HTTP/1.1\r\n") == 0);
    assert(request.find("\r\nX-AM1-Device: " + string(deviceId) + "\r\n") != string::npos);
  }
  void checkSaved(const char* filename, const am1message::Response& delivery, const string& wav) {
    const auto message = storage.byPath(filename);
    assert(message && device.count == 1 && message->duration == delivery.duration);
    const int slot = contacts.find(delivery.sender);
    assert(slot > 0 && message->contact == slot && device.historyCount(slot) == 1);
    assert(device.unreadFor(slot) == 1);
    const auto& bytes = SD.files.at(filename)->bytes;
    assert(string(bytes.begin(), bytes.end()) == wav);
  }
};

int main(int argc, char** argv) {
  assert(argc == 2);
  const path directory = argv[1];
  const auto senderContacts = readSnapshot(directory / "sender.json");
  const auto recipientContacts = readSnapshot(directory / "recipient.json");
  const string poll = readExample(directory / "polled.http");
  const auto split = poll.find("\r\n\r\n");
  assert(split != string::npos);
  string headers = poll.substr(0, split + 4);
  const string wav = poll.substr(split + 4);
  am1message::Response delivery;
  assert(am1message::parseResponse(headers.data(), am1message::Operation::Poll, delivery));
  assert(delivery.status == 200 && delivery.length == wav.size());
  const string key = delivery.key;
  assert(readExample(directory / "sender-key.txt") == key + "\n");
  const string senderDevice = key.substr(0, 36);
  const auto sender = recipientContacts.findBox(senderDevice.c_str());
  assert(sender && string(sender->userId) == delivery.sender);
  const char* recipientDevice = senderContacts.boxIds[0];
  const auto recipient = senderContacts.findBox(recipientDevice);
  assert(recipient);
  checkSend(readExample(directory / "accepted.http"), wav, key, senderDevice.c_str(), recipient->userId);

  SD.files.clear(); // Switch from the sender card to a separate recipient card.
  char filename[64];
  assert(am1receive::messagePath(delivery.key, filename));
  const string pollRequest = "GET /api/device/box/messages/next";
  {
    RecipientBox box(recipientDevice);
    // Fill every slot except the last with archived owners before first delivery.
    const auto archiveContact = [&](int index) {
      const string previous = R"({"allowlist":[{"userId":"archived-)" + std::to_string(index) +
          R"(","displayName":"Archived","phoneNumbers":[],"boxDeviceIds":[]}]})";
      am1app::Allowlist archived;
      assert(am1app::parseAllowlistPayload({previous.data(), previous.data() + previous.size()}, archived)
             == am1app::AllowlistError::None);
      return box.contacts.apply(&archived, box.device);
    };
    const int last = am1::Experience::contactCapacity - 1;
    for (int i = 0; i < last; ++i) assert(archiveContact(i) == 0);
    assert(box.contacts.apply(&recipientContacts, box.device) == 0);
    assert(box.contacts.find(delivery.sender) == last);
    assert(archiveContact(last) == 1);
    assert(box.contacts.find("archived-0") == 0);
    assert(box.contacts.apply(&recipientContacts, box.device) == 0);
    box.exchange(poll, pollRequest);
    box.checkSaved(filename, delivery, wav);
  } // Power loss after durable save, before sending the ACK.
  RecipientBox restarted(recipientDevice);
  assert(restarted.contacts.apply(&recipientContacts, restarted.device) == 0);
  restarted.checkSaved(filename, delivery, wav);
  assert(restarted.contacts.find(delivery.sender) == am1::Experience::contactCapacity - 1);
  restarted.exchange(readExample(directory / "replayed.http"), pollRequest);
  restarted.checkSaved(filename, delivery, wav);
  restarted.exchange(readExample(directory / "acknowledged.http"), "POST /api/device/box/messages/" + key + "/ack");
  std::cout << "Server direct-message wire passed: two snapshots, send receipt, " << wav.size()
            << " WAV bytes committed, reboot, replay, one history entry and matching delivery ACK\n";
}
