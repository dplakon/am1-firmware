#pragma once
#include <cassert>
#include <cstddef>
#include <cstdint>

constexpr uint32_t MALLOC_CAP_INTERNAL=1,MALLOC_CAP_DMA=2;
inline size_t freeDma=128*1024,largestDma=64*1024;
inline size_t heap_caps_get_free_size(uint32_t caps){
  assert(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA));
  return freeDma;
}
inline size_t heap_caps_get_largest_free_block(uint32_t caps){
  assert(caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA));
  return largestDma;
}

#include <cstdlib>
constexpr uint32_t MALLOC_CAP_8BIT=4;
inline void* liveStage=nullptr;
inline void* heap_caps_malloc(size_t bytes,uint32_t caps){
  assert(!liveStage && caps==(MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT));
  return liveStage=bytes<=largestDma?std::malloc(bytes):nullptr;
}
inline void heap_caps_free(void* ptr){
  assert(ptr==liveStage);
  std::free(ptr);liveStage=nullptr;
}
