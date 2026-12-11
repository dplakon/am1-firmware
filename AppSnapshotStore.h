#pragma once
#include "AppProtocol.h"

namespace am1app {
// Main task only. Recovery borrows the idle HTTP body buffer. The on-card
// header has explicit offsets and CRCs for both metadata and exact JSON bytes.
class AppSnapshotStore {
  static constexpr size_t headerBytes=92;
  static constexpr const char* marker="/am1-net/app-snapshot.ready";
  static const char* fileName(int slot) {
    return slot ? "/am1-net/app-snapshot1.bin" : "/am1-net/app-snapshot0.bin";
  }
  struct Copy {
    uint32_t generation=0, crc=0;
    uint64_t version=0;
    size_t size=0;
    char epoch[37]{};
    bool valid=false;
  };
  Copy latest;
  int active=0;
  bool mirrored=false;
  static void makeHeader(uint8_t (&h)[headerBytes],const char* uuid,const Copy& copy) {
    memcpy(h,"AM1CFG01",8);
    am1wav::put32(h+8,copy.generation);
    memcpy(h+12,uuid,36); memcpy(h+48,copy.epoch,36);
    am1wav::put32(h+84,copy.crc);
    am1wav::put32(h+88,am1store::crc(h,88));
  }
  static Copy read(int slot,const char* uuid,char* buffer) {
    Copy c;
    uint8_t h[headerBytes];
    File f=SD.open(fileName(slot),FILE_READ);
    size_t n=f ? f.size() : 0;
    if (n<=headerBytes || n>headerBytes+kSnapshotBytes || f.read(h,sizeof(h))!=sizeof(h)
        || memcmp(h,"AM1CFG01",8) || am1store::crc(h,88)!=am1wav::u32(h+88) || memcmp(h+12,uuid,36)) return c;
    c.size=n-headerBytes; c.generation=am1wav::u32(h+8); c.crc=am1wav::u32(h+84);
    memcpy(c.epoch,h+48,36);
    if (!validUUID(c.epoch) || f.read(reinterpret_cast<uint8_t*>(buffer),c.size)!=c.size) return c;
    c.valid=am1store::crc(reinterpret_cast<uint8_t*>(buffer),c.size)==c.crc
        && readSnapshotVersion({buffer,buffer+c.size},c.version);
    return c;
  }
  static bool verify(File& f,const uint8_t* data,size_t size) {
    uint8_t check[128];
    while (size) {
      size_t n=std::min(size,sizeof(check));
      if (f.read(check,n)!=n || memcmp(check,data,n)) return false;
      data+=n; size-=n;
    }
    return true;
  }
  static bool writeCopy(int slot,const char* uuid,const Copy& c,const char* json) {
    uint8_t header[headerBytes];
    makeHeader(header,uuid,c);
    auto body=reinterpret_cast<const uint8_t*>(json);
    File f=SD.open(fileName(slot),FILE_WRITE);
    bool ok=f && f.write(header,sizeof(header))==sizeof(header) && f.write(body,c.size)==c.size;
    f.flush(); f.close();
    f=SD.open(fileName(slot),FILE_READ);
    return ok && f && f.size()==headerBytes+c.size && verify(f,header,sizeof(header)) && verify(f,body,c.size);
  }
  static bool recordPresence() {
    if (SD.exists(marker)) return true;
    uint8_t byte=1;
    File f=SD.open(marker,FILE_WRITE);
    bool ok=f && f.write(&byte,1)==1;
    f.flush(); f.close();
    f=SD.open(marker,FILE_READ);
    return ok && f && f.size()==1 && f.read(&byte,1)==1 && byte==1;
  }
public:
  bool ready=false;
  bool contains(const char* epoch) const { return ready && mirrored && latest.valid && !strcmp(epoch,latest.epoch); }
  uint64_t version() const { return latest.version; }
  bool recover(const char* uuid,char* scratch) {
    ready=mirrored=false;
    Copy a=read(0,uuid,scratch), b=read(1,uuid,scratch);
    if (!a.valid && !b.valid) {
      latest={};
      ready=!SD.exists(fileName(0)) && !SD.exists(fileName(1)) && !SD.exists(marker);
      return ready;
    }
    active=b.valid && (!a.valid || am1store::newer(b.generation,a.generation)) ? 1 : 0;
    latest=active ? b : a;
    mirrored=a.valid && b.valid && a.generation==b.generation && a.crc==b.crc
        && a.size==b.size && !strcmp(a.epoch,b.epoch);
    if (!mirrored) {
      if (!read(active,uuid,scratch).valid || !writeCopy(1-active,uuid,latest,scratch)) return false;
      mirrored=true;
    }
    ready=recordPresence();
    return ready;
  }
  bool persist(const char* uuid,const char* epoch,Slice json,uint64_t version) {
    if (!ready) return false;
    Copy next;
    next.size=json.end-json.first;
    if (next.size>kSnapshotBytes || !validUUID(epoch)) return false;
    next.crc=am1store::crc(reinterpret_cast<const uint8_t*>(json.first),next.size);
    if (contains(epoch) && latest.version==version && latest.crc==next.crc && latest.size==next.size) return true;
    next.valid=true; next.generation=latest.generation+1; next.version=version;
    strcpy(next.epoch,epoch);
    // Keep the previous verified copy until its replacement reads back.
    if (!writeCopy(1-active,uuid,next,json.first) || !writeCopy(active,uuid,next,json.first) || !recordPresence()) {
      ready=mirrored=false; return false;
    }
    latest=next; mirrored=true; return true;
  }
};
}
