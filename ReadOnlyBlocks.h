#pragma once
#include <stdint.h>
#include <cstring>
#include <algorithm>
// USB may request partial sectors or span sector boundaries. Never expose a write path.
namespace am1usb {
template<class ReadSector>
int32_t readBlocks(uint32_t sectors,uint32_t lba,uint32_t offset,void* buffer,uint32_t length,ReadSector read){
 uint64_t start=uint64_t(lba)*512+offset,total=uint64_t(sectors)*512;
 if(!buffer || length>INT32_MAX || start>total || uint64_t(length)>total-start)return -1;
 uint8_t sector[512];auto* out=static_cast<uint8_t*>(buffer);uint32_t remaining=length;
 while(remaining){
  uint32_t index=uint32_t(start/512),within=uint32_t(start%512),n=std::min(512-within,remaining);
  if(!read(sector,index))return -1;
  memcpy(out,sector+within,n);out+=n;start+=n;remaining-=n;
 }
 return int32_t(length);
}
}
