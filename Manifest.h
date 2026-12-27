#pragma once
#include "AudioLimits.h"
#include "Experience.h"
#include "Wav.h"
#include "ReceiveProtocol.h"
#include <cstdio>
namespace am1store {
constexpr size_t bufferSize=4096;
inline uint32_t crc(const uint8_t* p,size_t n){
  uint32_t c=~uint32_t(0);while(n--){c^=*p++;for(int i=0;i<8;i++)c=(c>>1)^(0xedb88320u & (0u-(c&1)));}return ~c;
}
inline bool newer(uint32_t a,uint32_t b){return int32_t(a-b)>0;}
inline void pathFor(int id,char* out,size_t n){snprintf(out,n,"/am1-box/rec-%08d.wav",id);}
inline bool validMessage(const am1::Message& m){
  if(m.id<0 || m.id>2000000000 || m.sample<0 || m.sample>=am1::Experience::contactCapacity || m.contact<0 || m.contact>=am1::Experience::contactCapacity ||
     !m.duration || m.duration>am1audio::maxDurationMs || !memchr(m.path,0,sizeof(m.path)))return false;
  if(!m.path[0])return false; // Real recordings only.
  if(!m.outgoing)return am1receive::validPath(m.path);
  char expected[64];pathFor(m.id,expected,sizeof(expected));return m.outgoing && strcmp(m.path,expected)==0;
}
inline void encodeMessage(uint8_t*& p,const am1::Message& m){
  am1wav::put32(p,m.id);p+=4;am1wav::put32(p,m.duration);p+=4;
  *p++=m.sample;*p++=m.contact;*p++=m.listened;*p++=m.outgoing;memcpy(p,m.path,64);p+=64;
}
inline bool decodeCore(const uint8_t*& p,am1::Message& m){
  m={};m.id=am1wav::u32(p);p+=4;m.duration=am1wav::u32(p);p+=4;m.sample=*p++;m.contact=*p++;
  if(p[0]>1 || p[1]>1)return false;m.listened=*p++;m.outgoing=*p++;memcpy(m.path,p,64);p+=64;
  return true;
}
inline bool decodeMessage(const uint8_t*& p,am1::Message& m){
  return decodeCore(p,m) && validMessage(m);
}
// Versioned, explicit little-endian format; no compiler-dependent struct layout.
inline size_t encode(const am1::Experience& d,uint32_t generation,uint8_t* out){
  if(d.count<0 || d.count>d.legacyCapacity || d.recording() || d.volumePercent<0 || d.volumePercent>100 || d.nextId<100 || d.nextId>2000000000)return 0;
  int ids[am1::Experience::legacyCapacity+am1::Experience::contactCapacity],used=0;
  for(int i=0;i<d.count;i++)ids[used++]=d.messages[i].id;
  for(auto& draft:d.drafts)if(draft.state==am1::DraftReady){if(!draft.message.outgoing)return 0;ids[used++]=draft.message.id;}
  for(int i=0;i<used;i++){if(ids[i]>=d.nextId)return 0;for(int j=0;j<i;j++)if(ids[i]==ids[j])return 0;}
  memset(out,0,bufferSize);memcpy(out,"AM1NET02",8);am1wav::put32(out+8,generation);
  uint8_t* p=out+24;am1wav::put32(p,d.nextId);p+=4;*p++=d.volumePercent;*p++=d.count;
  for(int i=0;i<d.count;i++){if(!validMessage(d.messages[i]))return 0;encodeMessage(p,d.messages[i]);}
  for(int i=0;i<am1::Experience::contactCapacity;i++){
    bool present=d.drafts[i].state==am1::DraftReady;*p++=present;
    if(present){if(!validMessage(d.drafts[i].message) || d.drafts[i].message.contact!=i)return 0;encodeMessage(p,d.drafts[i].message);}
  }
  size_t n=p-out;am1wav::put32(out+12,n);am1wav::put32(out+16,crc(out+24,n-24));
  am1wav::put32(out+20,crc(out,20));return n;
}
inline bool decode(const uint8_t* data,size_t n,am1::Experience& d,uint32_t& generation){
  if(n<31 || n>bufferSize || (memcmp(data,"AM1NET01",8) && memcmp(data,"AM1NET02",8)) || am1wav::u32(data+12)!=n ||
     crc(data,20)!=am1wav::u32(data+20) || crc(data+24,n-24)!=am1wav::u32(data+16))return false;
  am1::Experience result;result.reset(0,am1::Ready,0);
  const uint8_t* p=data+24;const uint8_t* end=data+n;
  result.nextId=am1wav::u32(p);p+=4;result.volumePercent=*p++;result.count=*p++;
  if(result.nextId<100 || result.nextId>2000000000 || result.volumePercent>100 || result.count>result.legacyCapacity)return false;
  for(int i=0;i<result.count;i++){
    if(end-p<76 || !decodeMessage(p,result.messages[i]))return false;
  }
  for(int i=0;i<(data[7]=='1'?1:am1::Experience::contactCapacity);i++){
    if(p==end || *p>1)return false;bool present=*p++;
    if(present){if(end-p<76 || !decodeMessage(p,result.drafts[i].message) || result.drafts[i].message.contact!=i || !result.drafts[i].message.outgoing)return false;result.drafts[i].state=am1::DraftReady;}
  }
  if(p!=end)return false;
  int ids[am1::Experience::legacyCapacity+am1::Experience::contactCapacity],used=0;
  for(int i=0;i<result.count;i++)ids[used++]=result.messages[i].id;
  for(auto& draft:result.drafts)if(draft.state==am1::DraftReady)ids[used++]=draft.message.id;
  for(int i=0;i<used;i++){if(ids[i]>=result.nextId)return false;for(int j=0;j<i;j++)if(ids[i]==ids[j])return false;}
  generation=am1wav::u32(data+8);d=result;return true;
}
}
