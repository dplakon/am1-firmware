#include <CapturedSerial.h>
#include "../../GroupService.h"
#include "../../GroupHistory.h"
#include "../../MessageUploader.h"
#include <array>
#include <openssl/sha.h>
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
  assert(uploader.delivered() && uploader.groupUpload());
  const auto& request=scripted::requests.back();
  assert(request.find("POST /api/device/box/groups/send HTTP")==0);
  assert(request.find("X-AM1-To:")==string::npos);
  assert(request.find("X-AM1-Group: "+string(entry->groupId)+"\r\n")!=string::npos);
  assert(request.find("X-AM1-Membership: "+string(entry->membershipId)+"\r\n")!=string::npos);
  assert(request.find("Idempotency-Key: "+key+"\r\n")!=string::npos);
  assert(request.substr(request.find("\r\n\r\n")+4)==wav);
}

using Digest=std::array<unsigned char,SHA256_DIGEST_LENGTH>;
std::map<string,Digest> cardHashes(){
  std::map<string,Digest> result;
  for(const auto& [name,file]:SD.files){
    assert(SHA256(file->bytes.data(),file->bytes.size(),result[name].data()));
  }
  return result;
}

void prepareSavedCard(const string& wav){
  // Exercise a clean boot with both group indexes, a draft descriptor, and
  // existing receipts. Keep one real delivery unheard for inbox playback.
  Household setup;
  auto& d=setup.device;
  auto& h=setup.history;
  const auto entry=*setup.groups.get(0);
  assert(setup.groups.startSnapshot(setup.groups.revision+1));
  auto other=entry;
  other.groupId[0]=other.groupId[0]=='a'?'b':'a';
  other.membershipId[0]=other.membershipId[0]=='a'?'b':'a';
  assert(setup.groups.stage(entry,0) && setup.groups.stage(other,0));
  assert(setup.groups.finishSnapshot(d,0) && h.refresh());
  assert(h.select(1));
  d.record(1);
  char draft[64];
  am1store::pathFor(d.draft()->message.id,draft,sizeof(draft));
  SD.open(draft,FILE_WRITE).close();
  assert(d.finishRecording(1000,draft,1001) && setup.storage.save(d) && h.saveDraft());
  for(int i=0;i<2;++i){
    auto file=SD.open("/am1-box/group.part",FILE_WRITE);
    assert(file.write(reinterpret_cast<const uint8_t*>(wav.data()),wav.size())==wav.size());
    file.close();
    const char* id=i?"11111111-2222-4333-8444-555555555555":"11111111-2222-4333-8444-555555555556";
    assert(h.receive(0,id,entry.membershipId,"Jeanne",500,"/am1-box/group.part"));
  }
  assert(h.select(0));
  assert(h.markHeard(h.row(0)->id));
  assert(h.erase(false,h.row(1)->id));
  am1::Message direct={d.nextId++,0,500,false,true,0,false};
  snprintf(direct.path,sizeof(direct.path),"/am1-box/m-%048x.wav",direct.id);
  SD.open(direct.path,FILE_WRITE).close();
  assert(d.append(direct) && setup.storage.eraseHistory(d,false,direct.id,1));

}

void savedPlayback(const string& wav){
  prepareSavedCard(wav);
  const auto before=cardHashes();
  for(auto suffix:{".msg",".wav",".heard",".gone",".deleted","history.bin","card0.bin","card1.bin",
                   "groups0.idx","groups1.idx",".0"}){
    assert(std::any_of(before.begin(),before.end(),[&](const auto& file){
      return file.first.size()>=strlen(suffix) && file.first.compare(file.first.size()-strlen(suffix),strlen(suffix),suffix)==0;
    }));
  }
  const auto writes=writeOperations;
  Household saved;
  auto& home=saved.device;
  assert(!saved.groups.available && home.unread()==1 && before==cardHashes());
  home.health=am1::Offline;
  auto reads=readOperations;
  home.browse(1,1);
  assert(home.selected.group() && home.selected.slot==0 && !home.canSend());
  auto frame=home;frame.freeze();
  assert(frame.current() && frame.selectedUnread()==1);
  home.browse(1,2);
  assert(home.selected.group() && home.selected.slot==1 && home.draft()->state==am1::DraftReady);
  home.browse(1,3);assert(!home.isContact());
  home.browse(-2,4);
  assert(home.selected.group() && home.selected.slot==0 && readOperations==reads);
  home.play(5);
  assert(home.playback==am1::Playing && !home.current()->listened);
  auto& audio=SD.files.at(home.current()->path)->bytes;
  assert(string(audio.begin(),audio.end())==wav);
  home.audioProgress(100,105); // Below the heard threshold.
  home.click(106);
  assert(home.view==am1::History && home.current()->listened);
  home.play(107);home.audioProgress(500,607,true);
  assert(home.playback==am1::Idle && before==cardHashes());
  home.record(608);
  assert(home.selected.group());

  // A successful configuration normally enables sending. Simulate its
  // availability bit, then use the real transport to process the 404.
  home.health=am1::Ready;
  saved.groups.available=true;
  assert(saved.history.refresh() && home.canSend());
  saved.exchange("config","HTTP/1.1 404 Not Found\r\n\r\n");
  assert(!saved.groups.available && !home.canSend() && saved.history.refresh());
  home.browse(-1,700);home.browse(1,701);
  assert(home.selected.group() && home.selected.slot==0 && home.unread()==1);
  home.play(702);assert(home.playback==am1::Playing);
  home.audioProgress(100,802);home.stop();
  const int next=home.nextId;
  home.record(803);
  assert(!home.recording() && home.nextId==next && string(home.notice)=="Read-only group");
  home.browse(1,804);home.click(805);
  assert(!home.sendRequested && string(home.notice)=="Group unavailable");
  assert(home.draft()->state==am1::DraftReady && before==cardHashes());
  assert(writeOperations==writes);
  std::cout<<"Offline and 404 playback, zero scroll reads, refused record/send: "<<before.size()<<" SHA-256 entries unchanged\n";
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
  const auto original=SD.files;
  for(auto& [name,file]:SD.files)file=std::make_shared<FakeFileData>(*file);
  savedPlayback(wav);
  SD.files=original;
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
  assert(!twice.groups.get(0)->muted && twice.device.unread()==0);
  twice.exchange("config","HTTP/1.1 404 Not Found\r\n\r\n");
  assert(!twice.groups.available && twice.history.total==1);
  std::cout<<"Group wire: streamed "<<wav.size()<<" bytes, stale confirmation, restart, replay, ACK and offline preferences passed\n";
}
