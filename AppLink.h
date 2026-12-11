#pragma once
#include "AppCredentials.h"
#include "AppHTTP.h"
#include "AppSnapshotStore.h"

namespace am1app {
enum class LinkState { needs_enrollment, requesting_code, showing_code, linked, connected, attention };
struct Frame { LinkState state; Code challenge; const char* notice; };
enum class Outcome { Issued, Waiting, PickedUp, FetchCredential, NeedCode, NeedEnrollment, Revoked,
  Snapshot, Acked, Heartbeat, Refetch, Retry, RateLimited, Disabled, Protected, Terminal };

// Transport errors never revoke credentials. Only the app's authenticated JSON
// error contract distinguishes a revoked bearer from an SSO login response.
inline Outcome decideResponse(Route route,const Reply& reply,const ServerError& error,Slice json) {
  auto is=[&](const char* code){return error.complete && !strcmp(code,error.code);};
  if (!strcmp(reply.failure,"app_unreachable_protected")) return Outcome::Protected;
  if (*reply.failure) return Outcome::Retry;
  if (reply.status==404 && json.first==json.end) return Outcome::Disabled;
  if (reply.html) return Outcome::Protected;
  if (reply.status==401) {
    if (!is("unauthenticated")) return Outcome::Protected;
    return enrollment(route) ? Outcome::NeedEnrollment : Outcome::Revoked;
  }
  const char* first=json.first;
  while (first<json.end && jsonSpace(*first)) ++first;
  if (first<json.end && *first=='<') return Outcome::Protected;
  if (reply.status==429) return Outcome::RateLimited;
  if (reply.status>=500 || (reply.status==409 && is("retry_later"))) return Outcome::Retry;
  if (reply.status==409 && is("box_not_linked") && route!=Route::Code)
    return route==Route::Pickup ? Outcome::NeedCode : Outcome::Revoked;
  if (route==Route::Code && reply.status==409 && is("version_conflict")) return Outcome::FetchCredential;
  if (route==Route::Ack && reply.status==422 && is("validation_failed")) return Outcome::Refetch;
  switch (route) {
    case Route::Code: if (reply.status==200) return Outcome::Issued; break;
    case Route::Pickup: if (reply.status==202) return Outcome::Waiting; if (reply.status==200) return Outcome::PickedUp; break;
    case Route::Snapshot: if (reply.status==200) return Outcome::Snapshot; break;
    case Route::Ack: if (reply.status==204) return Outcome::Acked; break;
    case Route::Health: if (reply.status==204) return Outcome::Heartbeat; break;
  }
  return Outcome::Terminal;
}

struct Timer {
  uint32_t start=0, interval=0;
  bool elapsed(uint32_t now) const { return now-start>=interval; }
  bool ready(uint32_t now) {
    if (!elapsed(now)) return false;
    interval=0;
    return true;
  }
  void after(uint32_t now,uint32_t delay) { start=now; interval=delay; }
};

class AppLink {
  enum class Mode { Unenrolled, Halted, Code, Pickup, Operational } mode=Mode::Unenrolled;
  struct Schedule { Timer wait; unsigned attempt=0; bool stopped=false; };
  Schedule enrollmentWork, snapshotWork, ackWork, healthWork;
  AppCredentials credentials;
  AppSnapshotStore store;
  AppHTTP http;
  Route active=Route::Code;
  const char* uuid=nullptr; // DeviceIdentity's stable UUID buffer, never its relay token.
  Code challenge;
  Timer codeLifetime, globalWait, nextHeartbeat;
  time_t rateLimitUntil=0;
  Timer writeBudget, requestBudget, codeBudget[5];
  unsigned codeSlot=0;
  bool expiredChallenge=false, rejectedAck=false;
  uint64_t rejectedVersion=0;
  Write ack, heartbeat;
  uint64_t applied=0, pendingVersion=0;
  char exchangeId[37]{};
  const char* notice="";
  bool snapshotFailed=false, hasAck=false, currentKnown=false, healthy=false, sampledHealthy=false;
  bool restorePending=true, firstFetch=true, healthSeen=false;
  uint32_t lastHealthy=0;
  Schedule& schedule(Route route) {
    if (enrollment(route)) return enrollmentWork;
    if (route==Route::Snapshot) return snapshotWork;
    return route==Route::Ack ? ackWork : healthWork;
  }
  void resetCheckIn() {
    store={}; ack.clear(); heartbeat.clear(); snapshotWork={}; ackWork={}; healthWork={};
    nextHeartbeat={}; restorePending=firstFetch=true; rejectedAck=false;
    applied=0; snapshotFailed=hasAck=currentKnown=healthy=healthSeen=false;
  }
  void discardChallenge() { challenge={}; codeLifetime={}; expiredChallenge=false; }
  void prepareAck(uint64_t version) {
    pendingVersion=version; ackWork={}; rejectedAck=false;
    freshUuid(ack.key); freshUuid(ack.id);
    buildWrite(ack,Route::Ack,uuid,version,0,Band::Ok,false);
  }
  void recoverBeforeFetch(bool storageReady) {
    if (!storageReady) { snapshotFailed=true; return; }
    if (!store.ready && !store.recover(uuid,http.idleScratch())) { snapshotFailed=true; return; }
    if (restorePending && store.contains(credentials.binding())) prepareAck(store.version());
    restorePending=false;
  }
  bool chooseWork(uint32_t now,bool storageReady,Route& route) {
    if (!requestBudget.ready(now)) return false;
    if (mode==Mode::Code || mode==Mode::Pickup) {
      route=mode==Mode::Code ? Route::Code : Route::Pickup;
      return enrollmentWork.wait.ready(now) && !enrollmentWork.stopped
          && (route!=Route::Code || codeBudget[codeSlot].ready(now));
    }
    if (mode!=Mode::Operational) return false;
    bool canWrite=writeBudget.ready(now);
    bool canAck=ack.key[0] && storageReady && canWrite && ackWork.wait.ready(now) && !ackWork.stopped;
    bool canFetch=!ack.key[0] && snapshotWork.wait.ready(now) && !snapshotWork.stopped;
    bool canReport=canWrite && healthWork.wait.ready(now) && !healthWork.stopped
        && (nextHeartbeat.ready(now) || heartbeat.key[0]);
    if (canAck && !ackWork.attempt) route=Route::Ack;
    else if (canFetch && firstFetch) route=Route::Snapshot;
    else if (canReport) route=Route::Health;
    else if (canAck) route=Route::Ack;
    else if (canFetch) route=Route::Snapshot;
    else return false;
    return true;
  }
  void start(Route route,uint32_t now,time_t clock,bool mounted,bool ready) {
    if (route==Route::Snapshot) {
      recoverBeforeFetch(mounted && ready);
      if (ack.key[0]) return; // Re-ACK the recovered copy using its own key.
      firstFetch=false;
    }
    active=route;
    Schedule& work=schedule(route);
    const char* body=route==Route::Snapshot ? "" : "{}";
    const char* key="";
    freshUuid(exchangeId);
    if (route==Route::Health && nextHeartbeat.ready(now)) {
      // A heartbeat lives only until the next sample, including during backoff.
      heartbeat.clear(); freshUuid(heartbeat.key); strcpy(heartbeat.id,exchangeId);
      uint64_t total=0,used=0;
      if (mounted && ready) { total=SD.totalBytes(); used=SD.usedBytes(); }
      Band band=storageBand(mounted,ready && total && used<=total,total>=used ? total-used : 0);
      sampledHealthy=!degraded(band,snapshotFailed);
      if (!buildWrite(heartbeat,route,uuid,applied,clock,band,snapshotFailed)) { heartbeat.clear(); return; }
      nextHeartbeat.after(now,kHealthMs);
    }
    if (keyed(route)) {
      Write& w=route==Route::Ack ? ack : heartbeat;
      if (!work.attempt) strcpy(exchangeId,w.id);
      body=w.body; key=w.key;
    }
    requestBudget.after(now,650); // Below 100 requests/minute even on conflicting responses.
    if (keyed(route)) writeBudget.after(now,2050); // At most 30 ACKs + health writes/minute.
    if (route==Route::Code) {
      codeBudget[codeSlot].after(now,600000); codeSlot=(codeSlot+1)%5;
    }
    if (work.attempt<10000) ++work.attempt;
    http.begin(route,uuid,credentials.bearer(route),exchangeId,body,key,now);
  }
  void log(const char* event,const ServerError& error,unsigned attempt,uint64_t delay) const {
    Serial.printf("[AM1APP] {\"event\":\"%s\",\"route\":\"%s\",\"status\":%d,\"request_id\":\"%s\","
        "\"response_request_id\":\"%s\",\"error_code\":\"%s\",\"error_request_id\":\"%s\",\"attempt\":%u,\"retry_in_ms\":%" PRIu64 "}\n",
        event,path(active),http.reply.status,exchangeId,http.reply.echoedId,error.code,error.id,attempt,delay);
  }
  struct Result {
    const char* event;
    uint32_t delay=0;
    bool failed=false;
  };
  Result retry(const char* event) {
    return {event,retryDelay(schedule(active).attempt,esp_random()),true};
  }
  Result acceptLinkCode(Slice json,uint32_t now,time_t clock) {
    Code code;
    mode=Mode::Pickup; // A malformed success can still have opened a challenge.
    if (!readCode(json,code)) return retry("invalid_link_code");
    discardChallenge();
    if (code.until>clock) {
      challenge=code;
      codeLifetime.after(now,uint32_t(std::min<int64_t>(600,code.until-clock))*1000);
      Serial.printf("[AM1APP bench] Link code %s  Box %s\n",code.code,code.box);
    } else expiredChallenge=true;
    return {"link_code_issued",kPickupMs};
  }
  Result acceptCredential(Slice json) {
    char secret[65]{},box[49]{};
    bool valid=readPickup(json,secret,box);
    bool saved=valid && credentials.savePickup(secret);
    clearSensitiveBuffer(secret);
    if (!saved) return retry(valid ? "credential_save_failed" : "invalid_pickup");
    discardChallenge(); strcpy(challenge.box,box);
    mode=Mode::Operational; resetCheckIn();
    return {"credential_saved"};
  }
  Result acceptSnapshot(Slice json,bool storageReady) {
    currentKnown=false;
    if (nullSnapshot(json)) {
      snapshotFailed=!storageReady || !store.ready;
      return {"snapshot_empty",kSnapshotMs};
    }
    uint64_t version;
    if (!readSnapshotVersion(json,version)) return retry("invalid_snapshot");
    if (!storageReady || !store.persist(uuid,credentials.binding(),json,version)) return retry("snapshot_save_failed");
    snapshotFailed=false;
    if (!(rejectedAck && rejectedVersion==version)) {
      currentKnown=true;
      if (!hasAck || applied!=version) prepareAck(version);
    }
    return {"snapshot_persisted",kSnapshotMs};
  }
  Result revokeCredential() {
    resetCheckIn(); discardChallenge(); enrollmentWork={};
    if (!credentials.forgetRevoked()) { mode=Mode::Halted; return {"credential_erase_failed",0,true}; }
    mode=Mode::Code;
    return {"credential_revoked"};
  }
  Result handleResponse(Outcome outcome,uint32_t now,time_t clock,bool storageReady) {
    Slice json=http.json();
    switch (outcome) {
      case Outcome::Issued: return acceptLinkCode(json,now,clock);
      case Outcome::PickedUp: return acceptCredential(json);
      case Outcome::Waiting:
        if (!waitingForOwner(json)) return retry("invalid_pickup");
        if (!expiredChallenge) return {"waiting_for_owner",kPickupMs};
        // The owner may have claimed just before expiry. Check pickup first.
        [[fallthrough]];
      case Outcome::NeedCode:
        discardChallenge(); mode=Mode::Code; return {"challenge_gone"};
      case Outcome::FetchCredential:
        discardChallenge(); mode=Mode::Pickup; return {"already_linked"};
      case Outcome::NeedEnrollment:
        discardChallenge(); mode=Mode::Code; return {"needs_enrollment",kEnrollmentMs};
      case Outcome::Revoked: return revokeCredential();
      case Outcome::Snapshot: return acceptSnapshot(json,storageReady);
      case Outcome::Acked:
        applied=pendingVersion; hasAck=true; ack.clear(); return {"snapshot_acked"};
      case Outcome::Heartbeat:
        healthy=sampledHealthy; healthSeen=true;
        lastHealthy=now; heartbeat.clear(); return {"health_sent"};
      case Outcome::Refetch:
        ack.clear(); currentKnown=false; snapshotWork={};
        snapshotWork.wait.after(now,kPickupMs); return {"refetch_snapshot"};
      case Outcome::Retry:
        if (active==Route::Code && *http.reply.failure) mode=Mode::Pickup;
        return retry(*http.reply.failure ? http.reply.failure : "app_retry");
      case Outcome::RateLimited:
        rateLimitUntil=clock+http.reply.retryAfterSeconds;
        return retry("rate_limited");
      case Outcome::Protected: return {"app_unreachable_protected",kDisabledMs,true};
      case Outcome::Disabled: return {"app_routes_disabled",kDisabledMs,true};
      case Outcome::Terminal:
        schedule(active).stopped=true;
        if (active==Route::Ack) {
          rejectedAck=true; rejectedVersion=pendingVersion; ack.clear(); currentKnown=false;
        }
        return {"app_request_rejected",0,true};
    }
    return {"invalid_response",kDisabledMs,true};
  }
  void finish(uint32_t now,time_t clock,bool storageReady) {
    ServerError error=http.reply.status>=400 ? readServerError(http.json()) : ServerError{};
    Outcome outcome=decideResponse(active,http.reply,error,http.json());
    Schedule& work=schedule(active);
    unsigned attempt=work.attempt;
    Result result=handleResponse(outcome,now,clock,storageReady);
    uint64_t delay=result.delay;
    if (outcome==Outcome::RateLimited || outcome==Outcome::Protected || outcome==Outcome::Disabled) {
      delay=std::max(delay,uint64_t(http.reply.retryAfterSeconds)*1000);
      globalWait.after(now,uint32_t(std::min<uint64_t>(delay,INT32_MAX)));
    }
    if (active==Route::Snapshot && result.failed) {
      currentKnown=false;
      // A protected endpoint or failed fetch supplies no new config to persist.
      if (http.reply.status==200 && outcome!=Outcome::Protected) snapshotFailed=true;
    }
    notice=result.failed || outcome==Outcome::NeedEnrollment ? result.event : "";
    if (!result.failed) work.attempt=0;
    work.wait.after(now,result.delay);
    log(result.event,error,attempt,delay);
    http.clear();
  }
public:
  void begin(const char* hardware,const char* identity) {
    uuid=identity;
    auto state=credentials.begin(hardware);
    if (state==Credential::Damaged) {
      mode=Mode::Halted; notice="credential_damaged";
      Serial.printf("[AM1APP] {\"event\":\"credential_unavailable\"}\n");
    }
    else if (state==Credential::Ready) mode=*credentials.binding() ? Mode::Operational : Mode::Code;
  }
  bool busy() const { return http.busy() || http.finished(); }
  void suspend(uint32_t now) {
    if (!busy()) return;
    auto& work=schedule(active);
    uint32_t delay=retryDelay(work.attempt,esp_random());
    if (active==Route::Code) mode=Mode::Pickup;
    if (active==Route::Health) { heartbeat.clear(); nextHeartbeat={}; }
    work.wait.after(now,delay);
    log("app_suspended",{},work.attempt,delay);
    http.clear();
  }
  void service(uint32_t now,time_t clock,bool allowed,bool mounted,bool ready) {
    if (mode==Mode::Halted || mode==Mode::Unenrolled) return;
    if (challenge.code[0] && (codeLifetime.ready(now) || clock>=challenge.until)) {
      discardChallenge(); expiredChallenge=true;
    }
    if (!allowed || !uuid || !validUUID(uuid) || clock<kValidClock) {
      suspend(now);
      if (heartbeat.key[0]) { heartbeat.clear(); nextHeartbeat={}; }
      return;
    }
    if (http.busy()) http.service(now);
    if (http.finished()) { finish(now,clock,mounted && ready); return; }
    if (http.busy() || !globalWait.ready(now) || clock<rateLimitUntil) return;
    Route next;
    if (chooseWork(now,mounted && ready,next)) start(next,now,clock,mounted,ready);
  }
  // TODO(firmware PR "Show the AM-1 link code on the dial"): draw this read-only frame.
  Frame frame(uint32_t now=millis(),time_t clock=time(nullptr)) const {
    Code shown=challenge;
    if (shown.code[0] && (codeLifetime.elapsed(now) || clock>=shown.until)) shown={};
    LinkState state=LinkState::attention;
    if (mode==Mode::Unenrolled || !strcmp(notice,"needs_enrollment")) state=LinkState::needs_enrollment;
    else if (*notice || snapshotFailed || rejectedAck || (healthSeen && !healthy) || healthWork.stopped || mode==Mode::Halted) state=LinkState::attention;
    else if (shown.code[0]) state=LinkState::showing_code;
    else if (mode!=Mode::Operational) state=LinkState::requesting_code;
    else state=currentKnown && hasAck && !ack.key[0] && healthy && now-lastHealthy<30000
        ? LinkState::connected : LinkState::linked;
    const char* message="";
    if (state==LinkState::needs_enrollment) message="Enroll this Box";
    else if (state==LinkState::attention) {
      if (!strcmp(notice,"app_unreachable_protected")) message="App access protected";
      else if (!strcmp(notice,"app_routes_disabled")) message="App routes disabled";
      else if (mode==Mode::Halted) message="Check saved identity";
      else if (snapshotFailed || (healthSeen && !healthy)) message="Check config or SD";
      else message="Check app connection";
    }
    return {state,shown,message};
  }
};
}
