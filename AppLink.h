#pragma once
#include "AppCredentials.h"
#include "ArchiveBinding.h"
#include "AppHTTP.h"
#include "AppSnapshotStore.h"
#include "FirmwareTrialBoot.h"

namespace am1app {
enum class LinkState { needs_wifi, waiting_for_time, waiting_for_code, requesting_code, showing_code, waiting_for_app, already_linked, retired, linked, connected, attention };
struct Frame { LinkState state; Code challenge; const char* notice; unsigned minutesLeft; };
enum class Outcome { Issued, Waiting, PickedUp, AlreadyLinked, DeadToken, Retired, Revoked,
  Snapshot, Acked, Heartbeat, Legacy, Refetch, Retry, RateLimited, Disabled, Protected, Terminal };

// Transport errors never revoke credentials. Only a complete app JSON error
// identifies a dead token, a retired Box or a revoked operational secret.
inline Outcome decideResponse(Route route,const Reply& reply,const ServerError& error,Slice json) {
  auto is=[&](const char* code){return error.complete && !strcmp(code,error.code);};
  if (route==Route::CheckIn && checkInRouteUnavailable(reply.status) && !*reply.failure) return Outcome::Legacy;
  if (route==Route::CheckIn && reply.status>=500) return Outcome::Retry;
  if (!strcmp(reply.failure,"app_unreachable_protected")) return Outcome::Protected;
  if (*reply.failure) return Outcome::Retry;
  if (reply.html) return Outcome::Protected;
  if (reply.status==404 && json.first==json.end) return Outcome::Disabled;
  if (reply.status==401) {
    if (!is("unauthenticated")) return Outcome::Protected;
    if (route==Route::Code) return Outcome::Retired;
    return route==Route::Pickup ? Outcome::DeadToken : Outcome::Revoked;
  }
  const char* first=json.first;
  while (first<json.end && jsonSpace(*first)) ++first;
  if (first<json.end && *first=='<') return Outcome::Protected;
  if (reply.status==429) return Outcome::RateLimited;
  if (reply.status>=500 || (reply.status==409 && is("retry_later"))) return Outcome::Retry;
  if (route==Route::Code && reply.status==400 && is("validation_failed")) return Outcome::Retry;
  if (!enrollment(route) && reply.status==409 && is("box_not_linked")) return Outcome::Revoked;
  if (route==Route::Code && reply.status==409 && is("version_conflict")) return Outcome::AlreadyLinked;
  if (route==Route::Ack && reply.status==422 && is("validation_failed")) return Outcome::Refetch;
  switch (route) {
    case Route::Code: if (reply.status==200) return Outcome::Issued; break;
    case Route::Pickup: if (reply.status==202) return Outcome::Waiting; if (reply.status==200) return Outcome::PickedUp; break;
    case Route::Snapshot: if (reply.status==200) return Outcome::Snapshot; break;
    case Route::Ack: if (reply.status==204) return Outcome::Acked; break;
    case Route::CheckIn: if (reply.status==200) return Outcome::Heartbeat; break;
    case Route::Health: if (reply.status==204) return Outcome::Heartbeat; break;
  }
  return Outcome::Terminal;
}

// Keep jitter even at the ceiling so a fleet never settles onto one retry interval.
constexpr unsigned checkInBackoffSteps=4;
inline uint32_t nextCheckInDelayMs(Outcome outcome,unsigned consecutiveMissing,uint32_t randomValue) {
  if (outcome!=Outcome::Legacy || !consecutiveMissing) return kCheckInMs;
  const unsigned step=std::min(consecutiveMissing,checkInBackoffSteps)-1;
  const uint32_t base=kCheckInMs<<step;
  return base+randomValue%(base/4+1);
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

inline bool rejectedHttpStatus(int status) {
  return status != 0 && (status < 200 || status >= 300);
}

inline am1::TrialSyncEvidence trialSyncEvidence(const Reply& reply, Outcome outcome, bool accepted) {
  using Evidence = am1::TrialSyncEvidence;
  if (rejectedHttpStatus(reply.status) || outcome == Outcome::Protected) return Evidence::ServerRejected;
  if (reply.transportFailed) return Evidence::NoResponse;
  if (accepted && (outcome == Outcome::Heartbeat || outcome == Outcome::Snapshot))
    return Evidence::Succeeded;
  return Evidence::Inconclusive;
}

class AppLink {
  enum class Mode { Halted, Code, Pickup, Operational } mode=Mode::Code;
  struct Schedule { Timer wait; unsigned attempt=0; bool stopped=false; };
  Schedule enrollmentWork, snapshotWork, ackWork, healthWork;
  AppCredentials credentials;
  AuthFailures failures;
  bool failuresDirty=false;
  AppSnapshotStore store;
  // Main-task storage. A partial parse or SD write can only touch candidate.
  Allowlist appliedAllowlist, candidate;
  AppHTTP http;
  LinkScheduler::Polls& polls;
  unsigned consecutiveMissingCheckIns=0;
  // The hash is provisional while a fetch is pending. Only a successful
  // apply at the advertised version can satisfy the request.
  CheckIn latest;
  bool snapshotRequested=false;
  const am1::FirmwareUpdateRecord& firmwareUpdate;
  using TrialObserver = void (*)(am1::TrialSyncObservation);
  TrialObserver observeTrial;
  using ApplyContacts = bool (*)(const Allowlist&);
  ApplyContacts applyContacts;
  Route active=Route::Code;
  const char* uuid=nullptr;
  PickupRecord pending;
  Timer codeLifetime, globalWait, nextHeartbeat;
  time_t rateLimitUntil=0;
  Timer writeBudget, requestBudget, codeBudget[5];
  unsigned codeSlot=0;
  bool erasePickupPending=false, rejectedAck=false;
  Timer eraseWait;
  uint64_t rejectedVersion=0;
  Write ack, heartbeat;
  uint64_t applied=0, pendingVersion=0;
  char exchangeId[37]{};
  char snapshotRequestId[65]{};
  const char* notice="";
  bool snapshotFailed=false, hasAck=false, currentKnown=false, healthy=false, sampledHealthy=false;
  bool restorePending=true, firstFetch=true, healthSeen=false;
  uint32_t lastHealthy=0;
  Schedule& schedule(Route route) {
    if (enrollment(route)) return enrollmentWork;
    if (route==Route::Snapshot) return snapshotWork;
    return route==Route::Ack ? ackWork : healthWork;
  }
  bool credentialCheckPending=false;
  bool allowlistApplied=false, contactsFailed=false;
  bool publishAllowlist() {
    contactsFailed=applyContacts && !applyContacts(candidate);
    appliedAllowlist=candidate;
    allowlistApplied=true;
    return !contactsFailed;
  }
  void resetCheckIn() {
    polls={}; consecutiveMissingCheckIns=0; latest={}; snapshotRequested=false;
    credentialCheckPending=false;
    failures={}; failuresDirty=false;
    contactsFailed=false;
    allowlistApplied=false;
    store={}; ack.clear(); heartbeat.clear(); snapshotWork={}; ackWork={}; healthWork={};
    appliedAllowlist.entryCount=appliedAllowlist.boxCount=0;
    nextHeartbeat={}; restorePending=firstFetch=true; rejectedAck=false;
    applied=0; snapshotFailed=hasAck=currentKnown=healthy=healthSeen=false;
  }
  void eraseSpentPickup(uint32_t now) {
    pending.clear(); codeLifetime={};
    erasePickupPending=!credentials.erasePickupRecord();
    if (erasePickupPending) {
      eraseWait.after(now,kPickupMs);
      Serial.printf("[AM1APP] {\"event\":\"pickup_erase_failed\",\"request_id\":\"%s\",\"retry_in_ms\":%u}\n",exchangeId,unsigned(kPickupMs));
    }
  }
  void updateCodeLifetime(uint32_t now,time_t clock) {
    Code& c=pending.challenge;
    if (!c.code[0] || clock<kValidClock) return;
    uint32_t remaining=remainingCodeMs(c,clock);
    if (!remaining || (codeLifetime.interval && codeLifetime.elapsed(now))) c.code[0]=0;
    else if (!codeLifetime.interval) codeLifetime.after(now,remaining);
  }
  void prepareAck(uint64_t version) {
    pendingVersion=version; ackWork={}; rejectedAck=false;
    freshUuid(ack.key); freshUuid(ack.id);
    buildWrite(ack,Route::Ack,uuid,version,0,Band::Ok,false,firmwareUpdate);
  }
  void recoverBeforeFetch(bool storageReady) {
    if (!storageReady) { snapshotFailed=true; return; }
    if (!store.ready && !store.recover(uuid,http.idleScratch(),candidate)) { snapshotFailed=true; return; }
    if (restorePending && store.contains(credentials.binding())) {
      if (store.needsAllowlistRefresh(credentials.binding())) snapshotFailed=true;
      else {
        if(publishAllowlist()) prepareAck(store.version());
        else snapshotFailed=true;
      }
    }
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
    bool canFetch=(polls.legacy || snapshotRequested) && !ack.key[0] && snapshotWork.wait.ready(now) && !snapshotWork.stopped;
    bool canReport=canWrite && healthWork.wait.ready(now) && !healthWork.stopped
        && (nextHeartbeat.ready(now) || (polls.legacy && heartbeat.key[0]));
    if (canAck && !ackWork.attempt) route=Route::Ack;
    else if (canFetch && firstFetch) route=Route::Snapshot;
    else if (canReport) route=polls.legacy ? Route::Health : Route::CheckIn;
    else if (canAck) route=Route::Ack;
    else if (canFetch) route=Route::Snapshot;
    else return false;
    return true;
  }
  void start(Route route,uint32_t now,time_t clock,bool mounted,bool ready) {
    if (route==Route::Snapshot) {
      snapshotRequestId[0]=0;
      recoverBeforeFetch(mounted && ready);
      if (ack.key[0]) return; // Re-ACK the recovered copy using its own key.
      firstFetch=false;
    }
    active=route;
    Schedule& work=schedule(route);
    const char* body=route==Route::Snapshot ? "" : "{}";
    const char* key="";
    freshUuid(exchangeId);
    if (reporting(route) && (route==Route::CheckIn || nextHeartbeat.ready(now))) {
      // A heartbeat lives only until the next sample, including during backoff.
      heartbeat.clear(); freshUuid(heartbeat.key); strcpy(heartbeat.id,exchangeId);
      uint64_t total=0,used=0;
      if (mounted && ready) { total=SD.totalBytes(); used=SD.usedBytes(); }
      Band band=storageBand(mounted,ready && total && used<=total,total>=used ? total-used : 0);
      sampledHealthy=!degraded(band,snapshotFailed);
      if (!buildWrite(heartbeat,route,uuid,applied,clock,band,snapshotFailed,firmwareUpdate)) { heartbeat.clear(); return; }
      nextHeartbeat.after(now,route==Route::CheckIn ? kCheckInMs : kHealthMs);
    }
    if (route==Route::CheckIn) body=heartbeat.body;
    else if (keyed(route)) {
      Write& w=route==Route::Ack ? ack : heartbeat;
      if (!work.attempt) strcpy(exchangeId,w.id);
      body=w.body; key=w.key;
    }
    requestBudget.after(now,650); // Below 100 requests/minute even on conflicting responses.
    if (route==Route::Ack || reporting(route)) writeBudget.after(now,2050); // At most 30 ACKs + health writes/minute.
    if (route==Route::Code) {
      codeBudget[codeSlot].after(now,kEnrollmentMs); codeSlot=(codeSlot+1)%5;
    }
    if (work.attempt<10000) ++work.attempt;
    if (route==Route::Pickup) {
      PickupBody pickupBody{};
      if (buildPickupBody(pending.token,pickupBody))
        http.begin(route,uuid,"",exchangeId,pickupBody,"",now);
      clearSensitiveBuffer(pickupBody);
    } else http.begin(route,uuid,credentials.deviceSecret(),exchangeId,body,key,now);
    if (observeTrial && http.busy()) observeTrial({am1::TrialSyncEvidence::NoResponse, exchangeId});
  }
  void log(const char* event,const ServerError& error,unsigned attempt,uint64_t delay) const {
    Serial.printf("[AM1APP] {\"event\":\"%s\",\"route\":\"%s\",\"status\":%d,\"request_id\":\"%s\","
        "\"response_request_id\":\"%s\",\"snapshot_request_id\":\"%s\",\"error_code\":\"%s\",\"error_request_id\":\"%s\",\"attempt\":%u,\"retry_in_ms\":%" PRIu64 "}\n",
        event,path(active),http.reply.status,exchangeId,http.reply.echoedId,active==Route::Snapshot ? snapshotRequestId : "",error.code,error.id,attempt,delay);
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
    PickupRecord candidate;
    bool valid=readCode(json,candidate);
    bool saved=valid && credentials.savePickupRecord(candidate);
    if (saved) pending=candidate;
    candidate.clear();
    if (!saved) return retry(valid ? "pickup_record_save_failed" : "invalid_link_code");
    mode=Mode::Pickup;
    codeLifetime={}; updateCodeLifetime(now,clock);
    return {"link_code_issued",kPickupMs};
  }
  Result acceptCredential(Slice json,uint32_t now) {
    char secret[65]{},box[49]{};
    bool valid=readPickup(json,secret,box);
    bool saved=valid && credentials.savePickup(secret);
    clearSensitiveBuffer(secret);
    if (!saved) return retry(valid ? "credential_save_failed" : "invalid_pickup");
    eraseSpentPickup(now);
    mode=Mode::Operational; resetCheckIn(); failures=credentials.loadFailures();
    return {"credential_saved"};
  }
  Result acceptSnapshot(Slice json,bool storageReady) {
    currentKnown=false;
    if (nullSnapshot(json)) {
      snapshotRequested=false; latest.hash[0]=0;
      snapshotFailed=contactsFailed || !storageReady || !store.ready || store.needsAllowlistRefresh(credentials.binding());
      return {"snapshot_empty",kSnapshotMs};
    }
    SnapshotEnvelope envelope;
    auto error=parseSnapshotAllowlist(json,envelope,candidate);
    strcpy(snapshotRequestId,envelope.requestId);
    if (error!=AllowlistError::None) return retry(allowlistErrorName(error));
    uint64_t version=envelope.version;
    // Versions are scoped to one assignment. Same-version refreshes can
    // legitimately change the set of linked Boxes.
    if (store.contains(credentials.binding()) && version<store.version()) return retry("snapshot_stale");
    if (!storageReady || !store.persist(uuid,credentials.binding(),json,version)) return retry("snapshot_save_failed");
    if(!publishAllowlist()) {
      ack.clear();
      return retry("contacts_unavailable");
    }
    snapshotFailed=snapshotRequested=false;
    if (polls.legacy || latest.version!=version) latest.hash[0]=0;
    if (!(rejectedAck && rejectedVersion==version)) {
      currentKnown=true;
      if (!hasAck || applied!=version) prepareAck(version);
    }
    return {"snapshot_persisted",kSnapshotMs};
  }
  void updateFailures(AuthFailures next) {
    if (!failuresDirty && next.count==failures.count && next.first==failures.first) return;
    failures=next;
    failuresDirty=!credentials.saveFailures(failures);
    if (failuresDirty) Serial.printf("[AM1APP] auth_retry_save=failed\n");
  }
  Result revokeCredential() {
    updateFailures({});
    resetCheckIn(); enrollmentWork={};
    if (!credentials.forgetRevoked()) { mode=Mode::Halted; return {"credential_erase_failed",0,true}; }
    mode=Mode::Code;
    return {"credential_revoked"};
  }
  Result handleResponse(Outcome outcome,uint32_t now,time_t clock,bool storageReady) {
    Slice json=http.json();
    if (outcome==Outcome::Heartbeat && active==Route::CheckIn) {
      CheckIn reply;
      if (!readCheckIn(json,reply)) return retry("invalid_checkin");
      // The store may already have advanced while its ACK is retrying.
      if (reply.needsSnapshot(store.version(),latest.hash,snapshotFailed,credentialCheckPending)) {
        snapshotRequested=true;
        if (!snapshotWork.attempt) snapshotWork.wait={};
      }
      latest=reply;
      polls.accept(reply);
    }
    if (outcome==Outcome::Snapshot || outcome==Outcome::Heartbeat || outcome==Outcome::Acked) {
      credentialCheckPending=false;
      updateFailures({0,0,failures.pairing});
    }
    switch (outcome) {
      case Outcome::Issued: return acceptLinkCode(json,now,clock);
      case Outcome::PickedUp: return acceptCredential(json,now);
      case Outcome::Waiting:
        if (!waitingForOwner(json)) return retry("invalid_pickup");
        return {"waiting_for_owner",kPickupMs};
      case Outcome::DeadToken:
        eraseSpentPickup(now); mode=Mode::Code;
        return {"pickup_token_expired",retryDelay(enrollmentWork.attempt,esp_random())};
      case Outcome::AlreadyLinked: return {"already_linked",kEnrollmentMs,true};
      case Outcome::Retired: return {"box_retired",kEnrollmentMs,true};
      case Outcome::Revoked:
        // Explicit box_not_linked remains authoritative. A generic 401
        // must recur across requests and survive a deploy recovery window.
        if (http.reply.status==409 || (!failuresDirty && failures.confirmed(clock)))
          return revokeCredential();
        updateFailures(failures.afterDenial(clock));
        return {"checking_link",kHealthMs,true};
      case Outcome::Snapshot: return acceptSnapshot(json,storageReady);
      case Outcome::Acked:
        applied=pendingVersion; hasAck=true; ack.clear(); return {"snapshot_acked"};
      case Outcome::Legacy:
        // A missing combined route must never enable independent periodic polls.
        heartbeat.clear();
        ++consecutiveMissingCheckIns;
        return {"CHECKIN_ROUTE_MISSING",nextCheckInDelayMs(outcome,consecutiveMissingCheckIns,esp_random()),true};
      case Outcome::Heartbeat:
        healthy=sampledHealthy; healthSeen=true;
        lastHealthy=now; heartbeat.clear(); return {active==Route::CheckIn ? "checkin_combined" : "health_sent"};
      case Outcome::Refetch:
        ack.clear(); currentKnown=false; snapshotWork={}; snapshotRequested=true;
        snapshotWork.wait.after(now,kPickupMs); return {"refetch_snapshot"};
      case Outcome::Retry:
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
    if (active==Route::CheckIn && outcome!=Outcome::Legacy) consecutiveMissingCheckIns=0;
    Result result=handleResponse(outcome,now,clock,storageReady);
    const bool accepted=!result.failed && (outcome!=Outcome::Snapshot || !snapshotFailed);
    if (observeTrial) observeTrial({trialSyncEvidence(http.reply,outcome,accepted), exchangeId});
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
    notice=result.failed ? result.event : "";
    if (!result.failed) work.attempt=0;
    work.wait.after(now,result.delay);
    if (outcome==Outcome::Legacy) {
      if (consecutiveMissingCheckIns<=checkInBackoffSteps)
        Serial.printf("[AM1APP] {\"event\":\"%s\",\"status\":%d,\"consecutive_failures\":%u,"
                      "\"retry_in_ms\":%u,\"request_id\":\"%s\"}\n",
                      result.event,http.reply.status,consecutiveMissingCheckIns,unsigned(result.delay),exchangeId);
    } else log(result.event,error,attempt,delay);
    http.clear();
  }
public:
  explicit AppLink(LinkScheduler& link,const am1::FirmwareUpdateRecord& update, TrialObserver observer = nullptr, ApplyContacts apply = nullptr)
    : http(link), polls(link.polls), firmwareUpdate(update), observeTrial(observer), applyContacts(apply) {}
  void begin(const char* hardware,const char* identity,bool storageReady) {
    resetCheckIn();
    uuid=identity;
    auto state=credentials.begin(hardware,pending,erasePickupPending);
    if (state==Credential::Damaged) {
      mode=Mode::Halted; notice="credential_damaged";
      Serial.printf("[AM1APP] {\"event\":\"credential_unavailable\"}\n");
    }
    else {
      mode=state==Credential::Ready ? Mode::Operational : pending.token[0] ? Mode::Pickup : Mode::Code;
      if (operational()) failures=credentials.loadFailures();
      if (erasePickupPending) eraseSpentPickup(millis());
      if (operational() && storageReady && validUUID(uuid)) recoverBeforeFetch(true);
    }
  }
  const char* assignment() const { return operational() ? credentials.binding() : ""; }
  am1::ArchiveAccess openAssignedArchive() {
    if (!operational() || busy()) return am1::ArchiveAccess::Locked;
    return am1::openArchive(uuid,assignment(),[&] {
      return AppSnapshotStore::confirmsAssignment(uuid,assignment(),http.idleScratch(),candidate);
    });
  }
  void restoreArchive() {
    if(operational() && validUUID(uuid) && !busy()) recoverBeforeFetch(true);
  }
  bool operational() const { return mode==Mode::Operational; }
  // The message endpoints return a plain-text 401. Let authenticated check-in
  // distinguish a revoked credential from a deployment login page before erasing NVS.
  void checkMessageCredential() {
    credentialCheckPending=snapshotRequested=true;
    snapshotWork={};
  }
  bool checkingLink() const { return failures.count!=0; }
  const char* messageCredential() const {
    return operational() && !checkingLink() && !credentialCheckPending ? credentials.deviceSecret() : "";
  }
  bool hasAppliedAllowlist() const { return allowlistApplied; }
  const Allowlist* messageAllowlist() const {
    return operational() && hasAppliedAllowlist() ? &appliedAllowlist : nullptr;
  }
  const AllowlistEntry* findAllowlistedBox(const char* boxUuid) const { return appliedAllowlist.findBox(boxUuid); }
  bool busy() const { return http.busy() || http.finished(); }
  void suspend(uint32_t now) {
    if (!busy()) return;
    auto& work=schedule(active);
    uint32_t delay=retryDelay(work.attempt,esp_random());
    if (reporting(active)) heartbeat.clear();
    if (active==Route::Health) nextHeartbeat={};
    work.wait.after(now,delay);
    log("app_suspended",{},work.attempt,delay);
    http.clear();
  }
  void service(uint32_t now,time_t clock,bool allowed,bool mounted,bool ready) {
    if (mode==Mode::Halted) return;
    updateCodeLifetime(now,clock);
    if (!allowed || !uuid || !validUUID(uuid) || clock<kValidClock) {
      suspend(now);
      if (heartbeat.key[0]) { heartbeat.clear(); if (polls.legacy) nextHeartbeat={}; }
      return;
    }
    if (erasePickupPending && eraseWait.ready(now)) eraseSpentPickup(now);
    if (erasePickupPending && !operational()) return;
    if (http.busy()) {
      const int previousStatus = http.reply.status;
      http.service(now);
      // A rejection counts even if the body stalls past the trial deadline or Wi-Fi drops.
      if (observeTrial && !previousStatus && rejectedHttpStatus(http.reply.status) && !http.finished())
        observeTrial({am1::TrialSyncEvidence::ServerRejected, exchangeId});
    }
    if (http.finished()) { finish(now,clock,mounted && ready); return; }
    if (http.busy() || !globalWait.ready(now) || clock<rateLimitUntil) return;
    Route next;
    if (chooseWork(now,mounted && ready,next)) start(next,now,clock,mounted,ready);
  }
  Frame frame(uint32_t now,time_t clock,bool wifiConnected) const {
    Code shown=pending.challenge;
    uint32_t remaining=remainingCodeMs(shown,clock);
    if (codeLifetime.interval) {
      uint32_t elapsed=now-codeLifetime.start;
      remaining=elapsed>=codeLifetime.interval ? 0 : std::min(remaining,codeLifetime.interval-elapsed);
    }
    if (!remaining) shown.code[0]=0;
    LinkState state;
    if (!strcmp(notice,"already_linked")) state=LinkState::already_linked;
    else if (!strcmp(notice,"box_retired")) state=LinkState::retired;
    else if ((mode==Mode::Code || mode==Mode::Pickup) && !wifiConnected && !shown.code[0]) state=LinkState::needs_wifi;
    else if (checkingLink() || *notice || snapshotFailed || rejectedAck || (healthSeen && !healthy) || healthWork.stopped || mode==Mode::Halted) state=LinkState::attention;
    else if (shown.code[0]) state=LinkState::showing_code;
    else if ((mode==Mode::Code || mode==Mode::Pickup) && clock<kValidClock) state=LinkState::waiting_for_time;
    else if (mode==Mode::Pickup) state=LinkState::waiting_for_app;
    else if (mode==Mode::Code) state=http.busy() && active==Route::Code ? LinkState::requesting_code : LinkState::waiting_for_code;
    else state=currentKnown && hasAck && !ack.key[0] && healthy && now-lastHealthy<kConnectedMs
        ? LinkState::connected : LinkState::linked;
    const char* message="";
    if (state==LinkState::attention) {
      if (checkingLink()) message="Checking app link";
      else if (!strcmp(notice,"app_unreachable_protected")) message="App access protected";
      else if (!strcmp(notice,"app_routes_disabled")) message="App routes disabled";
      else if (mode==Mode::Halted) message="Check saved identity";
      else if (contactsFailed) message="Check contact slots";
      else if (snapshotFailed || (healthSeen && !healthy)) message="Check config or SD";
      else message="Check app connection";
    }
    return {state,shown,message,unsigned((remaining+59999)/60000)};
  }
};
}
