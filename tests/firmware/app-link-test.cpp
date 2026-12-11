#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <set>
#include <string>

struct CapturedSerial {
  std::string lines;
  void printf(const char* format,...) {
    char buffer[1024]; va_list args;
    va_start(args,format);
    int n=vsnprintf(buffer,sizeof(buffer),format,args);
    va_end(args);
    assert(n>=0 && size_t(n)<sizeof(buffer));
    lines+=buffer;
  }
} Serial;

#include "../../AppLink.h"
#include "../../ContactHTTP.h"
#include "../../RelayEndpoint.h"

using namespace am1app;
using std::string;
const char* device="11111111-1111-4111-8111-111111111111";
const char* chip="000000000001";
const string bootstrap(64,'a'), operational(64,'b'), relayFixture(64,'c'), discarded(64,'d');
const string code=R"({"code":"B-2222-3333","box_number":"TEST-BOX","expires_at":"2026-12-10T00:10:00.000Z"})";
const string pickup=R"({"state":"linked","box_number":"TEST-BOX","device_secret":")"+operational+"\"}";
const string snapshot=R"({"issued_at":"2026-12-10T00:00:00Z","snapshot_version":12,"request_id":"test-id","payload":{"allowlist":[{"displayName":"quote \" and ☃"}],"greeting":null}})";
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
auto& appNvs=Preferences::namespaces["am1-app"];
struct Box {
  AppLink client;
  uint32_t now=0;
  time_t epoch=0;
  bool mounted=true,storageReady=true,allowed=true;
  Box(bool seed=true) {
    int64_t start; assert(parseUtc("2026-12-10T00:00:00Z",start)); epoch=start;
    if (seed) {
      SD.files.clear(); SD.capacity=64*1024*1024; writeBudget=-1;
      appNvs.clear(); Preferences::readBackOK=Preferences::beginOK=Preferences::writeOK=true;
      appNvs["bootstrap"]=bootstrap;
    }
    client.begin(chip,device);
  }
  time_t clock() const { return epoch+now/1000; }
  Frame frame() const { return client.frame(now,clock()); }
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
    assert(header(wire,"Authorization")=="Bearer "+(enrollment(route) ? bootstrap : operational));
    assert(wire.find(relayFixture)==string::npos && wire.find(enrollment(route)?operational:bootstrap)==string::npos);
    if (enrollment(route)) assert(body(wire)=="{}");
    return wire;
  }
  void link() {
    exchange(Route::Code,response(409,errorBody("version_conflict")));
    exchange(Route::Pickup,response(200,pickup));
    assert(frame().state==LinkState::linked);
  }
};

void enrollmentAndProtection() {
  {
    Box b;
    b.exchange(Route::Code,response(200,code));
    Frame f=b.frame(); assert(f.state==LinkState::showing_code);
    assert(string(f.challenge.code)=="B-2222-3333" && string(f.challenge.box)=="TEST-BOX" && f.challenge.until==b.epoch+600);
    b.quiet(4980);
    b.exchange(Route::Pickup,response(202,waiting));
    b.quiet(4980);
    b.exchange(Route::Pickup,response(503,errorBody("dependency_unavailable")));
    b.exchange(Route::Pickup,response(202,waiting));
    assert(b.frame().state==LinkState::showing_code);
    b.now=600000;
    assert(!b.frame().challenge.code[0]);
    b.exchange(Route::Pickup,response(409,errorBody("box_not_linked")));
    b.exchange(Route::Code,response(200,code));
  }
  {
    Box b; b.exchange(Route::Code,response(401,errorBody("unauthenticated")));
    assert(b.frame().state==LinkState::needs_enrollment); b.quiet(kEnrollmentMs-50);
    b.exchange(Route::Code,response(503,errorBody("dependency_unavailable")));
    b.quiet(950); b.exchange(Route::Code,response(200,code));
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
    Box b; b.exchange(Route::Code,response(422,errorBody("validation_failed"))); b.quiet(700000);
  }
  {
    Box b; b.exchange(Route::Code,response(200,code));
    b.exchange(Route::Pickup,response(409,errorBody("box_not_linked")));
    b.exchange(Route::Code,response(200,code));
    b.now+=kPickupMs; scripted::stall=true;
    for (int i=0;i<100;i++) { b.tick(); b.now+=5; assert(scripted::open==1); }
    b.now+=15000; b.tick(); assert(!b.client.busy()); scripted::stall=false;
    b.exchange(Route::Pickup,response(200,pickup));
  }
}

void credentialPersistence() {
  {
    Box b; b.exchange(Route::Code,response(409,errorBody("version_conflict")));
    Preferences::writeOK=false;
    b.exchange(Route::Pickup,response(200,pickup));
    assert(!appNvs.count("operational") && b.frame().state==LinkState::attention);
    Preferences::writeOK=true; Preferences::readBackOK=false;
    string unverified=pickup;
    unverified.replace(unverified.find(operational),operational.size(),discarded);
    b.exchange(Route::Pickup,response(200,unverified)); // put succeeded, read-back failed
    assert(b.frame().state==LinkState::attention);
    Preferences::readBackOK=true;
    b.exchange(Route::Pickup,response(200,pickup));
    assert(b.frame().state==LinkState::linked);
    b.exchange(Route::Snapshot,response(200,"null")); // The wire uses only the latest, verified rotation.
    assert(scripted::requests.back().find(discarded)==string::npos);
  }
  string saved=appNvs.at("operational");
  appNvs["operational"]="damaged";
  Box damaged(false); assert(damaged.frame().state==LinkState::attention); damaged.quiet(40000);
  assert(appNvs["operational"]=="damaged");
  appNvs["operational"]=saved;
  AppCredentials creds; assert(creds.begin("000000000002")==Credential::Damaged && appNvs["operational"]==saved);
  appNvs.erase("bootstrap");
  Box missing(false); assert(missing.frame().state==LinkState::needs_enrollment); missing.quiet(40000);
}

void assertHealth(const string& wire,uint64_t version,const char* band,const char* status) {
  string data=body(wire);
  Field f[]={{"device_id"},{"reported_at"},{"request_id"},{"status"},{"applied_snapshot_version"},{"storage_band"}};
  assert(JsonReader(slice(data)).fields(f));
  string id=header(wire,"X-Request-Id");
  char stamp[32]; int64_t seconds=0;
  assert(JsonReader::ascii(f[1].value,stamp,sizeof(stamp)) && parseUtc(stamp,seconds));
  string exact=string("{\"device_id\":\"")+device+"\",\"reported_at\":\""+stamp+"\",\"request_id\":\""+id+"\",\"status\":\""+status+
      "\",\"applied_snapshot_version\":"+std::to_string(version)+",\"storage_band\":\""+band+"\"}";
  assert(data==exact);
}

void durableConfigAndCheckIn() {
  Box b; b.link();
  b.exchange(Route::Snapshot,response(200,snapshot));
  for (auto path:{"/am1-net/app-snapshot0.bin","/am1-net/app-snapshot1.bin"}) {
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
  SD.files.at("/am1-net/app-snapshot1.bin")->bytes.back()^=1;
  Box reboot(false);
  string bootAck=reboot.exchange(Route::Ack,response(422,errorBody("validation_failed")));
  assert(header(bootAck,"Idempotency-Key")!=header(ack,"Idempotency-Key"));
  assert(SD.files.at("/am1-net/app-snapshot0.bin")->bytes==SD.files.at("/am1-net/app-snapshot1.bin")->bytes);
  assertHealth(reboot.exchange(Route::Health,response(204)),0,"ok","ok");
  reboot.exchange(Route::Snapshot,response(200,snapshot));
  reboot.exchange(Route::Ack,response(204));
  reboot.exchange(Route::Health,response(401,errorBody("unauthenticated")));
  assert(!appNvs.count("operational"));
  reboot.link();
  reboot.exchange(Route::Snapshot,response(200,"null")); // prior assignment's version cannot be re-ACKed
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
    assert(SD.files.at("/am1-net/app-snapshot0.bin")->bytes==SD.files.at("/am1-net/app-snapshot1.bin")->bytes);
  }
  for (auto reason:{401,409}) {
    Box b; b.link();
    b.exchange(Route::Snapshot,response(reason,errorBody(reason==401 ? "unauthenticated" : "box_not_linked")));
    assert(!appNvs.count("operational"));
    b.exchange(Route::Code,response(200,code));
  }
  {
    Box b; b.link(); b.exchange(Route::Snapshot,response(200,snapshot));
    b.exchange(Route::Ack,response(204));
    auto& bytes=SD.files.at("/am1-net/app-snapshot0.bin")->bytes;
    for (auto secret:{bootstrap,operational,relayFixture})
      assert(std::search(bytes.begin(),bytes.end(),secret.begin(),secret.end())==bytes.end());
    bytes.back()^=1; SD.files.at("/am1-net/app-snapshot1.bin")->bytes.back()^=1;
    auto damaged=bytes;
    Box reboot(false);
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
    for (auto path:{"/am1-net/app-snapshot0.bin","/am1-net/app-snapshot1.bin"}) {
      auto& bytes=SD.files.at(path)->bytes;
      assert(bytes.size()>=exact.size() && !memcmp(bytes.data()+bytes.size()-exact.size(),exact.data(),exact.size()));
    }
  }
}

void timeoutAndRateBudgets() {
  Box b;
  // Repeated gone/conflict responses still cannot issue six codes in ten minutes.
  for (int i=0;i<5;i++) {
    b.exchange(Route::Code,response(409,errorBody("version_conflict")));
    b.exchange(Route::Pickup,response(409,errorBody("box_not_linked")));
  }
  b.quiet(599990-b.now);
  b.exchange(Route::Code,response(200,code));

  AppHTTP http;
  char id[37]; freshUuid(id);
  scripted::response=response(200,code);
  uint32_t nearWrap=UINT32_MAX-500;
  http.begin(Route::Code,device,bootstrap.c_str(),id,"{}","",nearWrap);
  for (uint32_t elapsed=0;elapsed<=30000;elapsed+=10000) http.service(nearWrap+elapsed);
  assert(http.finished() && string(http.reply.failure)=="app_timeout");
  Timer timer; timer.after(nearWrap,1000);
  assert(!timer.ready(nearWrap+999) && timer.ready(nearWrap+1000));
}

void protocolBoundaries() {
  uint64_t value;
  assert(readSnapshotVersion(slice(snapshot),value) && value==12);
  for (string bad:{snapshot.substr(0,snapshot.size()-1),snapshot+"x",
                   string(R"({"snapshot_version":1,"snapshot_version":2,"payload":{}})"),
                   string(R"({"snapshot_version":-1,"payload":{}})")}) assert(!readSnapshotVersion(slice(bad),value));
  for (string bad:{R"({"a":1,"\u0061":2})",R"({"a":{"x":0,"x":1}})",R"({"a":"\uD800"})",R"({"a":1e})",
                   R"({"a":[,]})",R"({"a":01})",R"({"a":true,})"}) {
    Field f[]={{"a"}}; assert(!JsonReader(slice(bad)).fields(f));
  }
  for (string bad:{R"({"state":"linked"})",R"({"state":"linked","device_secret":false,"box_number":"T"})",
                   R"({"state":"linked","device_secret":"bad","box_number":"T"})"}) {
    char secret[65]{},box[49]{}; assert(!readPickup(slice(bad),secret,box));
  }
  Code out;
  assert(!readCode(slice(R"({"code":"B-0000-0000","box_number":"T","expires_at":0})"),out));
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
  // Exercise the existing relay request builder with the same device UUID.
  ContactHTTP relayHttp; scripted::response=response(200,"OK\n");
  assert(relayHttp.begin(relay::host,relayFixture.c_str(),device,"SYNC",0));
  for (uint32_t now=0;relayHttp.busy();++now) relayHttp.service(now);
  auto& wire=scripted::requests.back();
  assert(scripted::hosts.back()==relay::host && header(wire,"Authorization")=="Bearer "+relayFixture);
  assert(wire.find(bootstrap)==string::npos && wire.find(operational)==string::npos);
}

int main() {
  enrollmentAndProtection();
  credentialPersistence();
  durableConfigAndCheckIn();
  unhealthyCheckIn();
  recoveryAndTerminalResponses();
  timeoutAndRateBudgets();
  protocolBoundaries();
  for (auto& secret:{bootstrap,operational,relayFixture,discarded}) assert(Serial.lines.find(secret)==string::npos);
  for (auto evidence:{"server-error-id","server-echo","credential_save_failed","app_routes_disabled","health_sent",
                      "snapshot_acked","dependency_unavailable","app_timeout","[AM1APP bench]"}) {
    assert(Serial.lines.find(evidence)!=string::npos);
  }
  puts("AM-1 app link and check-in tests passed");
}
