#define AM1_TEST_EXTERNAL_CLOCK
#include <cstdint>
uint32_t testClock=10;
uint32_t millis(){return testClock;}
void delay(int){}
#include <CapturedSerial.h>
#include "../../AppHTTP.h"
#include "../../MessageReceiver.h"
#include "../../MessageUploader.h"
#include "../../GroupService.h"
#include "../../GroupHistory.h"
#include <cassert>
#include <iostream>

using std::string;
using am1message::Operation;
constexpr char deviceId[]="11111111-1111-4111-8111-111111111111";
const string secret(64,'b'), owner="owner-a";
const string key=string(deviceId)+"-100-ef1235c2"; // CRC from zlib for this entire WAV.
const string base="/api/device/box/messages";

string wav() {
  string bytes(32044,0);
  am1wav::header(reinterpret_cast<uint8_t*>(bytes.data()),32000,16000);
  return bytes;
}
string response(int status,const string& body="",const string& headers="") {
  return "HTTP/1.1 "+std::to_string(status)+" Test\r\n"+headers+"Content-Length: "+
      std::to_string(body.size())+"\r\n\r\n"+body;
}
string audio() {
  return response(200,wav(),"Content-Type: audio/wav\r\nX-AM1-Message: "+key+
      "\r\nX-AM1-Contact: 0\r\nX-AM1-Duration: 500\r\nX-AM1-CRC32: ef1235c2\r\nX-AM1-Sender: "+owner+"\r\n");
}
string queued() { return response(201,"AM1-RECEIVED "+key+"\n"); }
string delivered() { return response(200,"AM1-DELIVERED "+key+"\n"); }
string chunked(int status,const string& receipt) {
  char length[8]; snprintf(length,sizeof(length),"%zx",receipt.size()-4);
  return "HTTP/1.1 "+std::to_string(status)+" OK\r\nTransfer-Encoding: chunked\r\n\r\n4\r\n"
      +receipt.substr(0,4)+"\r\n"+length+"\r\n"+receipt.substr(4)+"\r\n0\r\n\r\n";
}
void replace(string& text,const string& old,const string& value) {
  size_t i=text.find(old); assert(i!=string::npos); text.replace(i,old.size(),value);
}
void assertRequest(const string& wire,const string& method,const string& suffix) {
  assert(wire.find(method+" "+base+suffix+" HTTP/1.1\r\n")==0);
  assert(wire.find("\r\nHost: "+string(am1app::host)+"\r\n")!=string::npos);
  assert(wire.find("\r\nX-AM1-Device: "+string(deviceId)+"\r\n")!=string::npos);
  assert(wire.find("\r\nAuthorization: Bearer "+secret+"\r\n")!=string::npos);
  assert(scripted::hosts.back()==am1app::host);
}
void protocol() {
  am1message::Key output; char path[64];
  for (int id:{0,100,2000000000}) {
    assert(am1message::makeKey(output,deviceId,id,0x1a));
    assert(string(output)==string(deviceId)+"-"+std::to_string(id)+"-0000001a");
    assert(am1receive::messagePath(output,path) && strlen(path)==63 && am1receive::validPath(path));
  }
  assert(!am1message::makeKey(output,deviceId,-1,0) && !am1message::makeKey(output,deviceId,2000000001,0));
  for (auto number:{"","00","2000000001","00000000100","../a","-1"})
    assert(!am1receive::messagePath((string(deviceId)+"-"+number+"-ef1235c2").c_str(),path));
  assert(!am1receive::messagePath((string(deviceId)+"-1-EF1235C2").c_str(),path));
  char request[768];
  assert(!am1message::buildRequest(request,sizeof(request),Operation::Send,deviceId,secret.c_str(),key.c_str(),"a\r\nb",100,32044));
  assert(!am1message::buildRequest(request,sizeof(request),Operation::Poll,deviceId,""));
  assert(!am1message::buildRequest(request,4,Operation::Poll,deviceId,secret.c_str()));
  for (auto length:{32043u,32044u,3840044u,3840045u}) {
    bool ok=am1message::buildRequest(request,sizeof(request),Operation::Send,deviceId,secret.c_str(),key.c_str(),"a",100,length);
    assert(ok==(length>=32044 && length<=3840044));
  }
  auto parsed=[](string header) {
    am1message::Response reply;
    return am1message::parseResponse(header.data(),Operation::Poll,reply);
  };
  string oversized=audio(); replace(oversized,"32044","3840045"); assert(!parsed(oversized));
  string wrongType=audio(); replace(wrongType,"audio/wav","text/html"); assert(!parsed(wrongType));
  string duplicate=audio(); replace(duplicate,"X-AM1-Contact: 0","X-AM1-Contact: 0\r\nX-AM1-Contact: 0"); assert(!parsed(duplicate));
  assert(am1message::retryAfterMs("Sat, 01 Jan 2000 00:00:03 GMT",946684800)==3000);
}
struct Sending {
  uint32_t now=100;
  am1::Message draft;
  LinkScheduler link;
  MessageUploader uploader{link};
  Sending() {
    SD.files.clear(); scripted::requests.clear();
    draft.id=100; strcpy(draft.path,"/am1-box/rec-00000100.wav");
    File f=SD.open(draft.path,FILE_WRITE); auto bytes=wav();
    assert(f.write(reinterpret_cast<const uint8_t*>(bytes.data()),bytes.size())==bytes.size());
    assert(uploader.begin(draft,deviceId,secret.c_str(),owner.c_str(),now));
  }
  void exchange(const string& reply) {
    scripted::response=reply;
    size_t before=scripted::requests.size();
    for (int i=0;i<2500 && before==scripted::requests.size();++i) uploader.service(++now);
    assert(scripted::requests.size()==before+1);
    auto& wire=scripted::requests.back(); assertRequest(wire,"POST","");
    assert(wire.find("\r\nContent-Length: 32044\r\n")!=string::npos);
    assert(wire.find("\r\nContent-Type: application/octet-stream\r\n")!=string::npos);
    assert(wire.find("\r\nX-AM1-To: "+owner+"\r\n")!=string::npos);
    assert(wire.find("\r\nX-AM1-Recording: 100\r\n")!=string::npos);
    assert(wire.find("\r\nIdempotency-Key: "+key+"\r\n")!=string::npos);
    assert(wire.substr(wire.find("\r\n\r\n")+4)==wav());
  }
};
void uploadRecovery() {
  scripted::limitUploads=true;
  {
    Sending b;
    scripted::at6144={0,ESP_TLS_ERR_SSL_WANT_READ,ESP_TLS_ERR_SSL_WANT_WRITE};
    b.exchange(queued());
    assert(b.uploader.delivered() && scripted::at6144.empty() && !scripted::pendingWrite);
    assert(b.now>=100+31*5+3*10 && Serial.lines.find("waits=3")!=string::npos);
  }
  {
    Sending b;
    // A fatal body write cannot be repaired by waiting for a receipt.
    scripted::at6144={-1};
    for(int i=0;i<150 && !b.uploader.waitingToRetry();++i)b.uploader.service(++b.now);
    assert(b.uploader.waitingToRetry() && !scripted::open && SD.exists(b.draft.path));
    assert(Serial.lines.find("reason=Upload interrupted status=0 sent=6144/32044")!=string::npos);
    b.now+=30000;
    b.exchange(queued());
    assert(b.uploader.delivered() && scripted::requests[1].find(scripted::requests[0])==0);
  }
  {
    Sending b;
    scripted::at6144={ESP_TLS_ERR_SSL_WANT_WRITE};
    for(int i=0;i<150 && !scripted::pendingWrite;++i)b.uploader.service(++b.now);
    assert(scripted::pendingWrite);
    b.now+=20001; b.uploader.service(b.now);
    assert(b.uploader.waitingToRetry() && !scripted::open && SD.exists(b.draft.path));
    assert(Serial.lines.find("reason=Send timed out status=0 sent=6144/32044")!=string::npos);
    assert(Serial.lines.find("stage=body io=-26752 waits=1")!=string::npos);
    scripted::pendingWrite=nullptr;
    b.now+=30000; b.exchange(queued()); assert(b.uploader.delivered());
  }
  scripted::limitUploads=false;
  {
    Sending b;
    scripted::failConnect=true;
    for(int attempt=1;attempt<=4;++attempt) {
      for(int i=0;i<100 && !scripted::open;++i)b.uploader.service(++b.now);
      assert(scripted::open==1 && SD.files.at(b.draft.path).use_count()==1);
      b.uploader.service(++b.now);
      assert(!scripted::open && scripted::requests.back().empty());
      assert(b.uploader.waitingToRetry()==(attempt<4));
      b.now+=30000;
    }
    scripted::failConnect=false;
    assert(b.uploader.finished() && !b.uploader.delivered() && SD.exists(b.draft.path));
    assert(string(b.uploader.error())=="Secure link failed");
    assert(Serial.lines.find("[SEND] attempt=4 reason=Secure link failed status=0 sent=0/32044")!=string::npos);
    assert(b.uploader.begin(b.draft,deviceId,secret.c_str(),owner.c_str(),b.now));
    b.exchange(queued());
    assert(b.uploader.delivered());
  }
  for(bool missing:{false,true}) {
    Sending b;
    for(int i=0;i<100 && !scripted::open;++i)b.uploader.service(++b.now);
    assert(scripted::open && SD.files.at(b.draft.path).use_count()==1);
    if(missing) SD.remove(b.draft.path);
    else SD.files.at(b.draft.path)->bytes.back()^=1;
    // The transport splits each SD block into 71-byte writes, now paced at 5 ms.
    for(int i=0;i<2500 && b.uploader.busy();++i)b.uploader.service(++b.now);
    assert(!scripted::open && b.uploader.finished() && !b.uploader.delivered());
    assert(string(b.uploader.error())==(missing?"SD read failed":"Recording changed"));
    assert(scripted::requests.back().size()<wav().size());
  }
  {
    Sending b;
    for(int i=0;i<4;++i){ b.exchange(response(503)); b.now+=30000; }
    assert(b.uploader.finished() && string(b.uploader.error())=="Server unavailable");
    assert(Serial.lines.find("reason=Server unavailable status=503 sent=32044/32044")!=string::npos);
  }
}
void sendResults() {
  for (int status:{401,403,404,409,410,413,422,429,507}) {
    Sending b; b.exchange(response(status,"server detail"));
    assert(b.uploader.finished() && !b.uploader.delivered() && b.uploader.unauthorized()==(status==401));
    assert(SD.exists(b.draft.path));
    if (status==403 || status==410 || status==507) assert(string(b.uploader.error())=="Could not deliver");
    if (status==404) {
      assert(string(b.uploader.error())=="Messages unavailable");
      assert(!b.uploader.begin(b.draft,deviceId,secret.c_str(),owner.c_str(),b.now+1000));
    }
    b.uploader.service(b.now+999999); assert(scripted::requests.size()==1);
  }
  for (auto invalid:{response(200,"AM1-RECEIVED "+key+"\n"),response(201,"AM1-RECEIVED wrong\n")}) {
    Sending b; b.exchange(invalid); assert(b.uploader.finished() && !b.uploader.delivered());
  }
  {
    Sending b; scripted::earlyReply=true; scripted::response=response(403);
    for (int i=0;i<100 && !b.uploader.finished();++i) b.uploader.service(++b.now);
    assert(b.uploader.finished() && string(b.uploader.error())=="Could not deliver");
    assert(scripted::requests.back().size()<wav().size());
    scripted::earlyReply=false;
  }
  {
    Sending b; b.exchange(chunked(201,"AM1-RECEIVED "+key+"\n")); assert(b.uploader.delivered());
  }
  Sending b;
  b.exchange(response(503,"unavailable","Retry-After: 70\r\n"));
  assert(b.uploader.waitingToRetry());
  b.now+=69999; b.uploader.service(b.now); assert(!scripted::open);
  b.exchange(""); // Lost reply on retry.
  assert(b.uploader.waitingToRetry());
  b.now+=10000; b.exchange(queued());
  assert(b.uploader.delivered() && scripted::requests[0]==scripted::requests[1]
      && scripted::requests[1]==scripted::requests[2]);
}
struct Receiving {
  am1::Experience device;
  ContactBook contacts;
  Storage storage;
  LinkScheduler link;
  MessageReceiver inbox{link};
  uint32_t now=1000;
  char path[64];
  Receiving() {
    link.polls.legacy=true;
    SD.files.clear(); scripted::requests.clear(); SD.capacity=64*1024*1024;
    assert(storage.begin(device) && contacts.begin(deviceId));
    am1app::Allowlist list;
    string payload=R"({"allowlist":[{"userId":"owner-a","displayName":"Alex","phoneNumbers":[],"boxDeviceIds":[]}]})";
    assert(am1app::parseAllowlistPayload({payload.data(),payload.data()+payload.size()},list)==am1app::AllowlistError::None);
    assert(contacts.apply(&list,device)==0 && string(device.names[0])=="Alex");
    assert(am1receive::messagePath(key.c_str(),path));
  }
  void tick() { inbox.service(++now,device,storage,contacts,true,deviceId,secret.c_str()); }
  void exchange(const string& reply) {
    scripted::response=reply;
    tick(); assert(inbox.busy());
    for (int i=0;i<2500 && inbox.busy();++i) tick();
    assert(!inbox.busy());
  }
  void assertSaved() {
    auto entry=storage.byPath(path);
    assert(entry && device.count==1 && entry->contact==0 && entry->duration==500);
    auto& bytes=SD.files.at(path)->bytes;
    assert(string(bytes.begin(),bytes.end())==wav());
  }
};
void saveAndAck() {
  Receiving b; b.exchange(audio()); b.assertSaved();
  assert(scripted::requests.size()==1); assertRequest(scripted::requests.back(),"GET","/next");
  b.exchange(""); assertRequest(scripted::requests.back(),"POST","/"+key+"/ack");
  // Power loss after the server received the ACK request but before its reply.
  assert(b.storage.begin(b.device)); b.contacts.attach(b.device);
  MessageReceiver restarted{b.link};
  SD.capacity=SD.usedBytes()+10;b.storage.space(b.device);
  scripted::response=audio();
  for (int i=0;i<2500;++i) {
    restarted.service(++b.now,b.device,b.storage,b.contacts,true,deviceId,secret.c_str());
    if (!restarted.busy()) break;
  }
  assert(!*restarted.error()); b.assertSaved();
  scripted::response=delivered();
  do { restarted.service(++b.now,b.device,b.storage,b.contacts,true,deviceId,secret.c_str()); } while (restarted.busy());
  assert(!*restarted.error()); assertRequest(scripted::requests.back(),"POST","/"+key+"/ack");
  b.now+=35000; b.exchange(response(404)); // Original receiver still has the pending ACK.
  assert(!*b.inbox.error()); assertRequest(scripted::requests.back(),"POST","/"+key+"/ack");
  b.now+=15000; b.exchange(response(204)); assertRequest(scripted::requests.back(),"GET","/next");
}
void deletedReplay() {
  Receiving b; b.exchange(audio()); b.assertSaved();
  b.exchange(chunked(200,"AM1-DELIVERED "+key+"\n"));
  assert(!*b.inbox.error());
  assert(b.storage.eraseHistory(b.device,true,0,b.now) && b.storage.wasDeleted(b.path));
  b.now+=15000; b.exchange(audio()); b.exchange(delivered());
  assert(b.device.count==0 && !SD.exists(b.path) && !*b.inbox.error());
  assertRequest(scripted::requests.back(),"POST","/"+key+"/ack");
}
void rejectBeforeAck() {
  for (int fault=0;fault<7;++fault) {
    Receiving b; string wire=audio();
    if (fault==0) wire.back()^=1;
    if (fault==1) wire.pop_back();
    if (fault==2) replace(wire,"Content-Length: 32044","Content-Length: 32043");
    if (fault==3) writeBudget=400;
    if (fault==4) SD.failRename=true;
    if (fault==5) writeBudget=32044+12+7; // WAV + date sidecar, then torn catalog record.
    if (fault==6) replace(wire,"X-AM1-Sender: owner-a","X-AM1-Sender: unknown");
    b.exchange(wire); writeBudget=-1; SD.failRename=false;
    assert(*b.inbox.error() && b.device.count==0 && !b.storage.byPath(b.path));
    assert(scripted::requests.size()==1);
    b.tick(); assert(!b.inbox.busy() && !scripted::open);
    b.now+=300001;
    b.exchange(audio()); b.assertSaved();
    assertRequest(scripted::requests.back(),"GET","/next");
  }
}
void damagedDirectIndex() {
  Receiving b;
  am1::Message old={b.device.nextId++,0,500,false,true,0,false};
  snprintf(old.path,sizeof(old.path),"/am1-box/m-%048x.wav",1);
  assert(b.device.append(old));
  auto& index=SD.files.at("/am1-box/history.bin")->bytes;
  index[4]^=1;
  const auto damaged=index;
  assert(b.storage.begin(b.device) && b.device.count==0);
  b.contacts.attach(b.device);
  b.exchange(audio()); b.assertSaved();
  b.exchange(delivered());
  assertRequest(scripted::requests.back(),"POST","/"+key+"/ack");
  assert(index.size()==160 && std::equal(damaged.begin(),damaged.end(),index.begin()));
  assert(b.storage.begin(b.device)); b.assertSaved();
}

void directDrain() {
  Receiving b;
  b.link.polls={};
  assert(!b.inbox.due(b.now));
  am1app::CheckIn reply;
  reply.directWaiting=true;
  b.link.polls.accept(reply);
  b.exchange(audio()); b.assertSaved();
  b.exchange(delivered());
  assert(b.inbox.due(b.now));
  b.exchange(response(204));
  assert(!b.inbox.due(b.now+60000));
}

void checkIdleId(Receiving& b,GroupService& service) {
  assert(!service.savingMessage());
  b.storage.prepareId(b.device.nextId);
  auto reads=readOperations;
  assert(b.storage.unusedId(b.device.nextId)==b.device.nextId && readOperations==reads);
}

void damagedGroupIndex() {
  Receiving b;
  GroupBook groups;
  GroupHistory history;
  GroupService service(b.link);
  assert(groups.begin(deviceId) && history.begin(groups,b.device,b.storage));
  const string group="dddddddd-1234-4123-8123-123456789000";
  const string period="cccccccc-1234-4123-8123-123456789000";
  const string delivery="ffffffff-1234-4123-8123-123456789000";
  const string dir="/am1-box/"+group;
  assert(SD.mkdir(dir.c_str()));
  const string bad=dir+"/0.msg";
  SD.open(bad.c_str(),FILE_WRITE).close();
  SD.files.at(bad)->bytes={1,2,3};
  am1app::CheckIn reply;
  b.link.polls.accept(reply); // Unknown sync requires config even at revision zero.
  auto tick=[&] { service.service(++b.now,groups,b.device,history,true,deviceId,secret.c_str()); };
  auto exchange=[&](string route,string reply,bool error=false){
    scripted::response=reply;
    auto before=scripted::requests.size();
    for(int i=0;i<2500 && scripted::requests.size()==before;++i) tick();
    assert(scripted::requests.size()==before+1 && bool(*service.error())==error);
    assert(scripted::requests.back().find("/api/device/box/groups/"+route+" HTTP")!=string::npos);
  };
  const auto config=response(200,R"({"revision":1,"offset":0,"more":false,"groups":[{"groupId":")"+group+
      R"(","membershipId":")"+period+R"(","name":"Sibs","memberCount":3,"canSend":true,"muted":false,"muteRevision":1}]})");
  exchange("config",config);
  reply.groupVersion=1;
  b.link.polls.accept(reply);
  b.now+=30000; tick();
  assert(!service.busy() && !scripted::open);
  reply.groupWaiting=true;
  b.link.polls.accept(reply);
  // Combined mode must allow group-only work before any direct poll.
  bool ranGroup=false;
  auto turn=b.link.next(false,true,b.inbox.due(b.now),false,false);
  b.link.service(turn,[](bool run){ assert(!run); return false; },
      [](bool run){ assert(run); return false; },[&](bool run){ ranGroup=run; });
  assert(ranGroup);
  exchange("next",response(409),true);
  b.now+=30000;
  exchange("config",config);
  string poll=audio();
  replace(poll,key,delivery+"\r\nX-AM1-Group: "+group+"\r\nX-AM1-Membership: "+period+
      "\r\nX-AM1-Recording: "+deviceId+"\r\nX-AM1-Label: QWxleA");
  auto startDownload=[&] {
    scripted::response=poll;
    for(int i=0;i<100 && !service.savingMessage();++i) tick();
    assert(service.savingMessage() && scripted::open);
    b.storage.invalidateId();
  };
  startDownload();
  service.service(++b.now,groups,b.device,history,false,deviceId,secret.c_str());
  assert(!service.busy() && !scripted::open);
  checkIdleId(b,service);

  exchange("next",poll);
  assert(service.savingMessage());
  b.storage.invalidateId();
  exchange("confirm",response(204));
  assert(service.busy()); // Ack is still pending.
  checkIdleId(b,service);
  assert(history.select(0) && history.rows==1 && !SD.files.count(dir+"/1.msg") && SD.files.at(GroupFormat::history)->bytes.size()==256);
  auto& bytes=SD.files.at(history.row(0)->path)->bytes;
  assert(string(bytes.begin(),bytes.end())==wav());
  exchange("ack",response(204));
  assert(!service.savingMessage());
  assert(scripted::requests.back().find("X-AM1-Delivery: "+delivery)!=string::npos);
  startDownload();
  b.now+=20001;
  tick();
  assert(!service.busy() && string(service.error())=="Group timeout");
  checkIdleId(b,service);
  b.now+=30000;
  exchange("next",response(204));
  b.now+=30000; tick();
  assert(!service.busy() && !b.link.polls.group);
  reply.groupWaiting=false; reply.groupVersion=2;
  b.link.polls.accept(reply);
  auto updated=config;
  replace(updated,"revision\":1","revision\":2");
  exchange("config",updated);
  assert(groups.revision==2 && !service.busy());
  assert(groups.toggle(0,b.device));
  exchange("mute",response(200));
  assert(SD.files.at(bad)->bytes==std::vector<uint8_t>({1,2,3}));
}

void startupPolling(bool failFirstPoll) {
  Receiving b;
  GroupBook groups;
  GroupHistory history;
  GroupService service(b.link);
  MessageUploader upload(b.link);
  am1app::AppHTTP app(b.link);
  assert(groups.begin(deviceId) && history.begin(groups,b.device,b.storage));
  bool appDue=true,ready=true,audioBusy=false;
  uint32_t idle=2000;
  auto tick=[&](){
    ++b.now;
    const bool uploading=upload.busy();
    upload.service(b.now);
    auto turn=b.link.next(uploading,b.link.backgroundAllowed(ready,audioBusy,idle),
        b.inbox.due(b.now),app.busy(),service.inExchange());
    b.link.service(turn,[&](bool allowed){
      b.inbox.service(b.now,b.device,b.storage,b.contacts,allowed,deviceId,secret.c_str());
      return b.inbox.busy();
    },[&](bool allowed){
      if (allowed && appDue) {
        appDue=false;
        app.begin(am1app::Route::Snapshot,deviceId,secret.c_str(),deviceId,"","",b.now);
      } else if (allowed) app.service(b.now);
      if (app.finished()) app.clear();
      return app.busy();
    },[&](bool allowed){
      service.service(b.now,groups,b.device,history,allowed,deviceId,secret.c_str());
    });
    assert(scripted::open<=1);
  };
  ready=am1app::networkReady(false,am1app::kValidClock);tick();
  ready=am1app::networkReady(true,am1app::kValidClock-1);
  for(int i=0;i<100;++i)tick();
  ready=am1app::networkReady(true,am1app::kValidClock);
  idle=1999;tick();idle=2000;
  assert(!scripted::open && scripted::requests.empty());

  if (!failFirstPoll) {
    appDue=false;
    scripted::response=response(204);
    tick();
    assert(b.inbox.busy() && !service.busy());
    for(int i=0;i<100 && b.inbox.busy();++i)tick();
    assert(!*b.inbox.error() && !scripted::open && scripted::requests.size()==1);
    assertRequest(scripted::requests.back(),"GET","/next");
    tick();
    assert(service.busy() && scripted::open);
    tick();tick(); // Partial request, including a credential in the workspace.
    idle=0;tick();
    assert(!service.busy() && !scripted::open && groups.sync==GroupSync::Unknown);
    for(char c:b.link.buffers.response)assert(!c);
    return;
  }

  am1::Message draft;
  draft.id=100;strcpy(draft.path,"/am1-box/rec-00000100.wav");
  auto bytes=wav();
  assert(SD.open(draft.path,FILE_WRITE).write(reinterpret_cast<const uint8_t*>(bytes.data()),bytes.size())==bytes.size());
  assert(upload.beginGroup(draft,deviceId,secret.c_str(),deviceId,deviceId,b.now));
  scripted::response=response(403);
  for(int i=0;i<2500 && upload.busy();++i)tick();
  assert(upload.finished() && !upload.delivered() && appDue && !b.inbox.busy());
  assert(scripted::requests.size()==1 && scripted::requests.back().find("POST /api/device/box/groups/send ")==0);
  upload.notifyFailure(b.device,b.now);
  assert(string(b.device.notice)=="Could not deliver");

  tick();assert(b.inbox.busy() && scripted::open && appDue);
  audioBusy=true;tick();audioBusy=false;
  assert(!scripted::open && !service.busy());
  // Cancellation does not qualify as a completed inbox exchange. App work
  // can still run while the direct poll is waiting to retry.
  scripted::response=response(204);
  for(int i=0;i<100;++i)tick();
  assert(!appDue && scripted::requests.size()==3 && !scripted::open);
  assert(scripted::requests.back().find("GET /api/device/box/config-snapshot ")==0);
  assert(!service.busy() && groups.sync==GroupSync::Unknown);
  b.now+=am1message::pollInterval;
  scripted::failConnect=true;
  tick();tick();
  assert(!b.inbox.busy() && !service.busy() && !scripted::open);
  assert(Serial.lines.find("[INBOX] stage=connect")!=string::npos);
  tick();assert(service.busy() && scripted::open);
  tick();scripted::failConnect=false;
  assert(Serial.lines.find("[GROUP] stage=connect clock=ready")!=string::npos);
  assert(string(b.device.notice)=="Could not deliver" && !scripted::open);
  assert(groups.sync==GroupSync::Unknown && string(service.error())=="Group link failed");
  for(char c:b.link.buffers.response)assert(!c);
  auto count=scripted::requests.size();
  b.now+=am1message::pollInterval-2;tick();
  assert(scripted::requests.size()==count && !service.busy());
  b.now+=5000;
  tick();assert(b.inbox.busy());
  for(int i=0;i<100 && b.inbox.busy();++i)tick();
  assert(!service.busy() && !scripted::open && !*b.inbox.error());
  scripted::response=response(200,R"({"revision":1,"offset":0,"more":false,"groups":[]})");
  for(int i=0;i<100;++i)tick();
  assert(!*service.error() && !service.busy() && groups.sync==GroupSync::Synced);
  assert(scripted::requests.size()==count+2 && !scripted::open);
}

void groupResponseBounds() {
  for(size_t length:{4096u,4097u,8192u,8193u}) {
    Receiving b;
    GroupBook groups;
    GroupHistory history;
    GroupService service(b.link);
    assert(groups.begin(deviceId) && history.begin(groups,b.device,b.storage));
    string json=R"({"revision":1,"offset":0,"more":false,"groups":[]})";
    json.insert(1,length-json.size(),' ');
    auto wire=response(200,json,"X-Pad: \r\n");
    wire.insert(wire.find("X-Pad: ")+7,4096-(wire.size()-json.size()),'x');
    scripted::response=wire;
    for(int i=0;i<300 && scripted::requests.empty();++i)
      service.service(++b.now,groups,b.device,history,true,deviceId,secret.c_str());
    assert(!scripted::open && scripted::requests.size()==1);
    assert((groups.sync==GroupSync::Synced)==(length<=8192));
    assert(bool(*service.error())==(length>8192));
  }
}
void pollErrors() {
  Receiving b; b.exchange(response(404));
  assert(string(b.inbox.error())=="Messages unavailable");
  b.now+=290000; b.tick(); assert(!b.inbox.busy());
  b.now+=90000; b.exchange(response(503,"","Retry-After: 380\r\n"));
  b.now+=370000; b.tick(); assert(!b.inbox.busy());
  b.now+=10001; b.exchange(response(401)); assert(b.inbox.takeCredentialCheck());
}
void deferredDns(){
  DeviceTransport transport;
  fakeDns::defer=true;
  ip_addr_t ip{};
  testClock=UINT32_MAX-5000;
  assert(transport.begin("old.example",443) && transport.connect()==0);
  const int calls=fakeDns::calls;
  void* expired=fakeDns::token;
  testClock+=9999;
  assert(transport.connect()==0 && fakeDns::calls==calls);
  ++testClock;
  assert(transport.connect()<0 && transport.lastResult()==EHOSTUNREACH);
  assert(transport.connect()<0 && fakeDns::calls==calls);
  assert(Serial.lines.find("[DNS] timeout")!=string::npos);

  assert(transport.begin("new.example",443) && transport.connect()==0);
  assert(fakeDns::calls==calls+1);
  fakeDns::pending("old.example",&ip,expired);
  assert(transport.connect()==0);
  fakeDns::pending("new.example",&ip,fakeDns::token);
  scripted::selectTimeouts=2;
  assert(transport.connect()==0 && transport.connect()==0 && transport.connect()==1);
  transport.close();
  assert(scripted::hosts.back()=="new.example");

  assert(transport.begin("same.example",443) && transport.connect()==0);
  void* cancelled=fakeDns::token;
  transport.close();
  assert(transport.begin("same.example",443) && transport.connect()==0);
  fakeDns::pending("same.example",&ip,fakeDns::token);
  fakeDns::pending("same.example",nullptr,cancelled);
  assert(transport.connect()==1);

  assert(transport.begin("old.example",443) && transport.connect()==0);
  assert(transport.begin("new.example",443) && transport.connect()==0);
  assert(fakeDns::calls==calls+5);
  fakeDns::pending("new.example",nullptr,fakeDns::token);
  assert(transport.connect()<0);
  fakeDns::defer=false;

  testClock+=1000;
  scripted::failConnect=true;
  const size_t start=Serial.lines.size();
  for(int i=0;i<10;++i){
    assert(transport.begin("new.example",443) && transport.connect()<0);
  }
  scripted::failConnect=false;
  const auto log=Serial.lines.substr(start);
  assert(log.find("[DNS] 192.0.2.1")!=string::npos);
  assert(log.find("[TLS] connect failed")!=string::npos);
  assert(std::count(log.begin(),log.end(),'\n')==4);
}
int main() {
  deferredDns();
  directDrain(); damagedGroupIndex(); damagedDirectIndex();
  protocol(); uploadRecovery(); sendResults(); saveAndAck(); deletedReplay(); rejectBeforeAck(); startupPolling(false); startupPolling(true); groupResponseBounds(); pollErrors();
  assert(Serial.lines.find(secret)==string::npos && Serial.lines.find(deviceId)==string::npos
      && Serial.lines.find(owner)==string::npos);
  std::cout<<"Device message requests, receipts, errors, retry pacing, SD faults and reboot replay passed\n";
}
