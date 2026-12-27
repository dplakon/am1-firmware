#include <CapturedSerial.h>
#include "../../GroupService.h"
#include "../../GroupHistory.h"
#include "../../MessageUploader.h"
#include <filesystem>
#include <fstream>
#include <iostream>

using std::string;
using std::filesystem::path;
const string secret(64,'e');
constexpr const char* box="87022f00-62b2-4d53-92bd-111111111111";
const string success="HTTP/1.1 204 No Content\r\n\r\n";

string readWire(path file) {
  std::ifstream input(file,std::ios::binary);
  assert(input);
  return string(std::istreambuf_iterator<char>(input),{});
}

string jsonResponse(const string& json) {
  return "HTTP/1.1 200 OK\r\nContent-Length: "+std::to_string(json.size())+"\r\n\r\n"+json;
}

struct Household {
  GroupBook groups;
  GroupService transfer;
  GroupHistory history;
  am1::Experience device;
  Storage storage;
  uint32_t now=0;
  Household() {
    assert(storage.begin(device) && groups.begin(box));
    assert(history.begin(groups,device,storage));
  }
  string exchange(const string& route,const string& response) {
    scripted::response=response;
    auto calls=scripted::requests.size();
    auto start=now;
    while (scripted::requests.size()==calls && now-start<60000)
      transfer.service(++now,groups,device,history,true,box,secret.c_str());
    assert(scripted::requests.size()==calls+1);
    auto request=scripted::requests.back();
    assert(request.find("/api/device/box/groups/"+route+" HTTP/1.1\r\n")!=string::npos);
    assert(request.find("\r\nX-AM1-Groups: 1\r\n")!=string::npos);
    return request;
  }
};

void checkUpload(const path& dir,const string& wav) {
  Household sender;
  sender.exchange("config",jsonResponse(readWire(dir/"group-sender.json")));
  auto entry=sender.groups.get(0);
  assert(entry && entry->canSend);
  string key=readWire(dir/"group-key.txt");
  if (key.back()=='\n') key.pop_back();
  const string uuid=key.substr(0,36);
  am1::Message draft;
  draft.id=std::stoi(key.substr(37,key.rfind('-')-37));
  am1store::pathFor(draft.id,draft.path,sizeof(draft.path));
  auto file=SD.open(draft.path,FILE_WRITE);
  assert(file.write(reinterpret_cast<const uint8_t*>(wav.data()),wav.size())==wav.size());
  file.close();
  am1message::TransferBuffers buffers{};
  MessageUploader uploader{buffers};
  scripted::response=readWire(dir/"group-accepted.http");
  assert(uploader.beginGroup(draft,uuid.c_str(),secret.c_str(),entry->groupId,entry->membershipId,0));
  for (uint32_t i=1;i<60000 && !uploader.finished();++i) uploader.service(i);
  assert(uploader.delivered());
  const auto& request=scripted::requests.back();
  assert(request.find("POST /api/device/box/groups/send HTTP")==0);
  assert(request.find("X-AM1-To:")==string::npos);
  assert(request.find("X-AM1-Group: "+string(entry->groupId)+"\r\n")!=string::npos);
  assert(request.find("X-AM1-Membership: "+string(entry->membershipId)+"\r\n")!=string::npos);
  assert(request.find("Idempotency-Key: "+key+"\r\n")!=string::npos);
  assert(request.substr(request.find("\r\n\r\n")+4)==wav);
}

int main(int argc,char** argv) {
  assert(argc==2);
  path dir=argv[1];
  const string config=jsonResponse(readWire(dir/"group-config.json"));
  const string poll=readWire(dir/"group-next.http");
  auto split=poll.find("\r\n\r\n");
  assert(split!=string::npos);
  const string wav=poll.substr(split+4);
  checkUpload(dir,wav);
  SD.files.clear();
  {
    Household recipient;
    recipient.exchange("config",config);
    auto group=recipient.groups.get(0);
    assert(group && !strcmp(group->name,"Sibs"));
    string bad=poll;
    bad.back()^=1;
    recipient.exchange("next",bad);
    recipient.exchange("config",config);
    assert(recipient.history.total==0);
    recipient.exchange("next",poll);
    recipient.exchange("confirm","HTTP/1.1 409 Conflict\r\n\r\n");
    assert(!SD.exists("/am1-box/group.part") && recipient.history.total==0);
    recipient.exchange("config",config);
    recipient.exchange("next",poll);
    recipient.exchange("confirm",readWire(dir/"group-confirm.http"));
    assert(recipient.history.total==1);
    // Power loss after local save and before ACK.
  }
  Household reboot;
  reboot.exchange("config",config);
  reboot.exchange("next",poll);
  auto confirm=reboot.exchange("confirm",readWire(dir/"group-confirm.http"));
  auto ack=reboot.exchange("ack",success);
  auto id=confirm.substr(confirm.find("X-AM1-Delivery: ")+16,36);
  assert(validUUID(id.c_str()) && ack.find("X-AM1-Delivery: "+id)!=string::npos);
  assert(reboot.history.select(0) && reboot.history.total==1);
  auto message=reboot.history.row(0);
  assert(message && string(reboot.history.sender())=="Jeanne");
  auto& bytes=SD.files.at(message->path)->bytes;
  assert(string(bytes.begin(),bytes.end())==wav);
  assert(reboot.groups.toggle(0,reboot.device));
  auto pending=*reboot.groups.get(0);
  assert(pending.pending && pending.muted && pending.cutoff>=uint32_t(message->id));
  writeBudget=25;
  assert(!reboot.groups.toggle(0,reboot.device));
  writeBudget=-1;
  Household offline;
  offline.exchange("config",config);
  auto post=offline.exchange("mute","");
  assert(post.find("Idempotency-Key: "+string(pending.key))!=string::npos);
  offline.exchange("config",config);
  assert(post==offline.exchange("mute","HTTP/1.1 409 Conflict\r\n\r\n"));
  assert(offline.groups.toggle(0,offline.device));
  Household twice;
  assert(!twice.groups.get(0)->muted && twice.history.ambient==0);
  twice.exchange("config","HTTP/1.1 404 Not Found\r\n\r\n");
  assert(twice.groups.sync==GroupBook::Sync::Unavailable && twice.history.total==1);
  std::cout<<"Group wire: streamed "<<wav.size()<<" bytes, stale confirmation, restart, replay, ACK and offline preferences passed\n";
}
