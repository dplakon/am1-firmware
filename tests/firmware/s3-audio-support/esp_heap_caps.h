#pragma once
#include <cassert>
#include <cstddef>
#include <cstdint>

constexpr uint32_t MALLOC_CAP_INTERNAL=1,MALLOC_CAP_DMA=2;
constexpr uint32_t MALLOC_CAP_SPIRAM=8,MALLOC_CAP_8BIT=4;
inline size_t largestPsram=0,stageSize=0;
inline bool externalStage=false;
inline size_t freeDma=128*1024,largestDma=64*1024;
inline size_t heap_caps_get_free_size(uint32_t caps){
  assert(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA));
  return freeDma-(externalStage?0:stageSize);
}
inline size_t heap_caps_get_largest_free_block(uint32_t caps){
  if(caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT))return largestPsram;
  assert(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA));
  return largestDma;
}

#include <cstdlib>

inline void* liveStage=nullptr;
inline void* heap_caps_malloc(size_t bytes,uint32_t caps){
  externalStage=caps==(MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT);
  assert(!liveStage && (externalStage || caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT)));
  assert(bytes<=(externalStage?largestPsram:largestDma));
  stageSize=bytes;
  return liveStage=std::malloc(bytes);
}
inline void heap_caps_free(void* ptr){
  assert(ptr==liveStage);
  std::free(ptr);liveStage=nullptr;stageSize=0;
}
