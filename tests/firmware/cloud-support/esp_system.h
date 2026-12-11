#pragma once
#include <cstddef>
#include <cstdint>
// Deterministic test nonce source; production uses the ESP32 hardware RNG.
inline void esp_fill_random(void* buffer,size_t n){static uint32_t state=17;auto p=static_cast<uint8_t*>(buffer);while(n--){state=state*1664525u+1013904223u;*p++=state>>24;}}
inline uint32_t esp_random(){uint32_t n;esp_fill_random(&n,sizeof(n));return n;}
