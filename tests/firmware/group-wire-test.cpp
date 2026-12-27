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
  LinkScheduler link;
  GroupService transfer{link};
  GroupHistory history;
  am1::Experience device;
  Storage storage;
  uint32_t now=0;
  Household() {
    link.polls.legacy=true;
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

void checkOfflineDraft(const path& dir,const string& wav,bool connected,time_t clock) {
  Household sender;
  sender.exchange("config",jsonResponse(readWire(dir/"group-sender.json")));
  auto entry=sender.groups.get(0);
  assert(entry && entry->canSend);
  auto& home=sender.device;
  assert(sender.history.refresh() && sender.history.select(0));
  const auto requests=scripted::requests.size();
  const bool online=am1app::networkReady(connected,clock);
  assert(!online);
  const bool allowed=LinkScheduler::backgroundAllowed(online,false,2000);
  auto turn=LinkScheduler::next(false,allowed,true,false,sender.transfer.inExchange());
  assert(turn==LinkScheduler::Turn::Pause);
  sender.link.service(turn,[](bool){return false;},[](bool){return false;},[&](bool run){
    sender.transfer.service(++sender.now,sender.groups,home,sender.history,run,box,secret.c_str());
  });
  assert(sender.groups.available() && home.onDial(home.selected) && home.canSend());
  home.record(1);
  assert(home.recording());
  char draftPath[64];
  am1store::pathFor(home.draft()->message.id,draftPath,sizeof(draftPath));
  auto file=SD.open(draftPath,FILE_WRITE);
  assert(file.write(reinterpret_cast<const uint8_t*>(wav.data()),wav.size())==wav.size());
  file.close();
  assert(home.finishRecording(1000,draftPath,1001));
  assert(sender.storage.save(home) && sender.history.saveDraft());
  assert(sender.history.refresh() && home.onDial(home.selected));
  assert(home.draft()->state==am1::DraftReady && scripted::requests.size()==requests);

  sender.transfer.suspend();
  MessageUploader uploader{sender.link};
  auto trySend=[&](bool wifi,time_t wallTime){
    home.click(3001);
    assert(home.sendRequested);
    home.sendRequested=false;
    if(!am1app::networkReady(wifi,wallTime))return false;
    return uploader.beginGroup(home.draft()->message,box,secret.c_str(),entry->groupId,entry->membershipId,3001);
  };
  assert(!trySend(connected,clock) && !uploader.busy());
  assert(home.draft()->state==am1::DraftReady && scripted::requests.size()==requests);
  assert(trySend(true,am1app::kValidClock) && uploader.busy());
  // The server capture uses ID 1. Local recordings start at 100.
  const auto crc=am1message::crcUpdate(~uint32_t(0),reinterpret_cast<const uint8_t*>(wav.data()),wav.size());
  am1message::Key key;
  assert(am1message::makeKey(key,box,home.draft()->message.id,~crc));
  const string receipt=string("AM1-RECEIVED ")+key+"\n";
  scripted::response="HTTP/1.1 201 Created\r\nContent-Length: "+std::to_string(receipt.size())+"\r\n\r\n"+receipt;
  for(uint32_t now=3002;now<60000 && !uploader.finished();++now)uploader.service(now);
  assert(uploader.delivered() && scripted::requests.size()==requests+1);
  sender.exchange("config",jsonResponse(readWire(dir/"group-sender.json")));
}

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
  sender.transfer.suspend();
  MessageUploader uploader{sender.link};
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
  // Recreate the GM01 directory shared by #21, #24 and #25. Use the
  // server WAV and real GroupBook, direct storage and draft serializers.
  const string dir="/am1-box/"+string(entry.groupId);
  assert(SD.mkdir(dir.c_str()));
  for(int i=0;i<3;++i){
    auto m=h.row(2-i);
    assert(m && !m->outgoing);
    uint8_t data[260]{};
    memcpy(data,"GM01",4);
    am1wav::put32(data+4,m->id);am1wav::put32(data+8,m->duration);
    am1wav::put32(data+12,1704067200+i);
    memcpy(data+17,entry.membershipId,37);
    memcpy(data+54,m->path+strlen("/am1-box/g-"),36);
    strcpy(reinterpret_cast<char*>(data+91),i?"Other":"Jeanne");
    am1wav::put32(data+256,am1store::crc(data,256));
    const auto path=dir+"/"+std::to_string(i)+".msg";
    assert(SD.open(path.c_str(),FILE_WRITE).write(data,sizeof(data))==sizeof(data));
  }
  assert(h.heard(h.row(0)->id));
  assert(h.erase(false,h.row(1)->id));
  am1::Message direct={d.nextId++,0,500,false,true,0,false};
  snprintf(direct.path,sizeof(direct.path),"/am1-box/m-%048x.wav",direct.id);
  SD.open(direct.path,FILE_WRITE).close();
  assert(d.append(direct) && setup.storage.eraseHistory(d,false,direct.id,1));
  // The simulated old card predates all four group catalog files.
  for(auto path:{GroupFormat::history,GroupFormat::marker,GroupFormat::checkpoints[0],GroupFormat::checkpoints[1]})
    SD.files.erase(path);

}

void verifyMigration(){
  const auto source=cardHashes();
  auto unchanged=[&]{
    const auto current=cardHashes();
    for(const auto& [file,hash]:source)assert(current.at(file)==hash);
  };
  const auto old=SD.files;
  for(int budget:{-1,300,3*256+7,3*256+27}){
    SD.files=old;
    if(budget>=0){
      Storage card;am1::Experience home;GroupBook groups;GroupHistory history;
      assert(card.begin(home) && groups.begin(box));
      writeBudget=budget;
      assert(!history.begin(groups,home,card) && !SD.exists(GroupFormat::marker));
      writeBudget=-1;
      unchanged();
    }
    Household migrated;
    unchanged();
    const auto& bytes=SD.files.at(GroupFormat::history)->bytes;
    assert(bytes.size()==3*256 && SD.exists(GroupFormat::marker));
    for(int i=0;i<3;++i){
      const auto p=bytes.data()+i*256;
      assert(am1wav::u32(p+252)==am1store::crc(p,252) && p[251]==0);
      assert(am1wav::u32(p+247)==1704067200u+i && p[9]==0);
    }
    auto& h=migrated.history;
    assert(h.select(0) && h.rows==2 && h.incoming==2 && h.unread==1 && migrated.device.unread()==1);
    assert(h.row(0)->listened && h.row(0)->eventTime==1704067202 && string(h.sender())=="Other");
    assert(!h.row(1)->listened && h.row(1)->eventTime==1704067200 && string(h.sender())=="Jeanne");
    auto frame=migrated.device;
    frame.freeze();
    assert(string(frame.groupSender)=="Jeanne");
    unchanged();
  }
  // Cut immediately after rename. Repeat even if a partial destination exists.
  SD.files.erase(GroupFormat::marker);
  SD.files.at(GroupFormat::history)->bytes.resize(100);
  Household retry;
  assert(retry.history.total==2 && SD.files.at(GroupFormat::history)->bytes.size()==768);
  unchanged();
  std::cout<<"GM01 import, record/checkpoint cuts and pre-marker retry: "<<source.size()<<" original SHA-256 entries unchanged\n";
}

void savedPlayback(const string& wav){
  prepareSavedCard(wav);
  verifyMigration();
  SD.opens.clear();
  const auto before=cardHashes();
  for(auto suffix:{".msg",".wav",".heard",".gone",".deleted","history.bin","card0.bin","card1.bin",
                   "groups0.idx","groups1.idx",".0"}){
    assert(std::any_of(before.begin(),before.end(),[&](const auto& file){
      return file.first.size()>=strlen(suffix) && file.first.compare(file.first.size()-strlen(suffix),strlen(suffix),suffix)==0;
    }));
  }
  const auto writes=writeOperations;
  Household saved;
  for(const auto& [file,count]:SD.opens)assert(file.find(".msg")==string::npos);
  auto& home=saved.device;
  assert(saved.groups.sync==GroupSync::Unknown && home.unread()==1 && before==cardHashes());
  assert(!saved.groups.available() && string(home.notice)!="Group link failed");
  home.health=am1::Offline;
  auto reads=readOperations;
  home.browse(1,1);
  assert(home.selected.group() && home.selected.slot==0 && !home.canSend());
  auto frame=home;frame.freeze();
  assert(frame.current() && frame.selectedUnread()==1);
  home.browse(1,2);
  assert(home.selected.group() && home.selected.slot==1 && home.draft()->state==am1::DraftReady);
  home.browse(1,3);assert(!home.isContact());
  home.click(3);home.browse(4,3);home.click(3);
  assert(home.view==am1::GroupSettings && home.listCount()==2);
  home.browse(1,3);home.browse(-1,3);home.click(3);
  assert(home.onMuteRow() && before==cardHashes() && readOperations==reads);
  home.browse(1,3);home.play(3);
  assert(home.playback==am1::Playing && home.current()->listened);
  home.audioProgress(500,503,true);
  assert(before==cardHashes() && writeOperations==writes);
  std::cout<<"Settings > Groups boot, browse and playback: "<<before.size()<<" SHA-256 entries unchanged, zero writes\n";
  home.record(504);home.record(505);home.record(506);
  assert(home.view==am1::Contacts && !home.isContact());
  reads=readOperations;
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

  // An unchanged revision confirms availability without rewriting the index.
  home.health=am1::Ready;
  saved.exchange("config",jsonResponse("{\"revision\":"+std::to_string(saved.groups.revision)+
      R"(,"offset":0,"more":false,"groups":[]})"));
  assert(saved.groups.sync==GroupSync::Synced && saved.history.refresh() && home.canSend());
  saved.exchange("next",success);
  home.health=am1::Offline;
  assert(saved.history.refresh() && home.canSend() && home.onDial(home.selected) && home.unread()==1);
  home.play(610);assert(home.playback==am1::Playing);home.stop();
  home.health=am1::Ready;
  assert(saved.history.refresh() && home.canSend() && before==cardHashes());
  saved.exchange("config","HTTP/1.1 404 Not Found\r\n\r\n");
  assert(saved.groups.sync==GroupSync::Unsupported && !home.canSend() && saved.history.refresh());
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
  std::cout<<"Boot and offline playback, zero scroll reads, 404 playback with record/send paused: "<<before.size()<<" SHA-256 entries unchanged\n";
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
  checkOfflineDraft(dir,wav,false,am1app::kValidClock);
  SD.files.clear();
  checkOfflineDraft(dir,wav,true,am1app::kValidClock-1);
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
  reboot.link.polls.accept({0,0,false,true});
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
  assert(twice.groups.sync==GroupSync::Unsupported && twice.history.total==1);
  std::cout<<"Group wire: streamed "<<wav.size()<<" bytes, stale confirmation, restart, replay, ACK and offline preferences passed\n";
}
