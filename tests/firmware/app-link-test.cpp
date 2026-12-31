#define AM1_FIRMWARE_RELEASE_VERSION "0123456789.ABCDEFGHIJ_abcdefgh-z"
#include <cassert>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <CapturedSerial.h>

#include "../../AppLinkUI.h"
#include "../../ArchiveBinding.h"
#include "../../DisplayCanvas.h"

using namespace am1app;
using std::string;
const char* device="11111111-1111-4111-8111-111111111111";
const char* chip="000000000001";
const string pickupToken(64,'a'), operational(64,'b'), discarded(64,'d');
const string code=R"({"code":"B-7H3A-92GF","box_number":"AM1-123456","expires_at":"2026-12-10T00:10:00.000Z","pickup_token":")"+pickupToken+R"("})";
const string pickup=R"({"state":"linked","box_number":"AM1-123456","device_secret":")"+operational+"\"}";
const char* bensBox="2318caa1-d22f-4c37-ad7f-5d12e5dc5d20";
const string snapshot=R"({"issued_at":"2026-12-10T00:00:00Z","snapshot_version":12,"request_id":"test-id","payload":{"allowlist":[{"userId":"5602d6d1-5aa7-4870-8305-a68cb61b0e7c","displayName":"Ben","phoneNumbers":["+13125550106"],"boxDeviceIds":["2318caa1-d22f-4c37-ad7f-5d12e5dc5d20"]}],"greeting":null}})";
const string waiting=R"({"state":"waiting"})";
Slice slice(const string& s) { return {s.data(),s.data()+s.size()}; }
string errorBody(const char* code) {
  return string(R"({"error":{"message":"test only","requestId":"server-error-id","retryable":false,"code":")")+code+"\"}}";
}
string response(int status,const string& body="",const string& headers="") {
  return "HTTP/1.1 "+std::to_string(status)+" Test\r\nX-Request-Id: server-echo\r\n"+headers+
    (status==204 ? "" : "Content-Length: "+std::to_string(body.size())+"\r\n")+"\r\n"+body;
}
string header(const string& wire,const string& name) {
  string prefix="\r\n"+name+": ";
  size_t at=wire.find(prefix);
  if (at==string::npos) return "";
  assert(wire.find(prefix,at+1)==string::npos);
  at+=prefix.size(); return wire.substr(at,wire.find("\r\n",at)-at);
}
string body(const string& wire) { return wire.substr(wire.find("\r\n\r\n")+4); }
std::set<string> wireIds;
auto& appNvs=Preferences::namespaces["am1-box"];
using Evidence = am1::TrialSyncEvidence;
std::map<string,Evidence> syncResults;
string latestSyncRequestId;
void observeOperationalSync(am1::TrialSyncObservation observation) {
  assert(validUUID(observation.requestId));
  latestSyncRequestId = observation.requestId;
  syncResults[observation.requestId] = observation.evidence;
}

bool contactsUsable=true;
bool applyTestContacts(const Allowlist&){return contactsUsable;}
struct Box {
  am1::FirmwareUpdateRecord update;
  LinkScheduler scheduler;
  AppLink client{scheduler,update, observeOperationalSync, applyTestContacts};
  uint32_t now=0;
  time_t epoch=0;
  bool mounted=true,storageReady=true,allowed=true;
  string expectedToken=pickupToken;
  Box(bool seed=true) {
    int64_t start; assert(parseUtc("2026-12-10T00:00:00Z",start)); epoch=start;
    if (seed) {
      SD.files.clear(); SD.capacity=64*1024*1024; writeBudget=-1;
      appNvs.clear(); Preferences::readBackOK=Preferences::beginOK=Preferences::writeOK=true;
      Preferences::removeOK=true;
    }
    client.begin(chip,device,mounted && storageReady);
  }
  time_t clock() const { return epoch+now/1000; }
  Frame frame(bool wifiConnected=true) const { return client.frame(now,clock(),wifiConnected); }
  void tick() { client.service(now,clock(),allowed,mounted,storageReady); }
  void quiet(uint32_t ms) {
    auto count=scripted::requests.size();
    uint32_t end=now+ms;
    while (!due(now,end)) {
      tick(); assert(!client.busy() && scripted::requests.size()==count);
      now+=std::min<uint32_t>(20,end-now);
    }
  }
  string exchange(Route route,const string& reply,uint32_t wait=35000) {
    assert(!client.busy() && !scripted::open);
    scripted::response=reply;
    size_t before=scripted::requests.size();
    uint32_t began=now;
    do {
      tick(); now+=5;
      if (now-began>wait) { fprintf(stderr,"Timed out waiting for %s\n",path(route)); assert(false); }
    } while (scripted::requests.size()==before);
    assert(!client.busy());
    const string& wire=scripted::requests.back();
    string expected=(route==Route::Snapshot ? string("GET ") : string("POST "))+path(route)+" HTTP/1.1\r\n";
    if (wire.find(expected)!=0) {
      fprintf(stderr,"Expected %s, got %.56s\n",path(route),wire.substr(0,wire.find("\r\n")).c_str());
      assert(false);
    }
    assert(scripted::hosts.back()==host && header(wire,"Host")==host);
    assert(header(wire,"X-AM1-Device")==device && header(wire,"Connection")=="close");
    assert(header(wire,"Accept-Encoding")=="identity" && header(wire,"Content-Length")==std::to_string(body(wire).size()));
    string id=header(wire,"X-Request-Id"); assert(validUUID(id.c_str()) && wireIds.insert(id).second);
    string key=header(wire,"Idempotency-Key"); assert(keyed(route) ? validUUID(key.c_str()) : key.empty());
    assert(header(wire,"Content-Type")==(route==Route::Snapshot ? "" : "application/json"));
    if (enrollment(route)) {
      assert(wire.find("\r\nAuthorization:")==string::npos && wire.find(operational)==string::npos);
      const string expectedBody=route==Route::Code ? "{}" : "{\"pickup_token\":\""+expectedToken+"\"}";
      assert(body(wire)==expectedBody);
    } else {
      assert(header(wire,"Authorization")=="Bearer "+operational && wire.find(expectedToken)==string::npos);
    }
    return wire;
  }
  void legacyServer() {
    // Exercise the separate routes in isolation. No HTTP response enables them now.
    scheduler.polls.legacy=true;
  }
  void linkCombined() {
    exchange(Route::Code,response(200,code));
    exchange(Route::Pickup,response(200,pickup));
    assert(frame().state==LinkState::linked && !client.hasAppliedAllowlist() && !client.messageAllowlist());
  }
  void link() { linkCombined(); legacyServer(); }
};

void setupWhileOffline() {
  Box b;
  b.epoch=0;
  b.allowed=false;
  b.quiet(2000);
  assert(b.frame(false).state==LinkState::needs_wifi);
  b.allowed=true;
  b.quiet(2000);
  assert(b.frame().state==LinkState::waiting_for_time);
  int64_t start;
  assert(parseUtc("2026-12-10T00:00:00Z",start));
  b.epoch=start;
  assert(b.frame().state==LinkState::waiting_for_code);
  b.tick();
  assert(b.client.busy() && b.frame().state==LinkState::requesting_code);
  b.allowed=false;
  b.tick();
  assert(!b.client.busy() && b.frame(false).state==LinkState::needs_wifi);
  b.allowed=true;
  b.exchange(Route::Code,response(200,code));
  assert(b.frame().state==LinkState::showing_code && b.frame(false).state==LinkState::showing_code);
  b.now+=10*60000;
  assert(b.frame(false).state==LinkState::needs_wifi && b.frame().state==LinkState::waiting_for_app);
}

void enrollmentAndProtection() {
  {
    Box b;
    assert(appNvs.empty() && b.frame().state==LinkState::waiting_for_code);
    b.allowed=false; b.quiet(2000); b.allowed=true;
    b.epoch-=kValidClock; b.quiet(2000); b.epoch+=kValidClock;
    b.exchange(Route::Code,response(200,code));
    Frame f=b.frame(); assert(f.state==LinkState::showing_code && f.minutesLeft==10);
    assert(string(f.challenge.code)=="B-7H3A-92GF" && string(f.challenge.box)=="AM1-123456" && f.challenge.until==b.epoch+600);
    assert(appNvs.at("pickup")=="AM1PK01 "+string(chip)+" "+pickupToken+" B-7H3A-92GF AM1-123456 2026-12-10T00:10:00.000Z");
    b.quiet(4980);
    b.exchange(Route::Pickup,response(202,waiting));
    b.quiet(4980);
    b.exchange(Route::Pickup,response(200,pickup));
    assert(b.frame().state==LinkState::linked && !appNvs.count("pickup") && appNvs.count("operational"));
    b.legacyServer();
    b.exchange(Route::Snapshot,response(200,snapshot),1000);
  }
  for (int status:{409,401}) {
    Box b; b.exchange(Route::Code,response(status,errorBody(status==409 ? "version_conflict" : "unauthenticated")));
    assert(b.frame().state==(status==409 ? LinkState::already_linked : LinkState::retired));
    b.quiet(kEnrollmentMs-50); b.exchange(Route::Code,response(200,code));
  }
  for (auto r:{string("HTTP/1.1 404 Disabled\r\n\r\n"),response(302),
               response(401,"<html>login</html>"),response(200,"login","Content-Type: text/html\r\n")}) {
    Box b; b.exchange(Route::Code,r);
    assert(b.frame().state==LinkState::attention);
    assert(string(b.frame().notice)==(r.find("404")!=string::npos ? "App routes disabled" : "App access protected"));
    b.quiet(kDisabledMs-50); b.exchange(Route::Code,response(200,code));
  }
  {
    Box b; b.exchange(Route::Code,response(429,errorBody("rate_limited"),"Retry-After: 122\r\n"));
    b.quiet(121900); b.exchange(Route::Code,response(200,code));
  }
  {
    Box b; b.exchange(Route::Code,response(400,errorBody("validation_failed")));
    b.quiet(950); b.exchange(Route::Code,response(200,code));
  }
  {
    Box b; string missingToken=code.substr(0,code.find(",\"pickup_token\""))+"}";
    b.exchange(Route::Code,response(200,missingToken));
    assert(!appNvs.count("pickup") && !b.frame().challenge.code[0]);
    b.quiet(950); b.exchange(Route::Code,response(200,code));
  }
  {
    Box b; b.exchange(Route::Code,response(422,errorBody("validation_failed"))); b.quiet(700000);
  }
}

void resumePendingPickup() {
  Box first; first.exchange(Route::Code,response(200,code));
  const string saved=appNvs.at("pickup");
  Box reboot(false); reboot.epoch+=480;
  assert(reboot.frame().state==LinkState::showing_code && reboot.frame().minutesLeft==2);
  assert(string(reboot.frame().challenge.code)=="B-7H3A-92GF");
  assert(!reboot.client.frame(0,0,true).challenge.code[0]);
  reboot.exchange(Route::Pickup,response(202,waiting));
  reboot.now+=120000;
  for (int i=0;i<2;++i) {
    reboot.exchange(Route::Pickup,response(202,waiting));
    assert(reboot.frame().state==LinkState::waiting_for_app && !reboot.frame().challenge.code[0]);
    assert(appNvs.at("pickup")==saved);
    reboot.quiet(kPickupMs-50);
  }
  // Claim just before expiry. The server can still release the secret afterwards.
  Box expired(false); expired.epoch+=700;
  assert(expired.frame().state==LinkState::waiting_for_app);
  expired.exchange(Route::Pickup,response(200,pickup));
  assert(expired.frame().state==LinkState::linked && !appNvs.count("pickup"));
}

void pickupFailuresAndReplacement() {
  Box b;
  scripted::stall=true;
  b.exchange(Route::Code,""); // Deadline after sending a code request.
  scripted::stall=false;
  b.quiet(950);
  b.exchange(Route::Code,response(200,code));
  const string saved=appNvs.at("pickup");
  scripted::stall=true;
  b.exchange(Route::Pickup,"");
  scripted::stall=false;
  assert(appNvs.at("pickup")==saved);
  b.exchange(Route::Pickup,response(503,errorBody("dependency_unavailable")));
  assert(appNvs.at("pickup")==saved);
  b.exchange(Route::Pickup,response(401,"<html>login</html>","Content-Type: text/html\r\n"));
  assert(string(b.frame().notice)=="App access protected" && appNvs.at("pickup")==saved);
  b.quiet(kDisabledMs-50);
  b.exchange(Route::Pickup,response(429,errorBody("rate_limited"),"Retry-After: 60\r\n"));
  b.quiet(59900); b.exchange(Route::Pickup,response(202,waiting));
  b.exchange(Route::Pickup,response(401,errorBody("unauthenticated")));
  assert(!appNvs.count("pickup") && b.frame().state==LinkState::waiting_for_code);
  b.quiet(950);
  string replacement=code;
  replacement.replace(replacement.find(pickupToken),64,discarded);
  b.exchange(Route::Code,response(200,replacement));
  b.expectedToken=discarded;
  b.exchange(Route::Pickup,response(200,pickup));
}

void credentialPersistence() {
  for (bool failRead:{false,true}) {
    Box b;
    if (failRead) Preferences::readBackOK=false;
    else Preferences::writeOK=false;
    size_t logStart=Serial.lines.size();
    b.exchange(Route::Code,response(200,code));
    assert(b.frame().state==LinkState::attention && !b.frame().challenge.code[0]);
    assert(Serial.lines.substr(logStart).find("[AM1APP bench]")==string::npos);
    Preferences::readBackOK=Preferences::writeOK=true;
    b.quiet(950); b.exchange(Route::Code,response(200,code));
    assert(b.frame().state==LinkState::showing_code);
  }
  {
    Box b; b.exchange(Route::Code,response(200,code));
    const string saved=appNvs.at("pickup");
    Preferences::writeOK=false;
    b.exchange(Route::Pickup,response(200,pickup));
    assert(!appNvs.count("operational") && b.frame().state==LinkState::attention && appNvs.at("pickup")==saved);
    Preferences::writeOK=true; Preferences::readBackOK=false;
    string unverified=pickup;
    unverified.replace(unverified.find(operational),operational.size(),discarded);
    b.exchange(Route::Pickup,response(200,unverified)); // put succeeded, read-back failed
    assert(b.frame().state==LinkState::attention && appNvs.at("pickup")==saved);
    Preferences::readBackOK=true;
    Preferences::removeOK=false; // Interrupt the last NVS action after operational read-back.
    b.exchange(Route::Pickup,response(200,pickup));
    assert(b.client.operational() && appNvs.at("pickup")==saved);
    Preferences::removeOK=true;
    Box reboot(false);
    assert(reboot.frame().state==LinkState::linked && !appNvs.count("pickup"));
    reboot.legacyServer();
    reboot.exchange(Route::Snapshot,response(200,"null"));
    assert(scripted::requests.back().find(discarded)==string::npos);
  }
  string saved=appNvs.at("operational");
  appNvs["operational"]="damaged";
  Box damaged(false); assert(damaged.frame().state==LinkState::attention); damaged.quiet(40000);
  assert(appNvs.at("operational")=="damaged");
  appNvs["operational"]=saved;
  const am1::FirmwareUpdateRecord idle;
  AppLink wrongChip(damaged.scheduler,idle); wrongChip.begin("000000000002",device,true);
  assert(!wrongChip.operational() && appNvs.at("operational")==saved);
  {
    Box b; appNvs["bootstrap"]="untouched legacy value";
    b.exchange(Route::Code,response(200,code));
    string valid=appNvs.at("pickup");
    for (string broken:{string("bad"),valid.substr(0,50),valid+"x",valid+" "+discarded,
                         string(valid).replace(valid.find(chip),12,"000000000002"),
                         string(valid).replace(valid.find(pickupToken),1,"Z"),
                         string(valid).replace(valid.find("B-7H3A"),1,"?")}) {
      appNvs["pickup"]=broken;
      Box reboot(false); assert(reboot.frame().state==LinkState::waiting_for_code && !appNvs.count("pickup"));
      reboot.exchange(Route::Code,response(200,code));
      assert(appNvs.at("pickup")==valid && appNvs.at("bootstrap")=="untouched legacy value");
    }
  }
}

void assertHealth(const string& wire,uint64_t version,const char* band,const char* status) {
  string data=body(wire);
  Field f[]={{"device_id"},{"reported_at"},{"request_id"},{"status"},{"applied_snapshot_version"},{"storage_band"},{"firmware_version"},{"update_state"},{"last_update_error"}};
  assert(JsonReader(slice(data)).fields(f));
  string id=header(wire,"X-Request-Id");
  char stamp[32]; int64_t seconds=0;
  assert(JsonReader::ascii(f[1].value,stamp,sizeof(stamp)) && parseUtc(stamp,seconds));
  string exact=string("{\"device_id\":\"")+device+"\",\"reported_at\":\""+stamp+"\",\"request_id\":\""+id+"\",\"status\":\""+status+
      "\",\"applied_snapshot_version\":"+std::to_string(version)+",\"storage_band\":\""+band+
      "\",\"firmware_version\":\""+am1::firmwareReleaseVersion+"\",\"update_state\":\"idle\",\"last_update_error\":null}";
  assert(data==exact);
}

const string hashA(64,'a'),hashB(64,'b');
string checkInJson(string hash=hashA) {
  return R"({"config_version":12,"group_config_version":9,"direct_waiting":false,"group_waiting":false,"snapshot_hash":")"+hash+"\"}";
}
void checkInProtocol() {
  CheckIn parsed;
  string valid=checkInJson();
  assert(readCheckIn(slice(valid),parsed));
  assert(parsed.groupVersion==9 && !parsed.directWaiting && !parsed.groupWaiting);
  assert(!parsed.needsSnapshot(12,hashA.c_str(),false,false));
  assert(parsed.needsSnapshot(12,"",false,false));
  assert(parsed.needsSnapshot(11,hashA.c_str(),false,false));
  assert(parsed.needsSnapshot(12,hashB.c_str(),false,false));
  assert(parsed.needsSnapshot(12,hashA.c_str(),true,false));
  assert(parsed.needsSnapshot(12,hashA.c_str(),false,true));
  for (string hash:{hashA+"a",hashA.substr(1),"A"+hashA.substr(1),"g"+hashA.substr(1)})
    assert(!readCheckIn(slice(checkInJson(hash)),parsed));
  for (string bad:{valid+"x",valid.substr(0,valid.size()-1),valid.substr(0,valid.size()-1)+",\"extra\":0}",
                   string(valid).erase(1,valid.find(',')),
                   string(valid).replace(valid.find(":12"),3,":-1"),
                   string(valid).replace(valid.find(":9"),2,":\"9\""),
                   string(valid).replace(valid.find("false"),5,"0"),
                   string(valid).replace(valid.rfind("false"),5,"\"true\"")})
    assert(!readCheckIn(slice(bad),parsed));
}
void combinedCheckIn() {
  Box b; b.linkCombined();
  const auto ok=response(200,checkInJson());
  assertHealth(b.exchange(Route::CheckIn,ok),0,"ok","ok");
  assert(syncResults.at(latestSyncRequestId)==Evidence::Succeeded);
  assert(!b.scheduler.polls.legacy && b.scheduler.polls.groupVersion==9);
  uint32_t healthyAt=b.now-5;
  b.exchange(Route::Snapshot,response(200,snapshot));
  b.exchange(Route::Ack,response(204));
  assert(b.client.frame(healthyAt+74999,b.clock(),true).state==LinkState::connected);
  assert(b.client.frame(healthyAt+75000,b.clock(),true).state==LinkState::linked);
  b.quiet(27000);
  assertHealth(b.exchange(Route::CheckIn,ok,1500),12,"ok","ok");
  b.quiet(29500);
  const auto changed=response(200,checkInJson(hashB));
  b.exchange(Route::CheckIn,changed,1000);
  b.exchange(Route::Snapshot,response(200,"{}"));
  assert(b.frame().state==LinkState::attention);
  b.exchange(Route::Snapshot,response(200,snapshot));
  b.exchange(Route::CheckIn,changed);
  b.client.checkMessageCredential();
  b.exchange(Route::Snapshot,response(200,snapshot),1000);
  assert(*b.client.messageCredential());
  string next=checkInJson(hashB);
  next.replace(next.find(":12"),3,":13");
  next.replace(next.find("false"),5,"true");
  next.replace(next.find("false"),5,"true");
  b.exchange(Route::CheckIn,response(200,next));
  assert(b.scheduler.polls.direct && b.scheduler.polls.group);
  b.exchange(Route::Snapshot,response(200,string(snapshot).replace(snapshot.find(":12"),3,":13")));
  const auto ack=b.exchange(Route::Ack,response(503));
  b.now+=kCheckInMs;
  assertHealth(b.exchange(Route::CheckIn,response(200,next)),12,"ok","ok");
  assert(body(b.exchange(Route::Ack,response(204)))==body(ack));
  b.quiet(26000); // An ACK retry should not cause another snapshot fetch.
  b.mounted=false;
  assertHealth(b.exchange(Route::CheckIn,response(200,next)),13,"missing","degraded");
  assert(b.frame().state==LinkState::attention);
}
void missingCheckInStorm() {
  for (unsigned count:{1u,2u,3u,4u,5u,10000u,UINT32_MAX}) {
    const uint32_t base=count==1 ? 30000 : count==2 ? 60000 : count==3 ? 120000 : 240000;
    assert(nextCheckInDelayMs(Outcome::Legacy,count,0)==base);
    assert(nextCheckInDelayMs(Outcome::Legacy,count,base/4)==base+base/4);
    for (uint32_t jitter:{1u,7501u,60001u,UINT32_MAX}) {
      auto delay=nextCheckInDelayMs(Outcome::Legacy,count,jitter);
      assert(delay>=base && delay<=base+base/4);
    }
  }
  assert(nextCheckInDelayMs(Outcome::Heartbeat,10,UINT32_MAX)==30000);

  Box b; b.linkCombined();
  scripted::response=response(404,"missing","Content-Type: text/html\r\n");
  const auto before=scripted::requests.size();
  const auto start=b.now;
  uint32_t previous=0;
  size_t logs=Serial.lines.size();
  while (b.now-start<3600000) {
    auto count=scripted::requests.size();
    b.tick();
    assert(!b.scheduler.polls.legacy && !b.scheduler.polls.direct && !b.scheduler.polls.group);
    if (scripted::requests.size()!=count) {
      assert(scripted::requests.back().find(string("POST ")+path(Route::CheckIn)+" ")==0);
      const auto failures=count-before+1;
      if (failures>1) {
        const uint32_t base=30000u<<std::min<size_t>(failures-2,3);
        assert(b.now-previous>=base && b.now-previous<=base+base/4+500);
      }
      previous=b.now;
      auto line=Serial.lines.substr(logs);
      if (failures<=4) {
        assert(line.find("\"event\":\"CHECKIN_ROUTE_MISSING\",\"status\":404,\"consecutive_failures\":"+
                         std::to_string(failures)+",\"retry_in_ms\":")!=string::npos);
      } else assert(line.empty());
      logs=Serial.lines.size();
    }
    b.now+=5;
  }
  const auto total=scripted::requests.size()-before;
  assert(total>=15 && total<=18 && total<=3600000/kCheckInMs);
  printf("One hour of 404s: %zu check-ins, zero separate polls\n",total);
  b.exchange(Route::CheckIn,response(200,checkInJson()),301000);
  b.exchange(Route::Snapshot,response(200,snapshot));
  b.exchange(Route::Ack,response(204));
  b.quiet(26000);
  b.exchange(Route::CheckIn,response(404),3000);
  assert(Serial.lines.substr(logs).find("\"consecutive_failures\":1,")!=string::npos);
  b.exchange(Route::CheckIn,response(200,checkInJson()),38000);
}

void mixedCheckInFailures() {
  Box b; b.linkCombined();
  b.exchange(Route::CheckIn,response(404));
  b.exchange(Route::CheckIn,response(503),38000);
  b.quiet(900);
  b.exchange(Route::CheckIn,response(405),1500);
  b.quiet(59990);
  b.exchange(Route::CheckIn,response(200,"{}"),16000);
  b.exchange(Route::CheckIn,response(410),2400);
  b.quiet(119990);
  b.exchange(Route::CheckIn,response(200,checkInJson()),31000);
}

void interruptedCheckIn() {
  Box b; b.linkCombined();
  while (!b.client.busy() && b.now<10000) { b.tick(); b.now+=5; }
  assert(b.client.busy());
  b.allowed=false;
  b.tick();
  b.allowed=true;
  b.quiet(900);
  b.exchange(Route::CheckIn,response(200,checkInJson()),1500);
}

void checkInRecovery() {
  Box b; b.linkCombined();
  auto logs=Serial.lines.size();
  scripted::stall=true;
  b.exchange(Route::CheckIn,"");
  scripted::stall=false;
  assert(Serial.lines.substr(logs).find("app_timeout")!=string::npos);
  b.quiet(900);
  uint32_t maxRetry=1500;
  for (const auto& reply:{string(),response(503),response(200,"{}")}) {
    b.exchange(Route::CheckIn,reply,maxRetry-900+200); // Allow time for the exchange.
    maxRetry*=2;
    assert(!b.scheduler.polls.legacy && syncResults.at(latestSyncRequestId)!=Evidence::Succeeded);
    b.quiet(900);
  }
  assert(Serial.lines.substr(logs).find("early_eof")!=string::npos);
  assert(Serial.lines.substr(logs).find("CHECKIN_ROUTE_MISSING")==string::npos);
  for (int status:{405,410,501}) {
    logs=Serial.lines.size();
    b.exchange(Route::CheckIn,response(status),80000);
    assert(!b.scheduler.polls.legacy && syncResults.at(latestSyncRequestId)==Evidence::ServerRejected);
    assert(Serial.lines.substr(logs).find("CHECKIN_ROUTE_MISSING")!=string::npos);
    b.quiet(29990);
  }
  b.exchange(Route::CheckIn,response(200,checkInJson()),151000);
  b.exchange(Route::Snapshot,response(200,snapshot));
  b.exchange(Route::Ack,response(204));
  b.quiet(26000);
  b.exchange(Route::CheckIn,response(401,errorBody("unauthenticated")));
  assert(b.client.checkingLink() && b.client.operational() && !*b.client.messageCredential());
  b.quiet(9900);
  b.exchange(Route::CheckIn,response(200,checkInJson()),500);
  assert(!b.client.checkingLink() && *b.client.messageCredential());

  Box rollback;
  rollback.linkCombined();
  rollback.exchange(Route::CheckIn,response(200,checkInJson()));
  rollback.exchange(Route::Snapshot,response(200,snapshot));
  rollback.exchange(Route::Ack,response(204));
  rollback.exchange(Route::CheckIn,response(404));
  rollback.quiet(29990);
  rollback.exchange(Route::CheckIn,response(200,checkInJson()),8000);
  assert(!rollback.scheduler.polls.legacy);
}

const char* snapshotFiles[]={"/am1-box/app-snapshot0.bin","/am1-box/app-snapshot1.bin"};

// Reproduce PR #3's exact format. Keep the real Box UUID, credential epoch
// and generation that the running client saved before its simulated upgrade.
void replaceWithLegacySnapshot(const string& json) {
  for (auto path:snapshotFiles) {
    auto& bytes=SD.files.at(path)->bytes;
    bytes.resize(92+json.size());
    memcpy(bytes.data(),"AM1CFG01",8);
    memcpy(bytes.data()+92,json.data(),json.size());
    am1wav::put32(bytes.data()+84,am1store::crc(bytes.data()+92,json.size()));
    am1wav::put32(bytes.data()+88,am1store::crc(bytes.data(),88));
  }
}

void migrateLegacySnapshotOnBoot() {
  const string legacy=R"({"snapshot_version":12,"request_id":"old-id","issued_at":"2026-12-10T00:00:00Z","payload":{"allowlist":[{"userId":"old-user","displayName":"Ben","phoneNumbers":[]}]}})";
  for (int written:{0,1,2}) {
    Box old; old.link();
    old.exchange(Route::Snapshot,response(200,snapshot));
    old.exchange(Route::Ack,response(204));
    replaceWithLegacySnapshot(legacy);
    Box upgraded(false);
    assert(!upgraded.client.hasAppliedAllowlist() && !upgraded.client.findAllowlistedBox(bensBox));
    upgraded.legacyServer();
    upgraded.exchange(Route::Snapshot,response(200,legacy));
    assertHealth(upgraded.exchange(Route::Health,response(204)),0,"ok","degraded");
    for (auto path:snapshotFiles) assert(!memcmp(SD.files.at(path)->bytes.data(),"AM1CFG01",8));

    if (written<2) writeBudget=written*(92+snapshot.size())+3;
    upgraded.exchange(Route::Snapshot,response(200,snapshot));
    if (written<2) assert(!upgraded.client.findAllowlistedBox(bensBox));
    else {
      assert(upgraded.client.findAllowlistedBox(bensBox));
      upgraded.exchange(Route::Ack,response(204));
    }

    writeBudget=-1;
    Box reboot(false);
    if (!written) {
      assert(!reboot.client.findAllowlistedBox(bensBox));
      reboot.legacyServer();
      reboot.exchange(Route::Snapshot,response(200,snapshot));
    }
    // With one complete F1 copy, boot repaired and parsed it before networking.
    const auto* entry=reboot.client.findAllowlistedBox(bensBox);
    assert(entry && string(entry->displayName)=="Ben");
    const auto& bytes=SD.files.at(snapshotFiles[0])->bytes;
    assert(!memcmp(bytes.data(),"AM1CFG02",8) && bytes==SD.files.at(snapshotFiles[1])->bytes);
    reboot.exchange(Route::Ack,response(204));
  }
  // Even a legacy payload that happens to satisfy F1 must be refreshed.
  Box b; b.link();
  b.exchange(Route::Snapshot,response(200,snapshot));
  replaceWithLegacySnapshot(snapshot);
  Box reboot(false);
  reboot.legacyServer();
  reboot.exchange(Route::Snapshot,response(200,"null"));
  assertHealth(reboot.exchange(Route::Health,response(204)),0,"ok","degraded");
  assert(!reboot.client.findAllowlistedBox(bensBox));
}

void withholdAckAndKeepPreviousAllowlist() {
  Box b; b.link();
  b.exchange(Route::Snapshot,response(200,snapshot));
  b.exchange(Route::Ack,response(204));
  b.exchange(Route::Health,response(204));
  auto before=SD.files.at(snapshotFiles[0])->bytes;
  string next=snapshot;
  next.replace(next.find(":12"),3,":13");
  next.replace(next.find("test-id"),7,"snapshot-13");
  next.replace(next.find("Ben"),3,"Benjamin");
  string bad=next;
  bad.replace(bad.find("boxDeviceIds"),12,"oldField");
  b.now+=kSnapshotMs;
  b.exchange(Route::Health,response(204));
  size_t logStart=Serial.lines.size();
  b.exchange(Route::Snapshot,response(200,bad));
  assert(b.frame().state==LinkState::attention);
  auto line=Serial.lines.substr(logStart);
  assert(line.find("missing_box_device_ids")!=string::npos && line.find("\"snapshot_request_id\":\"snapshot-13\"")!=string::npos);
  assert(string(b.client.findAllowlistedBox(bensBox)->displayName)=="Ben");
  for (auto path:snapshotFiles) assert(before==SD.files.at(path)->bytes);
  Box offlineReboot(false);
  const auto* restored=offlineReboot.client.findAllowlistedBox(bensBox);
  assert(restored && string(restored->displayName)=="Ben");
  b.now+=kHealthMs;
  assertHealth(b.exchange(Route::Health,response(204)),12,"ok","degraded");
  // A later clean parse followed by a torn write still cannot replace Ben.
  writeBudget=3;
  b.exchange(Route::Snapshot,response(200,next));
  assert(b.frame().state==LinkState::attention && string(b.client.findAllowlistedBox(bensBox)->displayName)=="Ben");
  writeBudget=-1;
  b.exchange(Route::Snapshot,response(200,next));
  assert(string(b.client.findAllowlistedBox(bensBox)->displayName)=="Benjamin");
  assert(body(b.exchange(Route::Ack,response(204))).find("\"snapshot_version\":13")!=string::npos);

  // A refreshed list at the already confirmed version is published, even
  // when it removes the last Box. There is no second ACK in this session.
  string empty=next.substr(0,next.find("[{"))+"[]}}";
  b.now+=kSnapshotMs;
  b.exchange(Route::Health,response(204));
  b.exchange(Route::Snapshot,response(200,empty));
  assert(b.client.hasAppliedAllowlist() && !b.client.findAllowlistedBox(bensBox));
  Box recoveredEmpty(false);
  assert(recoveredEmpty.client.messageAllowlist() && !recoveredEmpty.client.findAllowlistedBox(bensBox));
  assertHealth(b.exchange(Route::Health,response(204)),13,"ok","ok");
  b.now+=kSnapshotMs;
  b.exchange(Route::Health,response(204));
  const auto committed=SD.files.at(snapshotFiles[0])->bytes;
  b.exchange(Route::Snapshot,response(200,snapshot));
  assert(b.frame().state==LinkState::attention && !b.client.findAllowlistedBox(bensBox));
  for (auto path:snapshotFiles) assert(committed==SD.files.at(path)->bytes);
  Box afterStale(false);
  assert(afterStale.client.messageAllowlist() && !afterStale.client.findAllowlistedBox(bensBox));
}

// The previous release already stored these two assignment snapshots, but had
// no archive owner marker. Boot with storage closed just as setup() does.
void installedCardUpgrade() {
  using am1::ArchiveAccess;
  Box old;
  old.link();
  Storage original;
  am1::Experience state;
  assert(original.begin(state));
  state.record(20);
  char path[64];
  am1store::pathFor(state.draft()->message.id,path,sizeof(path));
  std::vector<uint8_t> audio(44+2*7200,0x43);
  am1wav::header(audio.data(),8000,7200);
  File f=SD.open(path,FILE_WRITE);
  assert(f.write(audio.data(),audio.size())==audio.size());
  f.close();
  assert(state.finishRecording(900,path,930) && original.save(state));
  old.exchange(Route::Snapshot,response(200,snapshot));
  assert(!SD.exists("/am1-owner.bin"));
  const auto savedPairing=appNvs.at("operational");
  AppLink upgrade(old.scheduler,old.update);
  upgrade.begin(chip,device,false);
  auto& mirror=SD.files.at(snapshotFiles[1])->bytes;
  const auto saved=mirror;
  mirror.back()^=1;
  assert(upgrade.openAssignedArchive()==ArchiveAccess::Legacy && mirror!=saved);
  mirror=saved;
  memcpy(mirror.data()+48,bensBox,36);
  am1wav::put32(mirror.data()+88,am1store::crc(mirror.data(),88));
  assert(upgrade.openAssignedArchive()==ArchiveAccess::Legacy);
  mirror=saved;
  AppLink otherBox(old.scheduler,old.update);
  otherBox.begin(chip,bensBox,false);
  assert(otherBox.openAssignedArchive()==ArchiveAccess::Legacy);
  assert(!SD.exists("/am1-owner.bin"));
  SD.mkdir("/am1-v2"); // A stale directory cannot override matching evidence.
  SD.failRename=true;
  assert(upgrade.openAssignedArchive()==ArchiveAccess::Locked && !SD.exists("/am1-owner.bin"));
  SD.failRename=false;
  assert(upgrade.openAssignedArchive()==ArchiveAccess::Ready);
  Storage restored;
  am1::Experience next;
  assert(restored.begin(next) && next.draft()->state==am1::DraftReady);
  assert(!strcmp(next.draft()->message.path,path));
  std::vector<uint8_t> readback(audio.size());
  assert(SD.open(path,FILE_READ).read(readback.data(),readback.size())==readback.size());
  am1wav::Info info;
  assert(readback==audio && am1wav::parse(readback.data(),44,readback.size(),info));
  next.play(1000);
  assert(next.playback==am1::Playing);
  next.stop();
  next.record(2000);
  char newPath[64];
  am1store::pathFor(next.draft()->message.id,newPath,sizeof(newPath));
  assert(strcmp(newPath,path));
  f=SD.open(newPath,FILE_WRITE);
  assert(f.write(audio.data(),audio.size())==audio.size());
  f.close();
  assert(next.finishRecording(900,newPath,2900) && restored.save(next));
  assert(upgrade.openAssignedArchive()==ArchiveAccess::Ready && appNvs.at("operational")==savedPairing);
  assert(SD.exists(path));
}

void adoptUnboundCards() {
  for(auto layout:{"/am1-net","/am1-v2","/am1-box"}) {
    Box b;
    SD.mkdir(layout);
    assert(b.client.openAssignedArchive()==am1::ArchiveAccess::Locked);
    b.link();
    auto saved=appNvs;
    if (!strcmp(layout,"/am1-box")) {
      auto foreign=std::make_shared<FakeFileData>();
      foreign->bytes.resize(48);
      memcpy(foreign->bytes.data()+12,bensBox,36);
      SD.files["/am1-box/users0.bin"]=foreign;
      assert(b.client.openAssignedArchive()==am1::ArchiveAccess::Legacy);
      assert(!SD.exists("/am1-owner.bin"));
      SD.remove("/am1-box/users0.bin");
    }
    writeBudget=12;
    assert(b.client.openAssignedArchive()==am1::ArchiveAccess::Locked);
    assert(!SD.exists("/am1-owner.bin"));
    writeBudget=-1;
    SD.failRename=true;
    Box retry(false);
    assert(retry.client.openAssignedArchive()==am1::ArchiveAccess::Locked);
    SD.failRename=false;
    Box reboot(false);
    assert(reboot.client.openAssignedArchive()==am1::ArchiveAccess::Ready);
    assert(SD.exists(layout) && SD.exists("/am1-owner.bin") && saved==appNvs);
    assert(reboot.client.openAssignedArchive()==am1::ArchiveAccess::Ready);
  }
}

void durableConfigAndCheckIn() {
  Box b; b.link();
  b.exchange(Route::Snapshot,response(200,snapshot));
  for (auto path:{"/am1-box/app-snapshot0.bin","/am1-box/app-snapshot1.bin"}) {
    auto& bytes=SD.files.at(path)->bytes;
    assert(bytes.size()>=snapshot.size() && !memcmp(bytes.data()+bytes.size()-snapshot.size(),snapshot.data(),snapshot.size()));
  }
  string ack=b.exchange(Route::Ack,response(503,errorBody("dependency_unavailable")));
  assert(body(ack)==string("{\"device_id\":\"")+device+"\",\"snapshot_version\":12,\"request_id\":\""+header(ack,"X-Request-Id")+"\"}");
  assertHealth(b.exchange(Route::Health,response(204)),0,"ok","ok");
  string retry=b.exchange(Route::Ack,response(204));
  assert(body(retry)==body(ack) && header(retry,"Idempotency-Key")==header(ack,"Idempotency-Key"));
  string h=b.exchange(Route::Health,response(503,errorBody("internal")));
  assertHealth(h,12,"ok","ok");
  string h2=b.exchange(Route::Health,response(204));
  assert(body(h2)==body(h) && header(h2,"Idempotency-Key")==header(h,"Idempotency-Key"));
  assert(b.frame().state==LinkState::connected);
  string next=b.exchange(Route::Health,response(204));
  assert(header(next,"Idempotency-Key")!=header(h,"Idempotency-Key") && body(next)!=body(h));
  // An interrupted second copy still has to be repaired before reboot ACK.
  SD.files.at("/am1-box/app-snapshot1.bin")->bytes.back()^=1;
  Box reboot(false);
  string bootAck=reboot.exchange(Route::Ack,response(422,errorBody("validation_failed")));
  assert(header(bootAck,"Idempotency-Key")!=header(ack,"Idempotency-Key"));
  assert(SD.files.at("/am1-box/app-snapshot0.bin")->bytes==SD.files.at("/am1-box/app-snapshot1.bin")->bytes);
  reboot.legacyServer();
  assertHealth(reboot.exchange(Route::Health,response(204)),0,"ok","ok");
  reboot.exchange(Route::Snapshot,response(200,snapshot));
  reboot.exchange(Route::Ack,response(204));
  using am1::ArchiveAccess;
  const string firstEpoch=reboot.client.assignment();
  SD.mkdir("/am1-box");
  assert(reboot.client.openAssignedArchive()==ArchiveAccess::Ready);
  const auto marker=SD.files.at("/am1-owner.bin")->bytes;
  assert(reboot.client.openAssignedArchive()==ArchiveAccess::Ready);
  LinkScheduler otherScheduler; AppLink other(otherScheduler,reboot.update);
  other.begin(chip,bensBox,false);
  assert(other.openAssignedArchive()==ArchiveAccess::Locked);
  reboot.exchange(Route::Health,response(409,errorBody("box_not_linked")));
  assert(reboot.client.openAssignedArchive()==ArchiveAccess::Locked);
  assert(!appNvs.count("operational") && !reboot.client.hasAppliedAllowlist() && !reboot.client.messageAllowlist());
  reboot.link();
  assert(firstEpoch!=reboot.client.assignment());
  assert(reboot.client.openAssignedArchive()==ArchiveAccess::Locked);
  assert(SD.files.at("/am1-owner.bin")->bytes==marker);
  reboot.exchange(Route::Snapshot,response(200,"null")); // prior assignment's version cannot be re-ACKed
  assert(!reboot.client.findAllowlistedBox(bensBox));
  assertHealth(reboot.exchange(Route::Health,response(204)),0,"ok","ok");
}

void unhealthyCheckIn() {
  {
    Box b; b.link();
    b.exchange(Route::Snapshot,response(503,errorBody("dependency_unavailable")));
    assertHealth(b.exchange(Route::Health,response(204)),0,"ok","ok");
  }
  for (int problem=0;problem<5;problem++) {
    Box b; b.link();
    if (problem==0) writeBudget=4;
    if (problem==1) b.mounted=false;
    if (problem==2) b.storageReady=false;
    if (problem==4) SD.capacity=Storage::reserveBytes;
    b.exchange(Route::Snapshot,response(200,problem==3 ? string(kSnapshotBytes+1,'x') :
                                          problem==4 ? string("null") : snapshot));
    assertHealth(b.exchange(Route::Health,response(204)),0,problem==1?"missing":problem==2?"error":problem==4?"full":"ok","degraded");
    if (problem==3) assert(Serial.lines.find("snapshot_too_large")!=string::npos);
  }
  Box b; b.link();
  b.epoch=0; b.quiet(40000); b.epoch=1800000000;
  b.exchange(Route::Snapshot,response(200," null\r\n"));
  SD.capacity=15*1024*1024;
  assertHealth(b.exchange(Route::Health,response(204)),0,"low","ok");
  b.now+=10000;
  string old=b.exchange(Route::Health,response(503,errorBody("internal")));
  b.allowed=false; b.quiet(6000); b.allowed=true;
  string current=b.exchange(Route::Health,response(204));
  assert(body(old)!=body(current) && header(old,"Idempotency-Key")!=header(current,"Idempotency-Key"));
}

void recoveryAndTerminalResponses() {
  {
    Box b; b.link();
    writeBudget=92+snapshot.size()+3; // Second file tears after one complete copy.
    b.exchange(Route::Snapshot,response(200,snapshot));
    assertHealth(b.exchange(Route::Health,response(204)),0,"ok","degraded");
    writeBudget=-1;
    Box reboot(false);
    reboot.exchange(Route::Ack,response(204));
    assert(SD.files.at("/am1-box/app-snapshot0.bin")->bytes==SD.files.at("/am1-box/app-snapshot1.bin")->bytes);
  }
  {
    Box b; b.link();
    b.exchange(Route::Snapshot,response(409,errorBody("box_not_linked")));
    assert(!appNvs.count("operational"));
    b.exchange(Route::Code,response(200,code));
  }
  {
    Box b; b.link(); b.exchange(Route::Snapshot,response(200,snapshot));
    b.exchange(Route::Ack,response(204));
    auto& bytes=SD.files.at("/am1-box/app-snapshot0.bin")->bytes;
    for (auto secret:{pickupToken,operational})
      assert(std::search(bytes.begin(),bytes.end(),secret.begin(),secret.end())==bytes.end());
    bytes.back()^=1; SD.files.at("/am1-box/app-snapshot1.bin")->bytes.back()^=1;
    auto damaged=bytes;
    Box reboot(false);
    reboot.legacyServer();
    reboot.exchange(Route::Snapshot,response(200,snapshot));
    assertHealth(reboot.exchange(Route::Health,response(204)),0,"ok","degraded");
    assert(bytes==damaged); // Never overwrite two untrusted copies.
  }
  {
    Box b; b.link(); b.exchange(Route::Snapshot,response(200,snapshot));
    b.mounted=false;
    assertHealth(b.exchange(Route::Health,response(204)),0,"missing","degraded");
    b.now+=kHealthMs;
    assertHealth(b.exchange(Route::Health,response(204)),0,"missing","degraded");
    b.mounted=true;
    b.exchange(Route::Ack,response(422,errorBody("idempotency_key_reused")));
    b.exchange(Route::Health,response(204));
    b.exchange(Route::Snapshot,response(200,snapshot));
    b.exchange(Route::Health,response(204)); // Same version cannot replay the rejected ACK.
  }
  {
    Box b; b.link();
    string exact=snapshot+string(kSnapshotBytes-snapshot.size(),' ');
    b.exchange(Route::Snapshot,response(200,exact)); b.exchange(Route::Ack,response(204));
    for (auto path:{"/am1-box/app-snapshot0.bin","/am1-box/app-snapshot1.bin"}) {
      auto& bytes=SD.files.at(path)->bytes;
      assert(bytes.size()>=exact.size() && !memcmp(bytes.data()+bytes.size()-exact.size(),exact.data(),exact.size()));
    }
  }
}

void timeoutAndRateBudgets() {
  Box b;
  // Lost responses still consume the five-code budget.
  scripted::stall=true;
  for (int i=0;i<5;i++) b.exchange(Route::Code,"");
  scripted::stall=false;
  b.quiet(599990-b.now);
  b.exchange(Route::Code,response(200,code));

  {
    Box interrupted; interrupted.tick(); assert(interrupted.client.busy());
    interrupted.allowed=false; interrupted.tick(); interrupted.allowed=true;
    interrupted.quiet(990); interrupted.exchange(Route::Code,response(200,code));
  }
  {
    Box linked; linked.link(); auto saved=appNvs.at("operational");
    scripted::stall=true; linked.exchange(Route::Snapshot,""); scripted::stall=false;
    assert(linked.client.operational() && appNvs.at("operational")==saved);
    linked.exchange(Route::Health,response(204));
  }

  LinkScheduler scheduler;
  AppHTTP http(scheduler);
  char id[37]; freshUuid(id);
  scripted::response=response(200,code);
  uint32_t nearWrap=UINT32_MAX-500;
  http.begin(Route::Code,device,"",id,"{}","",nearWrap);
  for (uint32_t elapsed=0;elapsed<=30000;elapsed+=10000) http.service(nearWrap+elapsed);
  assert(http.finished() && string(http.reply.failure)=="app_timeout");
  Timer timer; timer.after(nearWrap,1000);
  assert(!timer.ready(nearWrap+999) && timer.ready(nearWrap+1000));
}

void verifyMessagingCredential() {
  Box b; b.link();
  assert(string(b.client.messageCredential())==operational);
  b.client.checkMessageCredential();
  assert(!*b.client.messageCredential() && appNvs.count("operational"));
  const auto denied=response(401,errorBody("unauthenticated"));
  const auto saved=appNvs.at("operational");
  b.exchange(Route::Snapshot,denied);
  assert(b.client.operational() && !*b.client.messageCredential());
  assert(appNvs.at("operational")==saved && string(b.frame().notice)=="Checking app link");
  b.exchange(Route::Health,response(204));
  assert(string(b.client.messageCredential())==operational && !appNvs.count("auth-retry"));

  // Three separate requests in a burst, across restart. No erase until a
  // fresh rejection after the window, even when the first two are durable.
  Box first(false);
  first.legacyServer();
  first.exchange(Route::Snapshot,denied);
  first.exchange(Route::Health,denied);
  Box burst(false);
  assert(!*burst.client.messageCredential());
  burst.legacyServer();
  burst.exchange(Route::Snapshot,denied);
  assert(appNvs.at("operational")==saved);
  Box late(false);
  late.now=1801000;
  late.legacyServer();
  late.exchange(Route::Snapshot,denied);
  assert(!late.client.operational() && !appNvs.count("operational"));
  late.exchange(Route::Code,response(200,code));

  Box failedWrite;
  failedWrite.link();
  Preferences::writeOK=false;
  failedWrite.exchange(Route::Snapshot,denied);
  failedWrite.exchange(Route::Health,denied);
  failedWrite.now+=1801000;
  failedWrite.legacyServer();
  failedWrite.exchange(Route::Health,denied);
  assert(failedWrite.client.operational());
  Preferences::writeOK=true;
  failedWrite.now+=10001;
  failedWrite.exchange(Route::Health,response(204));
  assert(string(failedWrite.client.messageCredential())==operational);

  Box spread;
  spread.link();
  spread.exchange(Route::Snapshot,denied);
  spread.now+=900000;
  spread.legacyServer();
  spread.exchange(Route::Health,denied);
  assert(spread.client.operational());
  spread.now+=900000;
  spread.legacyServer();
  spread.exchange(Route::Health,denied);
  assert(!spread.client.operational());
  AuthFailures strikes{1800000000,2,123};
  assert(!strikes.confirmed(1800001799) && strikes.confirmed(1800001800));
  auto rewind=strikes.afterDenial(1799999999);
  assert(rewind.count==1 && rewind.first==1799999999);
}

void firmwareHealthAndSyncEvidence() {
  const char* names[]={"idle","downloading","verifying","trial_boot","rolled_back","failed"};
  static_assert(sizeof(am1::firmwareReleaseVersion)==33);
  for (unsigned index=0; index<6; ++index) {
    am1::FirmwareUpdateRecord update;
    update.updateState=static_cast<am1::UpdateState>(index);
    if (update.updateState==am1::UpdateState::TrialBoot) update.trialSequence=2;
    memset(update.lastUpdateError,'a',64);
    Write sample;
    freshUuid(sample.id); freshUuid(sample.key);
    assert(buildWrite(sample,Route::Health,device,kMaxVersion,kValidClock,Band::Missing,true,update));
    string json=sample.body;
    Field fields[]={{"firmware_version"},{"update_state"},{"last_update_error"}};
    assert(JsonReader(slice(json)).fields(fields));
    assert(fields[0].value.equals(("\""+string(am1::firmwareReleaseVersion)+"\"").c_str()));
    assert(fields[1].value.equals(("\""+string(names[index])+"\"").c_str()));
    assert(fields[2].value.equals(("\""+string(64,'a')+"\"").c_str()));
    assert(json.find("\"applied_snapshot_version\":9007199254740991")!=string::npos);
    char wire[1024];
    assert(buildRequest(wire,sizeof(wire),Route::Health,device,operational.c_str(),sample.id,sample.body,sample.key));
    assert(body(wire)==json);
    if (index==1) printf("Maximum health body: %zu/%zu bytes including NUL\n",json.size()+1,sizeof(sample.body));
  }
  auto result=[](const string& wire) { return syncResults.at(header(wire,"X-Request-Id")); };
  Box b;
  assert(result(b.exchange(Route::Code,response(200,code)))!=Evidence::Succeeded);
  assert(result(b.exchange(Route::Pickup,response(200,pickup)))!=Evidence::Succeeded);
  b.legacyServer();
  assert(result(b.exchange(Route::Snapshot,response(200,snapshot)))==Evidence::Succeeded);
  assert(result(b.exchange(Route::Ack,response(204)))!=Evidence::Succeeded);
  b.update.updateState=am1::UpdateState::RolledBack;
  strcpy(b.update.lastUpdateError,am1::offlineSelfTestError);
  const string report=b.exchange(Route::Health,response(204));
  assert(result(report)==Evidence::Succeeded);
  assert(body(report).find("\"update_state\":\"rolled_back\",\"last_update_error\":\"offline_during_self_test\"}")!=string::npos);
  strcpy(b.update.lastUpdateError,"self_test_timeout");
  b.now += kHealthMs;
  assert(body(b.exchange(Route::Health,response(204))).find("\"last_update_error\":\"self_test_timeout\"")!=string::npos);

  for (int status : {301,401,403,422,503}) {
    Box rejected; rejected.link();
    assert(result(rejected.exchange(Route::Snapshot,response(status)))==Evidence::ServerRejected);
  }
  Box offline; offline.link();
  scripted::stall=true;
  assert(result(offline.exchange(Route::Snapshot,""))==Evidence::NoResponse);
  scripted::stall=false;
  assert(result(offline.exchange(Route::Health,response(200,"login","Content-Type: text/html\r\n")))==Evidence::ServerRejected);
  Box partial; partial.link();
  assert(result(partial.exchange(Route::Snapshot,"HTTP/1.1 200 OK\r\nContent-Length: 16\r\n\r\n{"))==Evidence::Inconclusive);
  assert(result(partial.exchange(Route::Health,response(201)))==Evidence::Inconclusive);
  contactsUsable=false;
  Box full; full.link();
  assert(result(full.exchange(Route::Snapshot,response(200,snapshot)))==Evidence::Inconclusive);
  assertHealth(full.exchange(Route::Health,response(204)),0,"ok","degraded");
  Box fullAgain(false);
  assert(fullAgain.frame().state==LinkState::attention);
  fullAgain.legacyServer();
  fullAgain.exchange(Route::Snapshot,response(200,snapshot));
  assertHealth(fullAgain.exchange(Route::Health,response(204)),0,"ok","degraded");
  contactsUsable=true;
  Box repaired(false);
  repaired.exchange(Route::Ack,response(204));
  Box malformed; malformed.link();
  assert(result(malformed.exchange(Route::Snapshot,response(200,"{}")))==Evidence::Inconclusive);

  Box interrupted; interrupted.linkCombined();
  const size_t completed = scripted::requests.size();
  scripted::response = "HTTP/1.1 403 Forbidden\r\n"; // No further headers or body.
  const uint32_t start = interrupted.now;
  while (syncResults.at(latestSyncRequestId) != Evidence::ServerRejected) {
    interrupted.tick();
    interrupted.now += 5;
    assert(interrupted.now - start < 35000);
  }
  assert(interrupted.client.busy() && scripted::requests.size() == completed);
  interrupted.allowed = false;
  interrupted.tick();
  assert(result(scripted::requests.back()) == Evidence::ServerRejected);

  Box connecting; connecting.link();
  const uint32_t waiting = connecting.now;
  while (!connecting.client.busy()) {
    connecting.tick();
    connecting.now += 5;
    assert(connecting.now - waiting < 35000);
  }
  connecting.now += 15000; // The connect stage expired before TLS made progress.
  connecting.tick();
  assert(!connecting.client.busy() && syncResults.at(latestSyncRequestId) == Evidence::NoResponse);
}

void protocolBoundaries() {
  SnapshotEnvelope envelope;
  assert(readSnapshotEnvelope(slice(snapshot),envelope)==AllowlistError::None && envelope.version==12);
  for (string bad:{snapshot.substr(0,snapshot.size()-1),snapshot+"x",
                   string(R"({"snapshot_version":1,"snapshot_version":2,"payload":{}})"),
                   string(R"({"snapshot_version":-1,"payload":{}})"),
                   string(snapshot).replace(snapshot.find(":12"),3,":0")})
    assert(readSnapshotEnvelope(slice(bad),envelope)!=AllowlistError::None);
  for (string bad:{R"({"a":1,"\u0061":2})",R"({"a":{"x":0,"x":1}})",R"({"a":"\uD800"})",R"({"a":1e})",
                   R"({"a":[,]})",R"({"a":01})",R"({"a":true,})"}) {
    Field f[]={{"a"}}; assert(!JsonReader(slice(bad)).fields(f));
  }
  for (string bad:{R"({"state":"linked"})",R"({"state":"linked","device_secret":false,"box_number":"T"})",
                   R"({"state":"linked","device_secret":"bad","box_number":"T"})"}) {
    char secret[65]{},box[49]{}; assert(!readPickup(slice(bad),secret,box));
  }
  PickupRecord out;
  assert(!readCode(slice(R"({"code":"B-0000-0000","box_number":"T","expires_at":0})"),out));
  for (string bad:{string(code).replace(code.find(pickupToken),64,"short"),
                   string(code).replace(code.find(pickupToken),1,"A"),
                   string(code).erase(code.find(",\"pickup_token\"")).append("}"),
                   string(code).replace(code.find("B-7H3A"),6,"B-7H3K")}) {
    assert(!readCode(slice(bad),out));
  }
  PickupBody pickupBody{};
  assert(!buildPickupBody("invalid",pickupBody));
  char request[400],id[37]; freshUuid(id);
  assert(!buildRequest(request,sizeof(request),Route::Snapshot,device,"invalid",id,"",""));
  assert(buildRequest(request,sizeof(request),Route::Code,device,operational.c_str(),id,"{}",""));
  assert(!strstr(request,"Authorization") && !strstr(request,operational.c_str()));
  int64_t instant;
  assert(!parseUtc("2026-02-29T00:00:00Z",instant) && parseUtc("2028-02-29T00:00:00Z",instant));
  uint64_t minimum=Storage::recordingAdmissionBytes+Storage::reserveBytes;
  assert(storageBand(false,false,0)==Band::Missing && storageBand(true,false,minimum)==Band::Error);
  assert(storageBand(true,true,minimum-1)==Band::Full && storageBand(true,true,minimum)==Band::Low);
  uint64_t low=uint64_t(kLowStorageRecordingsThreshold)*am1audio::maxWavBytes;
  assert(storageBand(true,true,low-1)==Band::Low && storageBand(true,true,low)==Band::Ok);
  for (unsigned attempt:{1u,12u,1000u}) assert(retryDelay(attempt,UINT32_MAX)<=300000);
  {
    Box b; b.exchange(Route::Code,response(200,code,"Transfer-Encoding: chunked\r\n"));
    assert(Serial.lines.find("unsupported_transfer_encoding")!=string::npos);
  }
  {
    Box b; b.link(); b.exchange(Route::Snapshot,"HTTP/1.1 200 OK\r\nContent-Length: 9000\r\n\r\n");
    assertHealth(b.exchange(Route::Health,response(204)),0,"ok","degraded");
  }
  {
    Box b; b.link(); b.exchange(Route::Snapshot,response(401,"<html>protected</html>"));
    assert(appNvs.count("operational") && string(b.frame().notice)=="App access protected");
  }
  {
    Box b; b.link();
    b.exchange(Route::Snapshot,response(401,R"({"error":{"code":"unauthenticated"}})"));
    assert(appNvs.count("operational") && string(b.frame().notice)=="App access protected");
  }

}

void appLinkScreen(const char* preview) {
  Box b;
  b.exchange(Route::Code,response(200,code));
  auto frame=b.frame();
  GFXcanvas16 full(320,240);
  DisplayCanvas band;
  AppLinkUI fullUI(full),bandUI(band);
  for (LinkState state:{LinkState::needs_wifi,LinkState::waiting_for_time,LinkState::waiting_for_code,
                        LinkState::requesting_code,LinkState::showing_code,LinkState::waiting_for_app,
                        LinkState::already_linked,LinkState::retired,LinkState::linked,LinkState::connected,LinkState::attention}) {
    frame.state=state; frame.notice="App access protected";
    const bool online=state!=LinkState::needs_wifi;
    for (bool settings:{false,true}) {
      fullUI.draw(frame,online,settings);
      for (int y=0;y<240;y+=DisplayCanvas::bandRows) {
        band.beginBand(y); bandUI.draw(frame,online,settings,y,y+DisplayCanvas::bandRows);
        assert(!memcmp(full.getBuffer()+320*y,band.getBuffer(),320*DisplayCanvas::bandRows*sizeof(uint16_t)));
      }
    }
  }
  // Check the public code glyphs and color on the same surface used for the preview.
  frame=b.frame(); fullUI.draw(frame,true,false);
  GFXcanvas16 expected(320,27);
  SmoothFont::draw(expected,"B-7H3A-92GF",16,0,3,ScreenStyle::yellow,0);
  assert(!memcmp(full.getBuffer()+320*48,expected.getBuffer(),320*27*sizeof(uint16_t)));
  if (preview) {
    std::ofstream ppm(preview,std::ios::binary);
    ppm<<"P6\n320 240\n255\n";
    for (int i=0;i<320*240;i++) {
      uint16_t p=full.getBuffer()[i];
      char rgb[]={char((p>>11)*255/31),char(((p>>5)&63)*255/63),char((p&31)*255/31)};
      ppm.write(rgb,3);
    }
    assert(ppm.good());
  }
  am1::Experience home;
  assert(showAppLinkFrame(home,false,8000) && !showAppLinkFrame(home,true,8000));
  home.record(9000); assert(!showAppLinkFrame(home,false,18000));
  assert(home.finishRecording(1000,"test.wav",19000) && !showAppLinkFrame(home,false,28000));
  home.play(30000); assert(!showAppLinkFrame(home,false,40000));
  home.browse(1,41000); assert(!showAppLinkFrame(home,false,41000)); // Settings tile is usable immediately.
  home.click(41001); home.browse(5,41002); home.click(41003);
  assert(home.view==am1::AppLinkSettings && showAppLinkFrame(home,true,41003));
  home.click(41004); assert(home.view==am1::SettingsMenu);
  home.click(41005); home.record(41006); assert(home.view==am1::SettingsMenu);
  home.browse(-4,41007); home.click(41008);
  assert(home.view==am1::WiFiSettings && !showAppLinkFrame(home,false,60000));
}

int main(int argc,char** argv) {
  appLinkScreen(argc>1 ? argv[1] : nullptr);
  setupWhileOffline();
  enrollmentAndProtection();
  resumePendingPickup();
  pickupFailuresAndReplacement();
  credentialPersistence();
  installedCardUpgrade();
  adoptUnboundCards();
  checkInProtocol(); combinedCheckIn(); missingCheckInStorm(); mixedCheckInFailures(); interruptedCheckIn(); checkInRecovery();
  durableConfigAndCheckIn();
  migrateLegacySnapshotOnBoot();
  withholdAckAndKeepPreviousAllowlist();
  unhealthyCheckIn();
  recoveryAndTerminalResponses();
  timeoutAndRateBudgets();
  verifyMessagingCredential();
  protocolBoundaries();
  firmwareHealthAndSyncEvidence();
  for (auto& secret:{pickupToken,operational,discarded}) assert(Serial.lines.find(secret)==string::npos);
  assert(Serial.lines.find("B-7H3A-92GF")==string::npos);
  for (auto evidence:{"server-error-id","server-echo","credential_save_failed","app_routes_disabled","health_sent",
                      "snapshot_acked","dependency_unavailable","app_timeout"}) {
    assert(Serial.lines.find(evidence)!=string::npos);
  }
  printf("AM-1 app link and check-in passed (%zu scripted requests checked, full and band rendering in both views)\n",wireIds.size());
}
