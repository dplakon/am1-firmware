#pragma once
#include "AppEndpoint.h"
#include "DeviceUuid.h"

namespace am1app {
// As in WiFiModel::wipe, volatile stores also clear short-lived stack copies
// when an optimizing build knows the buffer will never be read again.
template<size_t N> inline void clearSensitiveBuffer(char (&bytes)[N]) {
  volatile char* p=bytes;
  for (size_t i=0;i<N;i++) p[i]=0;
}
inline bool validSecret(const char* s) { return strlen(s)==64 && strspn(s,"0123456789abcdef")==64; }
}
