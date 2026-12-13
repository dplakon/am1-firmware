#pragma once
#include <Preferences.h>
#include <cstdio>
#include "DeviceUuid.h"
#include <esp_system.h>
namespace am1app {
inline void freshUuid(char (&out)[37]) {
  uint8_t bytes[16];
  esp_fill_random(bytes,sizeof(bytes));
  bytes[6]=(bytes[6]&15)|64;
  bytes[8]=(bytes[8]&63)|128;
  const char* digits="0123456789abcdef";
  char* p=out;
  for (unsigned i=0;i<16;i++) {
    if (i==4 || i==6 || i==8 || i==10) *p++='-';
    *p++=digits[bytes[i]>>4]; *p++=digits[bytes[i]&15];
  }
  *p=0;
}

}

// Public Box UUID for enrollment and every operational request. The device
// credential itself is issued at pickup and stored by AppCredentials.
class DeviceIdentity {
public:
  char uuid[37]{};
  const char* error="Identity unavailable";
  bool begin(const char* chip) {
    uuid[0]=0;
    if (strlen(chip)!=12 || strspn(chip,"0123456789abcdef")!=12) return false;
    Preferences prefs;
    if (!prefs.begin("am1-box",false)) return false;
    char record[50]{};
    if (!prefs.isKey("identity")) {
      char generated[37];
      am1app::freshUuid(generated);
      snprintf(record,sizeof(record),"%s %s",chip,generated);
      if (prefs.putString("identity",record)!=sizeof(record)-1) return false;
    }
    if (prefs.getString("identity",record,sizeof(record))!=sizeof(record)
        || memcmp(record,chip,12) || record[12]!=' ' || !validUUID(record+13)) return false;
    strcpy(uuid,record+13);
    return true;
  }
};
