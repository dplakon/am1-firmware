#pragma once
#include "AppProtocol.h"

namespace am1app {
enum class Credential { Missing, Ready, Damaged };
class AppCredentials {
  char hardware[13]{};
  char bootstrap[65]{}, operational[65]{}, epoch[37]{};
  static constexpr const char* space="am1-app";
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
  Credential loadBootstrapCredential(Preferences& prefs) {
    // TODO(firmware PR "USB enrollment of the AM-1 bootstrap credential"): provision this NVS value over USB.
    if (!prefs.isKey("bootstrap")) return Credential::Missing;
    size_t n=prefs.getString("bootstrap",bootstrap,sizeof(bootstrap));
    return n==sizeof(bootstrap) && validSecret(bootstrap) ? Credential::Ready : Credential::Damaged;
  }
public:
  Credential begin(const char* chip) {
    clearSensitiveBuffer(bootstrap);
    clearSensitiveBuffer(operational);
    memset(epoch,0,sizeof(epoch));
    if (strlen(chip)!=12 || strspn(chip,"0123456789abcdef")!=12) return Credential::Damaged;
    strcpy(hardware,chip);
    Preferences prefs;
    if (!prefs.begin(space,false)) return Credential::Damaged;
    auto result=loadBootstrapCredential(prefs);
    auto op=readOperational(prefs,operational,epoch);
    prefs.end();
    if (op==Credential::Damaged) result=op;
    if (result!=Credential::Ready) {
      clearSensitiveBuffer(bootstrap); clearSensitiveBuffer(operational); memset(epoch,0,sizeof(epoch));
    }
    return result;
  }
  const char* bearer(Route route) const { return enrollment(route) ? bootstrap : operational; }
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
