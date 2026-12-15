#pragma once
#include <SD.h>
#include "AppAllowlist.h"
#include "Manifest.h"

// The card remembers which user owns each history/draft slot. Only the
// currently applied snapshot activates slots, including after a restart.
class ContactBook {
  static constexpr int headerSize=49, recordSize=90;
  static constexpr size_t maxBytes=headerSize+am1::Experience::contactCapacity*recordSize+4;
  static uint8_t* buffer() { static uint8_t bytes[maxBytes]; return bytes; }
  uint32_t generation=0;
  static const char* path(int copy) {
    return copy ? "/am1-box/users1.bin" : "/am1-box/users0.bin";
  }
  bool read(int copy,uint32_t& version) {
    File file=SD.open(path(copy),FILE_READ);
    size_t size=file ? file.size() : 0;
    auto bytes=buffer();
    if (size<headerSize+4 || size>maxBytes || file.read(bytes,size)!=size
        || memcmp(bytes,"AM1USER1",8) || memcmp(bytes+12,self,36)
        || size!=headerSize+size_t(bytes[48])*recordSize+4
        || am1wav::u32(bytes+size-4)!=am1store::crc(bytes,size-4)) return false;
    for (unsigned i=0;i<bytes[48];++i) {
      auto record=bytes+headerSize+i*recordSize;
      if (!record[0] || !memchr(record,0,65) || !memchr(record+65,0,25)) return false;
    }
    version=am1wav::u32(bytes+8);
    return true;
  }
  bool save() {
    auto bytes=buffer();
    memcpy(bytes,"AM1USER1",8); am1wav::put32(bytes+8,++generation);
    memcpy(bytes+12,self,36); bytes[48]=count;
    auto cursor=bytes+headerSize;
    for (int i=0;i<count;++i) {
      memcpy(cursor,items[i].userId,65); memcpy(cursor+65,items[i].name,25); cursor+=recordSize;
    }
    am1wav::put32(cursor,am1store::crc(bytes,cursor-bytes));
    size_t n=cursor-bytes+4;
    for (int copy=0;copy<2;++copy) {
      File file=SD.open(path(copy),FILE_WRITE);
      bool ok=file && file.write(bytes,n)==n;
      file.flush(); file.close();
      file=SD.open(path(copy),FILE_READ);
      if (!ok || !file || file.size()!=n) return false;
      uint8_t check[64];
      for (size_t pos=0;pos<n;) {
        size_t chunk=std::min(sizeof(check),n-pos);
        if (file.read(check,chunk)!=chunk || memcmp(check,bytes+pos,chunk)) return false;
        pos+=chunk;
      }
    }
    return true;
  }
  char self[37]{};
public:
  struct Contact { char userId[65]{},name[25]{}; bool active=false; };
  Contact items[am1::Experience::contactCapacity];
  int count=0;
  bool ready=false;
  bool begin(const char* uuid) {
    if (!validUUID(uuid)) return false;
    strcpy(self,uuid);
    uint32_t a=0,b=0;
    bool first=read(0,a),second=read(1,b);
    if (!first && !second) return ready=!SD.exists(path(0)) && !SD.exists(path(1))
        && !SD.exists("/am1-box/users.ready");
    if (!read(second && (!first || am1store::newer(b,a)) ? 1 : 0,generation)) return false;
    auto bytes=buffer();
    count=bytes[48];
    for (int i=0;i<count;++i) {
      auto record=bytes+headerSize+i*recordSize;
      memcpy(items[i].userId,record,65); memcpy(items[i].name,record+65,25);
      items[i].active=false;
    }
    ready=(first && second && a==b) || save();
    return ready;
  }
  int find(const char* userId) const {
    for (int i=0;i<count;++i) if (!strcmp(items[i].userId,userId)) return i;
    return -1;
  }
  void attach(am1::Experience& device) const {
    int previous=device.selectedContact;
    bool settings=previous==device.contactCount && device.contactCount>0;
    device.contactCount=count;
    for (int i=0;i<device.contactCapacity;++i) {
      device.contactActive[i]=ready && i<count && items[i].active;
      device.names[i]=i<count ? items[i].name : "Contact";
    }
    if (device.inGroup())return;
    if (settings) device.selectedContact=count;
    else if (!device.isContact() || (device.view==am1::Contacts && !device.contactActive[previous])) device.selectFirst();
    if (device.selectedContact!=previous) device.stop();
  }
  int apply(const am1app::Allowlist* list,am1::Experience& device) {
    for (auto& item:items) item.active=false;
    bool changed=false;
    int skipped=0;
    for (int i=0;ready && list && i<list->entryCount;++i) {
      const auto& entry=list->entries[i];
      if (!am1app::validMessageUserId(entry.userId,entry.userIdBytes)) { ++skipped; continue; }
      int slot=find(entry.userId);
      if (slot<0) {
        if (count==device.contactCapacity) { ++skipped; continue; }
        slot=count++;
        strcpy(items[slot].userId,entry.userId);
        changed=true;
      }
      auto& item=items[slot];
      item.active=true;
      char name[25]{};
      for (unsigned j=0;j<entry.displayNameBytes;++j) name[j]=entry.displayName[j] ? entry.displayName[j] : '?';
      if (strcmp(item.name,name)) { strcpy(item.name,name); changed=true; }
    }
    if (changed) {
      ready=save();
      if (ready && !SD.exists("/am1-box/users.ready")) {
        File marker=SD.open("/am1-box/users.ready",FILE_WRITE);
        ready=bool(marker); marker.close();
      }
    }
    attach(device);
    return skipped;
  }
};
