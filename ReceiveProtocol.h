#pragma once
#include "DeviceUuid.h"
#include <cstdio>
#include <cstdint>
namespace am1receive {
inline bool lowerHex(const char* bytes,size_t n) {
  return strspn(bytes,"0123456789abcdef")==n;
}
inline bool validPath(const char* path) {
  return strlen(path)==63 && !strncmp(path,"/am1-box/m-",11)
      && lowerHex(path+11,48) && !strcmp(path+59,".wav");
}

// Losslessly fit the wire key into the catalog's 64-byte pathname field.
// Remove UUID punctuation and encode the recording number in eight hex digits.
inline bool messagePath(const char* key,char (&out)[64]) {
  size_t n=strlen(key);
  if (n<47 || n>56 || key[36]!='-' || key[n-9]!='-' || !lowerHex(key+n-8,8)) return false;
  char uuid[37]{};
  memcpy(uuid,key,36);
  if (!validUUID(uuid)) return false;
  const char* number=key+37;
  size_t digits=n-46;
  if (digits>1 && *number=='0') return false;
  uint64_t recording=0;
  for (size_t i=0;i<digits;++i) {
    if (number[i]<'0' || number[i]>'9') return false;
    recording=recording*10+(number[i]-'0');
  }
  if (recording>2000000000u) return false;
  char compactUuid[33]{};
  unsigned index=0;
  for (char c:uuid) if (c && c!='-') compactUuid[index++]=c;
  snprintf(out,sizeof(out),"/am1-box/m-%s%08lx%s.wav",compactUuid,(unsigned long)recording,key+n-8);
  return true;
}
}
