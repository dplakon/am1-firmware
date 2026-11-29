#pragma once
#include <cstdlib>
#include <cstdint>
constexpr uint32_t MALLOC_CAP_SPIRAM=1,MALLOC_CAP_8BIT=2;
inline int allocationCalls=0,freeCalls=0;
inline uint32_t lastCapabilities=0;
inline bool failAllocation=false;
inline void* heap_caps_calloc(size_t count,size_t size,uint32_t caps){
  ++allocationCalls;lastCapabilities=caps;
  return failAllocation?nullptr:std::calloc(count,size);
}
inline void heap_caps_free(void* p){++freeCalls;std::free(p);}
