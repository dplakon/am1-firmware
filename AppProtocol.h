#pragma once
#include "DeviceRequest.h"
#include "FirmwareRelease.h"
#include "FirmwareUpdateRecord.h"
#include "AppAllowlist.h"
#include "DeviceIdentity.h"
#include "Storage.h"
#include <ctime>
#include <cinttypes>

namespace am1app {
constexpr uint64_t kMaxVersion = 9007199254740991ULL;
constexpr uint32_t kCheckInMs=30000, kConnectedMs=75000;
constexpr uint32_t kPickupMs=5000, kHealthMs=10000, kSnapshotMs=30000;
constexpr uint32_t kDisabledMs=300000, kEnrollmentMs=600000;
constexpr unsigned kLowStorageRecordingsThreshold=10;

enum class Route { Code, Pickup, Snapshot, Ack, Health, CheckIn };
inline const char* path(Route route) {
  constexpr const char* paths[]={"/api/device/box/link-code","/api/device/box/link-credential",
    "/api/device/box/config-snapshot","/api/device/box/ack","/api/device/box/health","/api/device/box/checkin"};
  return paths[unsigned(route)];
}
inline bool enrollment(Route r) { return r==Route::Code || r==Route::Pickup; }
inline bool reporting(Route r) { return r==Route::Health || r==Route::CheckIn; }
inline bool keyed(Route r) { return r==Route::Ack || r==Route::Health; }
inline bool validRequestId(const char* s) {
  size_t n=strlen(s);
  return n && n<=64 && strspn(s,"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ-")==n;
}
inline bool validCode(const char* s) {
  if (strlen(s)!=11 || s[0]!='B' || s[1]!='-' || s[6]!='-') return false;
  for (int i=2;i<11;i++) if (i!=6 && !strchr("23456789ABCDEFGH",s[i])) return false;
  return true;
}

inline bool formatUtc(time_t now,char (&date)[21]) {
  struct tm utc{};
  return now>=kValidClock && gmtime_r(&now,&utc) && strftime(date,sizeof(date),"%Y-%m-%dT%H:%M:%SZ",&utc)==20;
}
// Server timestamps use UTC with optional fractional seconds. Avoid local TZ.
inline bool parseUtc(const char* s,int64_t& seconds) {
  size_t n=strlen(s);
  if (n<20 || s[4]!='-' || s[7]!='-' || s[10]!='T' || s[13]!=':' || s[16]!=':') return false;
  if (s[n-1]=='Z') --n;
  else if (n>=25 && !strcmp(s+n-6,"+00:00")) n-=6;
  else return false;
  if (n>19 && (n<21 || s[19]!='.')) return false;
  for (size_t i=0;i<n;i++)
    if (i!=4 && i!=7 && i!=10 && i!=13 && i!=16 && i!=19 && !digit(s[i])) return false;
  auto pair=[s](int i){return (s[i]-'0')*10 + s[i+1]-'0';};
  int y=100*pair(0)+pair(2), m=pair(5), d=pair(8), h=pair(11), min=pair(14), sec=pair(17);
  if (y<1970 || m<1 || m>12 || h>23 || min>59 || sec>59) return false;
  auto leaps=[](int year){return year/4-year/100+year/400;};
  int months[]={31,28+leaps(y)-leaps(y-1),31,30,31,30,31,31,30,31,30,31};
  if (d<1 || d>months[m-1]) return false;
  int days=365*(y-1970)+leaps(y-1)-leaps(1969)+d-1;
  for (int i=0;i<m-1;i++) days+=months[i];
  seconds=int64_t(days)*86400+h*3600+min*60+sec;
  return true;
}

enum class Band { Ok, Low, Full, Missing, Error };
inline Band storageBand(bool mounted,bool ready,uint64_t free) {
  if (!mounted) return Band::Missing;
  if (!ready) return Band::Error;
  if (free < Storage::recordingAdmissionBytes + Storage::reserveBytes) return Band::Full;
  if (free < uint64_t(kLowStorageRecordingsThreshold)*am1audio::maxWavBytes) return Band::Low;
  return Band::Ok;
}
inline const char* bandName(Band band) {
  constexpr const char* names[]={"ok","low","full","missing","error"};
  return names[unsigned(band)];
}
inline bool degraded(Band band,bool snapshotFailed) {
  return snapshotFailed || band==Band::Missing || band==Band::Error || band==Band::Full;
}

struct Write {
  char key[37]{}, id[37]{}, body[416]{};
  void clear() { *this={}; }
};
// All interpolated strings have a restricted alphabet (UUIDs, UTC or enums).
inline bool buildWrite(Write& write,Route route,const char* uuid,uint64_t version,
                       time_t now,Band band,bool snapshotFailed,
                       const am1::FirmwareUpdateRecord& update) {
  if (!validUUID(uuid) || !validUUID(write.id) || !validUUID(write.key) || version>kMaxVersion) return false;
  int n;
  if (route==Route::Ack) {
    n=snprintf(write.body,sizeof(write.body),"{\"device_id\":\"%s\",\"snapshot_version\":%" PRIu64 ",\"request_id\":\"%s\"}",uuid,version,write.id);
  } else {
    char date[21];
    if (!reporting(route) || !formatUtc(now,date) || !am1::validUpdateRecord(update)) return false;
    const char* quote=update.lastUpdateError[0] ? "\"" : "";
    n=snprintf(write.body,sizeof(write.body),"{\"device_id\":\"%s\",\"reported_at\":\"%s\",\"request_id\":\"%s\",\"status\":\"%s\",\"applied_snapshot_version\":%" PRIu64 ",\"storage_band\":\"%s\","
      "\"firmware_version\":\"%s\",\"update_state\":\"%s\",\"last_update_error\":%s%s%s}",
      uuid,date,write.id,degraded(band,snapshotFailed)?"degraded":"ok",version,bandName(band),
      am1::firmwareReleaseVersion,am1::updateStateName(update.updateState),
      quote,update.lastUpdateError[0] ? update.lastUpdateError : "null",quote);
  }
  return n>0 && size_t(n)<sizeof(write.body);
}

struct CheckIn {
  uint64_t version=0, groupVersion=0;
  bool directWaiting=false, groupWaiting=false;
  char hash[65]{};

  bool needsSnapshot(uint64_t applied,const char* appliedHash,bool failed,bool checking) const {
    return checking || failed || version!=applied || strcmp(hash,appliedHash)!=0;
  }
};

inline bool readCheckIn(Slice json,CheckIn& out) {
  Field f[]={{"config_version"},{"group_config_version"},{"direct_waiting"},{"group_waiting"},{"snapshot_hash"}};
  auto boolean=[](Slice value,bool& flag) {
    flag=value.equals("true");
    return flag || value.equals("false");
  };
  return JsonReader(json).fields(f,true)
      && unsignedInteger(f[0].value,kMaxVersion,out.version)
      && unsignedInteger(f[1].value,kMaxVersion,out.groupVersion)
      && boolean(f[2].value,out.directWaiting) && boolean(f[3].value,out.groupWaiting)
      && JsonReader::ascii(f[4].value,out.hash,sizeof(out.hash))
      && strspn(out.hash,"0123456789abcdef")==64;
}

struct Code { char code[12]{}, box[11]{}, expires[40]{}; int64_t until=0; };
inline uint32_t remainingCodeMs(const Code& code,time_t clock) {
  if (!code.code[0] || clock<kValidClock || clock>=code.until) return 0;
  return 1000*std::min<int64_t>(kEnrollmentMs/1000,code.until-clock);
}
struct PickupRecord {
  Code challenge;
  char token[65]{};
  void clear() { clearSensitiveBuffer(token); challenge={}; }
};
inline bool validBoxNumber(const char* box) {
  if (strlen(box)!=10 || strncmp(box,"AM1-",4)) return false;
  for (const char* p=box+4;*p;++p) if (*p<=' ' || *p>'~') return false;
  return true;
}
inline bool readCode(Slice json,PickupRecord& record) {
  Code& out=record.challenge;
  Field f[]={{"code"},{"box_number"},{"expires_at"},{"pickup_token"}};
  return JsonReader(json).fields(f) && JsonReader::ascii(f[0].value,out.code,sizeof(out.code)) && validCode(out.code)
      && JsonReader::ascii(f[1].value,out.box,sizeof(out.box)) && validBoxNumber(out.box)
      && JsonReader::ascii(f[2].value,out.expires,sizeof(out.expires)) && parseUtc(out.expires,out.until)
      && JsonReader::ascii(f[3].value,record.token,sizeof(record.token)) && validSecret(record.token);
}
using PickupBody = char[sizeof("{\"pickup_token\":\"\"}")+64];
inline bool buildPickupBody(const char* token,PickupBody& body) {
  if (!validSecret(token)) return false;
  int n=snprintf(body,sizeof(body),"{\"pickup_token\":\"%s\"}",token);
  return n>0 && size_t(n)<sizeof(body);
}
inline bool waitingForOwner(Slice json) {
  Field f[]={{"state"}};
  return JsonReader(json).fields(f) && f[0].value.equals("\"waiting\"");
}
inline bool readPickup(Slice json,char (&secret)[65],char (&box)[49]) {
  Field f[]={{"state"},{"device_secret"},{"box_number"}};
  return JsonReader(json).fields(f) && f[0].value.equals("\"linked\"")
      && JsonReader::ascii(f[1].value,secret,sizeof(secret)) && validSecret(secret)
      && JsonReader::ascii(f[2].value,box,sizeof(box)) && box[0];
}
inline bool nullSnapshot(Slice s) {
  while (s.first<s.end && jsonSpace(*s.first)) ++s.first;
  while (s.first<s.end && jsonSpace(s.end[-1])) --s.end;
  return s.equals("null");
}
struct SnapshotEnvelope {
  uint64_t version=0;
  Slice payload{};
  char requestId[65]{}; // Only serial-safe correlation IDs are logged.
};
inline AllowlistError readSnapshotEnvelope(Slice json,SnapshotEnvelope& envelope) {
  if (json.first && size_t(json.end-json.first)>kSnapshotBytes) return AllowlistError::SnapshotTooLarge;
  Field f[]={{"snapshot_version"},{"payload"},{"issued_at"},{"request_id"}};
  bool complete=JsonReader(json).fields(f);
  if (!JsonReader::ascii(f[3].value,envelope.requestId,sizeof(envelope.requestId))
      || !validRequestId(envelope.requestId) || validSecret(envelope.requestId)) envelope.requestId[0]=0;
  if (!complete) return AllowlistError::MalformedJson;
  char date[40]; int64_t seconds;
  if (!unsignedInteger(f[0].value,kMaxVersion,envelope.version) || !envelope.version
      || !f[1].value.first || *f[1].value.first!='{' || !JsonReader::ascii(f[2].value,date,sizeof(date))
      || !parseUtc(date,seconds) || !f[3].value.first || *f[3].value.first!='"' || f[3].value.end-f[3].value.first<=2)
    return AllowlistError::InvalidEnvelope;
  envelope.payload=f[1].value;
  return AllowlistError::None;
}

inline AllowlistError parseSnapshotAllowlist(Slice json,SnapshotEnvelope& envelope,Allowlist& candidate) {
  auto error=readSnapshotEnvelope(json,envelope);
  if (error!=AllowlistError::None) return error;
  return parseAllowlistPayload(envelope.payload,candidate);
}

struct ServerError { const char* code=""; char id[65]{}; bool complete=false; };
inline ServerError readServerError(Slice json) {
  ServerError error;
  Field root[]={{"error"}}, fields[]={{"code"},{"requestId"},{"message"},{"retryable"}};
  if (!JsonReader(json).fields(root) || !JsonReader(root[0].value).fields(fields)) return error;
  char code[32];
  if (!JsonReader::ascii(fields[0].value,code,sizeof(code))) return error;
  // Never log arbitrary server text or a response body (pickup carries a secret).
  for (auto known:{"unauthenticated","validation_failed","idempotency_key_reused","not_found",
      "version_conflict","box_not_linked","retry_later","rate_limited","dependency_unavailable","internal"})
    if (!strcmp(code,known)) error.code=known;
  bool validId=JsonReader::ascii(fields[1].value,error.id,sizeof(error.id)) && validRequestId(error.id);
  error.complete=validId && fields[2].value.first && *fields[2].value.first=='"'
      && (fields[3].value.equals("true") || fields[3].value.equals("false"));
  if (!validId || validSecret(error.id)) error.id[0]=0;
  return error;
}
inline uint32_t retryDelay(unsigned attempt,uint32_t jitter) {
  unsigned shift=std::min(attempt ? attempt-1 : 0u,8u);
  return std::min<uint32_t>(300000u,(1000u<<shift) + jitter%(1u+(500u<<shift)));
}
inline bool due(uint32_t now,uint32_t deadline) { return int32_t(now-deadline)>=0; }
}
