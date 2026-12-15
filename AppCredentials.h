#pragma once
#include "AppProtocol.h"

namespace am1app {
enum class Credential { Missing, Ready, Damaged };
// NVS strings include a final NUL on read. Space separates bounded ASCII fields.
using PickupStorage = char[8+12+1+64+1+11+1+10+1+39+1];
inline bool encodePickupRecord(PickupStorage& out,const char* hardware,const PickupRecord& record) {
  const Code& c=record.challenge;
  int64_t expiry;
  if (!validSecret(record.token) || !validCode(c.code) || !validBoxNumber(c.box) || !parseUtc(c.expires,expiry)) return false;
  int n=snprintf(out,sizeof(out),"AM1PK01 %s %s %s %s %s",hardware,record.token,c.code,c.box,c.expires);
  return n>0 && size_t(n)<sizeof(out);
}
template<size_t N> inline bool takePickupField(const char*& input,char (&field)[N]) {
  const char* space=strchr(input,' ');
  if (!space || space==input || size_t(space-input)>=N) return false;
  memcpy(field,input,space-input); field[space-input]=0; input=space+1;
  return true;
}
inline bool decodePickupRecord(const char* input,const char* hardware,PickupRecord& record) {
  char storedHardware[13]{};
  if (strncmp(input,"AM1PK01 ",8)) return false;
  input+=8;
  Code& c=record.challenge;
  if (!takePickupField(input,storedHardware) || strcmp(hardware,storedHardware)
      || !takePickupField(input,record.token) || !validSecret(record.token)
      || !takePickupField(input,c.code) || !validCode(c.code)
      || !takePickupField(input,c.box) || !validBoxNumber(c.box)
      || strlen(input)>=sizeof(c.expires) || !parseUtc(input,c.until)) return false;
  strcpy(c.expires,input);
  return true;
}

// Persist at most two strikes. Only a fresh check-in can confirm revocation.
struct AuthFailures {
  int64_t first=0;
  uint32_t count=0;
  uint32_t pairing=0;
  bool confirmed(time_t clock) const { return count==2 && clock-first>=30*60; }
  AuthFailures afterDenial(time_t clock) const {
    if (!count || clock<first) return {clock,1,pairing};
    return {first,2,pairing};
  }
};

class AppCredentials {
  char hardware[13]{};
  char operational[65]{}, epoch[37]{};
  static constexpr const char* space="am1-box";
  // One atomic record. The random public epoch scopes SD snapshots to this
  // pickup, even if the same physical Box is later assigned to another Line.
  Credential readOperational(Preferences& prefs,char (&secret)[65],char (&binding)[37]) const {
    if (!prefs.isKey("operational")) return Credential::Missing;
    char record[123]{};
    size_t n=prefs.getString("operational",record,sizeof(record));
    constexpr size_t length=8+12+1+36+1+64;
    bool ok=n==length+1 && strlen(record)==length && !memcmp(record,"AM1OP01 ",8)
        && !memcmp(record+8,hardware,12) && record[20]==' ' && record[57]==' ';
    if (ok) {
      record[57]=0;
      ok=validUUID(record+21) && validSecret(record+58);
      if (ok) { strcpy(secret,record+58); strcpy(binding,record+21); }
    }
    clearSensitiveBuffer(record);
    return ok ? Credential::Ready : Credential::Damaged;
  }
public:
  Credential begin(const char* chip,PickupRecord& pending,bool& erasePickup) {
    pending.clear(); erasePickup=false;
    clearSensitiveBuffer(operational); memset(epoch,0,sizeof(epoch));
    if (strlen(chip)!=12 || strspn(chip,"0123456789abcdef")!=12) return Credential::Damaged;
    strcpy(hardware,chip);
    Preferences prefs;
    if (!prefs.begin(space,false)) return Credential::Damaged;
    auto op=readOperational(prefs,operational,epoch);
    if (op!=Credential::Damaged && prefs.isKey("pickup")) {
      erasePickup=true;
      if (op==Credential::Missing) {
        PickupStorage record{};
        size_t n=prefs.getString("pickup",record,sizeof(record));
        if (n && n==strlen(record)+1 && decodePickupRecord(record,hardware,pending)) erasePickup=false;
        else pending.clear();
        clearSensitiveBuffer(record);
      }
    }
    prefs.end(); return op;
  }
  bool savePickupRecord(const PickupRecord& pending) const {
    Preferences prefs;
    if (!prefs.begin(space,false)) return false;
    PickupStorage record{},verified{};
    bool ok=encodePickupRecord(record,hardware,pending)
        && prefs.putString("pickup",record)==strlen(record)
        && prefs.getString("pickup",verified,sizeof(verified))==strlen(record)+1
        && !strcmp(record,verified);
    clearSensitiveBuffer(record); clearSensitiveBuffer(verified);
    prefs.end(); return ok;
  }
  bool erasePickupRecord() const {
    Preferences prefs;
    if (!prefs.begin(space,false)) return false;
    bool ok=!prefs.isKey("pickup") || (prefs.remove("pickup") && !prefs.isKey("pickup"));
    prefs.end(); return ok;
  }
  AuthFailures loadFailures() const {
    AuthFailures saved{};
    Preferences prefs;
    if (prefs.begin(space,true)) {
      if (!prefs.isKey("auth-retry") || prefs.getBytes("auth-retry",&saved,sizeof(saved))!=sizeof(saved)) saved={};
      prefs.end();
    }
    const auto pairing=am1store::crc(reinterpret_cast<const uint8_t*>(epoch),36);
    if (saved.pairing!=pairing || saved.first<kValidClock || saved.count>2) return {0,0,pairing};
    return saved;
  }
  bool saveFailures(const AuthFailures& failures) const {
    Preferences prefs;
    if (!prefs.begin(space,false)) return false;
    bool ok=failures.count ? prefs.putBytes("auth-retry",&failures,sizeof(failures))==sizeof(failures)
                          : !prefs.isKey("auth-retry") || prefs.remove("auth-retry");
    prefs.end();
    return ok;
  }
  const char* deviceSecret() const { return operational; }
  const char* binding() const { return epoch; }
  bool savePickup(const char* candidate) {
    if (!validSecret(candidate)) return false;
    Preferences prefs;
    if (!prefs.begin(space,false)) return false;
    char verified[65]{}, savedEpoch[37]{}, newEpoch[37]{}, record[123]{};
    bool ok=readOperational(prefs,verified,savedEpoch)!=Credential::Damaged;
    freshUuid(newEpoch);
    snprintf(record,sizeof(record),"AM1OP01 %s %s %s",hardware,newEpoch,candidate);
    ok=ok && prefs.putString("operational",record)==strlen(record)
        && readOperational(prefs,verified,savedEpoch)==Credential::Ready
        && !strcmp(verified,candidate) && !strcmp(savedEpoch,newEpoch);
    if (ok) { strcpy(operational,verified); strcpy(epoch,savedEpoch); }
    clearSensitiveBuffer(verified); clearSensitiveBuffer(record);
    prefs.end(); return ok;
  }
  bool forgetRevoked() {
    clearSensitiveBuffer(operational); memset(epoch,0,sizeof(epoch));
    Preferences prefs;
    if (!prefs.begin(space,false)) return false;
    bool ok=prefs.remove("operational") && !prefs.isKey("operational");
    prefs.end(); return ok;
  }
};
}
