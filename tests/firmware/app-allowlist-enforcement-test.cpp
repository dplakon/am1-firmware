#include <CapturedSerial.h>
#include "../../AppLink.h"
#include "../../MessageReceiver.h"
#include "../../MessageAlert.h"
#include "../../ContactSettingsUI.h"
#include <iostream>

using std::string;
using am1app::Allowlist;
constexpr char own[]="11111111-1111-4111-8111-111111111111";
constexpr char peer[]="22222222-2222-4222-8222-222222222222";
constexpr char other[]="33333333-3333-4333-8333-333333333333";
constexpr char chip[]="000000000001";
const string token(64,'a'), firstKey(32,'a'), secondKey(32,'b');
string discardLine(const char* sender){
  return string("[AM1APP] {\"event\":\"relay_audio_discarded\",\"sender_uuid\":\"")+sender+"\"}\n";
}

string snapshotWith(const char* uuid) {
  string entries;
  if(uuid) entries=string(R"({"userId":"user","displayName":"Alex","phoneNumbers":[],"boxDeviceIds":[")")+uuid+R"("]})";
  return R"({"snapshot_version":1,"request_id":"cfg","issued_at":"2026-12-11T00:00:00Z","payload":{"allowlist":[)"+entries+"]}}";
}
string response(const string& body){
  return "HTTP/1.1 200 OK\r\nContent-Length: "+std::to_string(body.size())+"\r\n\r\n"+body;
}
string audioOffer(const char* sender,const string& key){
  string wav(32044,0);
  auto bytes=reinterpret_cast<uint8_t*>(wav.data());
  am1wav::header(bytes,32000,16000);
  char crc[9];snprintf(crc,sizeof(crc),"%08x",~am1upload::crcUpdate(~uint32_t(0),bytes,wav.size()));
  return "HTTP/1.1 200 OK\r\nX-AM1-Contact: 0\r\nX-AM1-Duration: 500\r\nX-AM1-Sender: "+string(sender)
    +"\r\nX-AM1-Message: "+key+"\r\nX-AM1-CRC32: "+crc+"\r\nContent-Length: 32044\r\n\r\n"+wav;
}

struct Box {
  am1app::AppLink app;
  ContactManager contacts;
  MessageReceiver inbox{am1app::logDiscardedRelayAudio};
  Storage storage;
  am1::Experience device;
  uint32_t now=0;

  Box(bool linked,const string& savedSnapshot=""){
    SD.files.clear();SD.opens.clear();Preferences::namespaces.clear();Serial.lines.clear();
    assert(storage.begin(device) && contacts.book.begin(own,peer,"Local peer"));
    contacts.book.attach(device);contacts.configure("relay",token.c_str(),own);
    inbox.contactBook(contacts.book);inbox.configure("relay",443,token.c_str(),own);
    if(linked){
      am1app::AppCredentials credentials;am1app::PickupRecord pending;bool erase;
      assert(credentials.begin(chip,pending,erase)==am1app::Credential::Missing);
      assert(credentials.savePickup(token.c_str()));
      if(!savedSnapshot.empty()){
        am1app::AppSnapshotStore store;Allowlist scratch;char buffer[am1app::kSnapshotBytes];
        assert(store.recover(own,buffer,scratch));
        assert(store.persist(own,credentials.binding(),{savedSnapshot.data(),savedSnapshot.data()+savedSnapshot.size()},1));
      }
    }
    app.begin(chip,own,true);
    assert(app.operational()==linked && app.hasAppliedAllowlist()==!savedSnapshot.empty());
    if(app.takeAllowlistChange())assert(contacts.setAppAllowlist(app.relayAllowlist(),device)==0);
    assert(!app.takeAllowlistChange());
  }

  void receive(const char* sender,const string& key,bool expectAck=true){
    size_t before=scripted::requests.size();
    now+=31000;
    scripted::response=audioOffer(sender,key);
    for(unsigned i=0;i<1500;++i){
      inbox.service(++now,device,storage,true,app.relayAllowlist());
      if(scripted::requests.size()>before)scripted::response=response("AM1-DELIVERED "+key+"\n");
      if(!inbox.busy())break;
    }
    assert(!inbox.busy() && scripted::requests.size()==before+(expectAck?2:1));
    assert(scripted::requests[before].find("GET /api/device/next ")==0);
    if(expectAck)assert(!*inbox.error() && scripted::requests.back().find("POST /api/device/ack/"+key+" ")==0);
  }

  void pollContacts(const string& records,const string& decision=""){
    size_t before=scripted::requests.size();
    now+=16000;
    scripted::response=response("AM1-CONTACTS 1\nSELF "+string(own)+" 414d31\n"+records+"END\n");
    for(unsigned i=0;i<100;++i){
      contacts.service(++now,device,true,true);
      if(scripted::requests.size()>before)scripted::response=response("OK\n");
      if(!contacts.busy())break;
    }
    assert(!contacts.busy() && scripted::requests.size()==before+(decision.empty()?1:2));
    assert(scripted::requests[before].find("GET /api/contacts ")==0);
    if(!decision.empty()){
      const string& wire=scripted::requests.back();
      assert(wire.find("POST /api/contacts ")==0 && wire.substr(wire.find("\r\n\r\n")+4)==decision);
    }
  }
};

string request(const char* uuid,const string& id,char direction='I'){
  return "REQUEST "+id+" "+direction+" "+uuid+" 416c6578\n";
}
void legacyBehavior(bool linked){
  Box b(linked);
  assert(!b.app.relayAllowlist() && !b.contacts.model.pairingReadOnly);
  b.device.sleep();b.receive(peer,firstKey);
  assert(b.device.awake && b.device.count==1 && b.device.lightCount==1);
  b.receive(other,secondKey,false);
  assert(string(b.inbox.error())=="Sync contacts first" && Serial.lines.empty());
  b.contacts.input('k',0,b.now,b.device);assert(b.contacts.model.page==am1contacts::Add);
  b.contacts.input('k',0,b.now,b.device);assert(b.contacts.model.busy && b.contacts.model.page==am1contacts::ShowCode);
  b.contacts.suspend();b.device.sleep();
  b.pollContacts(request(other,firstKey));
  assert(b.device.awake && string(b.device.notice)=="Contact request" && b.device.contactRequests==1);
  b.contacts.model.open();b.contacts.input('b',1,b.now,b.device);b.contacts.input('k',0,b.now,b.device);
  b.contacts.input('k',0,b.now,b.device);assert(b.contacts.model.page==am1contacts::RequestDetail);
  b.contacts.input('k',0,b.now,b.device);assert(b.contacts.model.busy);
}

void silenceAndAdmission(){
  Box b(true,snapshotWith(peer));
  // Even an active legacy slot cannot grant a stranger access.
  strcpy(b.contacts.book.items[1].uuid,other);b.contacts.book.items[1].active=true;b.contacts.book.count=2;
  b.contacts.book.attach(b.device);b.device.sleep();
  am1alert::Schedule sound;sound.observe(b.device,0);
  uint32_t light=b.device.lightStart,lastInput=b.device.lastInteraction;
  string deniedPath="/am1-net/in-"+firstKey+".wav";
  b.receive(other,firstKey);sound.observe(b.device,b.now);
  assert(Serial.lines==discardLine(other));
  assert(!b.device.awake && !*b.device.notice && b.device.lastInteraction==lastInput);
  assert(b.device.lightStart==light && b.device.lightCount==0 && !sound.due(b.device,b.now+60000,false));
  assert(b.device.count==0 && b.device.unread()==0 && !b.storage.byPath(deniedPath.c_str()));
  assert(!SD.exists(deniedPath.c_str()) && !SD.opens.count(deniedPath+".part"));
  assert(b.storage.wasDeleted(deniedPath.c_str()));
  b.receive(peer,secondKey);
  assert(b.device.awake && string(b.device.notice)=="New message" && b.device.historyCount(0)==1);
  b.device.play(b.now);assert(b.device.playback==am1::Playing);
}

void lostAckBeforeApproval(){
  Box b(true);auto& d=b.device;
  // Before a first snapshot, approval still comes from the manual contact book.
  b.receive(peer,firstKey);
  size_t before=scripted::requests.size();
  scripted::response=response(snapshotWith(other));
  for(int i=0;i<200 && scripted::requests.size()==before;++i)
    b.app.service(++b.now,am1app::kValidClock,true,true,true);
  assert(b.app.hasAppliedAllowlist() && b.app.takeAllowlistChange());
  assert(b.contacts.setAppAllowlist(b.app.relayAllowlist(),d)==0);
  d.sleep();
  b.receive(peer,firstKey); // Redelivery of the archived recording.
  assert(!d.awake && d.historyCount(0)==1 && SD.exists(d.historyAt(0,0)->path));
  {
    MessageReceiver interrupted(am1app::logDiscardedRelayAudio);
    interrupted.contactBook(b.contacts.book);interrupted.configure("relay",443,token.c_str(),own);
    scripted::response=audioOffer(peer,secondKey);before=scripted::requests.size();
    for(int i=0;i<100 && scripted::requests.size()==before;++i)
      interrupted.service(++b.now,d,b.storage,true,b.app.relayAllowlist());
    assert(interrupted.busy() && scripted::requests.size()==before+1);
  } // Lose power after the verified discard, before transmitting its ACK.
  assert(b.storage.begin(d));
  // Resume manual approval after unlink and simulate a retry of the same key.
  am1app::AppCredentials credentials;
  assert(credentials.forgetRevoked());
  b.app.begin(chip,own,true);
  assert(!b.app.relayAllowlist() && b.app.takeAllowlistChange());
  b.contacts.setAppAllowlist(b.app.relayAllowlist(),d);
  b.pollContacts(string("CONTACT ")+peer+" 1 416c6578\n");
  assert(b.contacts.book.items[0].active);
  d.sleep();b.receive(peer,secondKey);
  assert(!d.awake && d.historyCount(0)==1 && !SD.exists(("/am1-net/in-"+secondKey+".wav").c_str()));
}

void managedPairing(){
  Box b(true,snapshotWith(peer));auto& m=b.contacts.model;
  b.device.sleep();
  string remote=string("CONTACT ")+other+" 1 416c6578\n"; // Relay contradicts the app.
  b.pollContacts(remote+request(other,firstKey)+request(peer,secondKey,'O'));
  assert(m.pending==0 && b.device.contactRequests==0 && !b.device.awake && !*b.device.notice);
  assert(b.contacts.book.find(other)==-1 && b.contacts.book.items[0].active);
  b.pollContacts(remote+request(other,firstKey)+request(peer,secondKey),"ACCEPT "+secondKey);
  assert(!b.device.awake && m.pending==0 && !m.busy && !*m.notice);
  assert(m.pairingReadOnly);
  GFXcanvas16 actual(320,240),expected(320,240);
  ContactSettingsUI(actual).draw(m,b.contacts.book,b.now);
  ScreenStyle expectedScreen(expected);expectedScreen.sub("Managed in AM-1 app",170);
  assert(!memcmp(actual.getBuffer()+170*320,expected.getBuffer()+170*320,20*320*sizeof(uint16_t)));
  for(int row=0;row<3;++row){
    m.open();b.contacts.input('b',row,b.now,b.device);b.contacts.input('k',0,b.now,b.device);
    assert(row==0?m.page==am1contacts::Manage:row==1?m.page==am1contacts::MyBox:m.exit);
    assert(!m.busy);
  }
}

Allowlist parsedPolicy(const char* uuid){
  string json=snapshotWith(uuid);Allowlist list;am1app::SnapshotEnvelope envelope;
  assert(am1app::parseSnapshotAllowlist({json.data(),json.data()+json.size()},envelope,list)==am1app::AllowlistError::None);
  return list;
}
void preserveConversations(){
  Box b(false);auto& book=b.contacts.book;
  b.receive(peer,firstKey);
  string savedPath=b.device.historyAt(0,0)->path;
  auto wav=SD.files.at(savedPath)->bytes;
  strcpy(book.items[0].alias,"Kitchen");assert(book.save());
  b.device.sleep();b.pollContacts(string("CONTACT ")+peer+" 1 416c6578\n"+request(other,firstKey));
  b.contacts.model.page=am1contacts::RequestDetail;
  auto swapped=parsedPolicy(other),original=parsedPolicy(peer);
  assert(b.contacts.setAppAllowlist(&swapped,b.device)==0);
  assert(!b.device.contactRequests && !*b.device.notice && b.contacts.model.page==am1contacts::Home);
  assert(!book.items[0].active && string(book.label(0))=="Kitchen" && b.device.historyCount(0)==1);
  assert(book.find(other)==1 && book.items[1].active && string(book.label(1))=="Alex");
  assert(b.device.historyCount(1)==0 && SD.files.at(savedPath)->bytes==wav);
  assert(b.storage.rememberDiscardedDelivery(savedPath.c_str()) && !b.storage.wasDeleted(savedPath.c_str()));
  assert(b.device.historyAt(0,0)->path==savedPath);
  book.items[0].removePending=true;assert(book.save());
  assert(b.contacts.setAppAllowlist(&original,b.device)==0);
  assert(book.items[0].active && !book.items[0].removePending && string(book.label(0))=="Kitchen");
  assert(!book.items[1].active && book.count==2 && b.device.historyCount(0)==1);
  auto opens=SD.opens;
  assert(b.contacts.setAppAllowlist(&original,b.device)==0 && SD.opens==opens);
  ContactBook restored;assert(restored.begin(own,"",""));
  assert(restored.count==2 && restored.items[0].active && !restored.items[1].active && string(restored.label(0))=="Kitchen");

  // Every archived slot still belongs to its old UUID, even at capacity.
  for(int i=2;i<am1::Experience::contactCapacity;++i){
    snprintf(book.items[i].uuid,37,"%08x-1111-4111-8111-111111111111",i);
    ++book.count;
  }
  auto fresh=parsedPolicy("ffffffff-ffff-4fff-8fff-ffffffffffff");
  assert(b.contacts.setAppAllowlist(&fresh,b.device)==1 && book.count==16);
  assert(book.find(fresh.boxIds[0])==-1 && !book.items[0].active && b.device.historyCount(0)==1);
  b.contacts.setAppAllowlist(nullptr,b.device);
  assert(!b.contacts.model.pairingReadOnly);
  b.contacts.input('k',0,b.now,b.device);assert(b.contacts.model.page==am1contacts::Add);
}
void appliedEmpty(){
  Box b(true,snapshotWith(nullptr));assert(b.app.relayAllowlist() && b.app.relayAllowlist()->boxCount==0);
  assert(!b.contacts.book.items[0].active && b.contacts.model.pairingReadOnly);
  b.device.sleep();writeBudget=0;b.receive(peer,firstKey,false);writeBudget=-1;
  assert(b.device.count==0 && !b.device.awake);
  b.receive(peer,firstKey);b.receive(other,secondKey);
  assert(b.device.count==0 && !b.device.awake && Serial.lines==discardLine(peer)+discardLine(peer)+discardLine(other));
  b.pollContacts(request(peer,firstKey));assert(!b.device.awake && !b.device.contactRequests);
}
int main(){
  legacyBehavior(false);legacyBehavior(true);
  silenceAndAdmission();appliedEmpty();managedPairing();preserveConversations();lostAckBeforeApproval();
  std::cout<<"Allowlist scope, relay audio and ACKs, silent pairing, dial rendering, stable contact slots and capacity passed\n";
}
