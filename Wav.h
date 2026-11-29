#pragma once
#include <stdint.h>
#include <stddef.h>
#include <cstring>
namespace am1wav {
inline uint16_t u16(const uint8_t* p){return uint16_t(p[0])|(uint16_t(p[1])<<8);}
inline uint32_t u32(const uint8_t* p){return uint32_t(p[0])|(uint32_t(p[1])<<8)|(uint32_t(p[2])<<16)|(uint32_t(p[3])<<24);}
inline void put16(uint8_t* p,uint16_t v){p[0]=v;p[1]=v>>8;}
inline void put32(uint8_t* p,uint32_t v){for(int i=0;i<4;i++)p[i]=v>>(8*i);}
struct Info {uint32_t rate=0,frames=0;};
// Canonical PCM WAVs only: our recordings and the three packaged samples.
inline bool parse(const uint8_t* h,size_t bytes,uint64_t fileSize,Info& info){
  if(bytes!=44 || fileSize<44 || memcmp(h,"RIFF",4) || memcmp(h+8,"WAVEfmt ",8) || u32(h+16)!=16 ||
     u16(h+20)!=1 || u16(h+22)!=1 || u16(h+34)!=16 || u16(h+32)!=2 || memcmp(h+36,"data",4))return false;
  uint32_t rate=u32(h+24),data=u32(h+40);
  if((rate!=8000 && rate!=32000) || u32(h+28)!=rate*2 || !data || data%2 || uint64_t(data)+44!=fileSize ||
     uint64_t(u32(h+4))+8!=fileSize)return false;
  info={rate,data/2};return true;
}
inline void header(uint8_t* h,uint32_t rate,uint32_t frames){
  memset(h,0,44);memcpy(h,"RIFF",4);put32(h+4,36+frames*2);memcpy(h+8,"WAVEfmt ",8);
  put32(h+16,16);put16(h+20,1);put16(h+22,1);put32(h+24,rate);put32(h+28,rate*2);
  put16(h+32,2);put16(h+34,16);memcpy(h+36,"data",4);put32(h+40,frames*2);
}
}
