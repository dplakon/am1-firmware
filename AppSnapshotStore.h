#pragma once
#include "AppProtocol.h"

namespace am1app {
// Main task only. Recovery borrows the idle HTTP body buffer. The on-card
// header has explicit offsets and CRCs for both metadata and exact JSON bytes.
class AppSnapshotStore {
  static constexpr size_t headerBytes=92;
  static constexpr const char* marker="/am1-box/app-snapshot.ready";
  static const char* fileName(int slot) {
    return slot ? "/am1-box/app-snapshot1.bin" : "/am1-box/app-snapshot0.bin";
  }
  struct Copy {
    uint32_t generation=0, crc=0;
    uint64_t version=0;
    size_t size=0;
    char epoch[37]{};
    bool valid=false, withAllowlist=false;
  };
  Copy latest;
  int active=0;
  bool mirrored=false;
  static void makeHeader(uint8_t (&h)[headerBytes],const char* uuid,const Copy& copy) {
    memcpy(h,copy.withAllowlist ? "AM1CFG02" : "AM1CFG01",8);
    am1wav::put32(h+8,copy.generation);
    memcpy(h+12,uuid,36); memcpy(h+48,copy.epoch,36);
    am1wav::put32(h+84,copy.crc);
    am1wav::put32(h+88,am1store::crc(h,88));
  }
  static Copy read(int slot,const char* uuid,char* buffer,Allowlist& candidate) {
    Copy c;
    uint8_t h[headerBytes];
    File f=SD.open(fileName(slot),FILE_READ);
    size_t n=f ? f.size() : 0;
    if (n<=headerBytes || n>headerBytes+kSnapshotBytes || f.read(h,sizeof(h))!=sizeof(h)
        || am1store::crc(h,88)!=am1wav::u32(h+88) || memcmp(h+12,uuid,36)) return c;
    c.withAllowlist=!memcmp(h,"AM1CFG02",8);
    if (!c.withAllowlist && memcmp(h,"AM1CFG01",8)) return c;
    c.size=n-headerBytes; c.generation=am1wav::u32(h+8); c.crc=am1wav::u32(h+84);
    memcpy(c.epoch,h+48,36);
    if (!validUUID(c.epoch) || f.read(reinterpret_cast<uint8_t*>(buffer),c.size)!=c.size) return c;
    if (am1store::crc(reinterpret_cast<uint8_t*>(buffer),c.size)!=c.crc) return c;
    // A legacy copy establishes only that a fetch is due. Never derive an
    // ACK or a membership decision from it, even if its allowlist is empty.
    if (c.withAllowlist) {
      SnapshotEnvelope envelope;
      auto error=parseSnapshotAllowlist({buffer,buffer+c.size},envelope,candidate);
      if (error!=AllowlistError::None) {
        Serial.printf("[AM1APP] {\"event\":\"saved_snapshot_invalid\",\"reason\":\"%s\",\"snapshot_request_id\":\"%s\"}\n",
                      allowlistErrorName(error),envelope.requestId);
        return c;
      }
      c.version=envelope.version;
    }
    c.valid=true;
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
  // Inspect both committed copies before allowing normal recovery to repair either.
  static bool confirmsAssignment(const char* uuid,const char* epoch,char* scratch,Allowlist& candidate) {
    // Pre-snapshot cards have no pairing evidence. Reject conflicting
    // UUIDs in any later indexes before publishing the first owner marker.
    if (!SD.exists(marker) && !SD.exists(fileName(0)) && !SD.exists(fileName(1))) {
      auto compatible=[&](const char* path,size_t offset) {
        if (!SD.exists(path)) return true;
        File file=SD.open(path,FILE_READ);
        uint8_t owner[36];
        return file && file.seek(offset) && file.read(owner,sizeof(owner))==sizeof(owner)
            && !memcmp(owner,uuid,sizeof(owner));
      };
      return compatible("/am1-box/users0.bin",12) && compatible("/am1-box/users1.bin",12)
          && compatible("/am1-box/groups0.idx",4) && compatible("/am1-box/groups1.idx",4);
    }
    File flag=SD.open(marker,FILE_READ);
    uint8_t value=0;
    if (!flag || flag.size()!=1 || flag.read(&value,1)!=1 || value!=1) return false;
    flag.close();
    const Copy a=read(0,uuid,scratch,candidate);
    const Copy b=read(1,uuid,scratch,candidate);
    return a.valid && b.valid && !strcmp(a.epoch,epoch) && !strcmp(b.epoch,epoch)
        && a.generation==b.generation && a.crc==b.crc && a.size==b.size && a.withAllowlist==b.withAllowlist;
  }
  bool ready=false;
  bool contains(const char* epoch) const { return ready && mirrored && latest.valid && !strcmp(epoch,latest.epoch); }
  bool needsAllowlistRefresh(const char* epoch) const { return contains(epoch) && !latest.withAllowlist; }
  uint64_t version() const { return latest.version; }
  bool recover(const char* uuid,char* scratch,Allowlist& candidate) {
    ready=mirrored=false;
    Copy a=read(0,uuid,scratch,candidate), b=read(1,uuid,scratch,candidate);
    if (!a.valid && !b.valid) {
      latest={};
      ready=!SD.exists(fileName(0)) && !SD.exists(fileName(1)) && !SD.exists(marker);
      return ready;
    }
    active=b.valid && (!a.valid || am1store::newer(b.generation,a.generation)) ? 1 : 0;
    latest=active ? b : a;
    mirrored=a.valid && b.valid && a.generation==b.generation && a.crc==b.crc
        && a.size==b.size && a.withAllowlist==b.withAllowlist && !strcmp(a.epoch,b.epoch);
    if (!mirrored) {
      if (!read(active,uuid,scratch,candidate).valid || !writeCopy(1-active,uuid,latest,scratch)) return false;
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
    if (contains(epoch) && latest.withAllowlist && latest.version==version && latest.crc==next.crc && latest.size==next.size) {
      File f=SD.open(fileName(active),FILE_READ);
      if (f && f.seek(headerBytes) && verify(f,reinterpret_cast<const uint8_t*>(json.first),next.size)) return true;
    }
    next.valid=next.withAllowlist=true; next.generation=latest.generation+1; next.version=version;
    strcpy(next.epoch,epoch);
    // Keep the previous verified copy until its replacement reads back.
    if (!writeCopy(1-active,uuid,next,json.first) || !writeCopy(active,uuid,next,json.first) || !recordPresence()) {
      ready=mirrored=false; return false;
    }
    latest=next; mirrored=true; return true;
  }
};
}
