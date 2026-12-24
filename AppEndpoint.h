#pragma once
#include <ctime>

namespace am1app {
// Lara's public AM-1 device project hostname (no scheme or path).
constexpr const char* host = "am1-device-box-connect.vercel.app";
constexpr unsigned short port = 443;
// Wi-Fi often comes up several seconds before the clock is usable for TLS.
constexpr time_t kValidClock=1735689600;
constexpr bool networkReady(bool connected,time_t clock) {
  return connected && clock>=kValidClock;
}
}
