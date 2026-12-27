#pragma once
#include "AppProtocol.h"

// Stable slot numbers are local to a paired archive. They are never a wire address.
struct GroupEntry {
  char groupId[37]{},membershipId[37]{},name[65]{},key[37]{};
  uint32_t cutoff=0,muteRevision=0,memberCount=0;
  bool active=false,canSend=false,muted=false,pending=false;
};

enum class GroupSync { Unknown, Synced, Unsupported };

class GroupBook {
public:
  static constexpr int capacity=128;
private:
  static constexpr int headerSize=60, recordSize=193;
  static constexpr const char* stagePath="/am1-box/groups.tmp";
  static const char* path(int copy) { return copy ? "/am1-box/groups1.idx" : "/am1-box/groups0.idx"; }
  struct Index { uint32_t generation=0; uint64_t revision=0; int count=0; };
  char owner[37]{};
  int current=0,stagedCount=0;
  uint32_t baseGeneration=0;
  uint64_t candidate=0;
  bool conflict=false;
  GroupEntry cached;
  int cachedSlot=-1;
  File staging;
  // Accelerate stable-slot matches without keeping variable-length names in RAM.
  // A hash collision must never select another group's card slot.
  uint32_t hashes[capacity]{};
  uint8_t seen[(capacity+7)/8]{};
  static uint32_t hashId(const char* id) {
    return am1store::crc(reinterpret_cast<const uint8_t*>(id),36);
  }
  static bool writeEntry(File& f,const GroupEntry& entry) {
    uint8_t b[recordSize]{};
    memcpy(b,entry.groupId,37); memcpy(b+37,entry.membershipId,37);
    memcpy(b+74,entry.name,65); memcpy(b+139,entry.key,37);
    am1wav::put32(b+176,entry.cutoff); am1wav::put32(b+180,entry.muteRevision);
    am1wav::put32(b+184,entry.memberCount);
    b[188]=entry.active | (entry.canSend<<1) | (entry.muted<<2) | (entry.pending<<3);
    am1wav::put32(b+189,am1store::crc(b,189));
    return f.write(b,sizeof(b))==sizeof(b);
  }
  static bool readEntry(File& f,GroupEntry& entry) {
    uint8_t b[recordSize];
    if (f.read(b,sizeof(b))!=sizeof(b) || am1store::crc(b,189)!=am1wav::u32(b+189)
        || b[36] || b[73] || b[138] || b[175] || b[188]>15) return false;
    memcpy(entry.groupId,b,37); memcpy(entry.membershipId,b+37,37);
    memcpy(entry.name,b+74,65); memcpy(entry.key,b+139,37);
    entry.cutoff=am1wav::u32(b+176); entry.muteRevision=am1wav::u32(b+180);
    entry.memberCount=am1wav::u32(b+184);
    entry.active=b[188]&1; entry.canSend=b[188]&2; entry.muted=b[188]&4; entry.pending=b[188]&8;
    return validUUID(entry.groupId) && validUUID(entry.membershipId) && *entry.name
        && (!entry.pending || validUUID(entry.key));
  }
  bool inspect(const char* file,Index& index) {
    File f=SD.open(file,FILE_READ);
    uint8_t h[headerSize];
    if (!f || f.read(h,sizeof(h))!=sizeof(h) || memcmp(h,"GRP1",4) || memcmp(h+4,owner,36)
        || am1store::crc(h,56)!=am1wav::u32(h+56)) return false;
    index={am1wav::u32(h+40),am1wav::u32(h+44) | uint64_t(am1wav::u32(h+48))<<32,int(am1wav::u32(h+52))};
    if (index.count<0 || index.count>capacity || f.size()!=headerSize+index.count*recordSize) return false;
    GroupEntry item;
    for (int i=0;i<index.count;++i) if (!readEntry(f,item)) return false;
    return true;
  }
  void activate(int copy,Index index) {
    current=copy; generation=index.generation; count=index.count; revision=index.revision; cachedSlot=-1;
  }
  bool publish() {
    uint8_t h[headerSize]{};
    memcpy(h,"GRP1",4); memcpy(h+4,owner,36);
    am1wav::put32(h+40,generation+1); am1wav::put32(h+44,uint32_t(candidate));
    am1wav::put32(h+48,candidate>>32); am1wav::put32(h+52,stagedCount);
    am1wav::put32(h+56,am1store::crc(h,56));
    bool ok=staging.seek(0) && staging.write(h,sizeof(h))==sizeof(h);
    staging.flush(); staging.close();
    Index index;
    const char* next=path(1-current);
    if (!ok || !inspect(stagePath,index) || (SD.exists(next) && !SD.remove(next))
        || !SD.rename(stagePath,next) || !inspect(next,index)) return false;
    activate(1-current,index);
    return true;
  }
  bool copyEntries(int replace=-1,const GroupEntry* updated=nullptr) {
    staging.close(); staging=SD.open(stagePath,FILE_WRITE);
    uint8_t h[headerSize]{};
    if (!staging || staging.write(h,sizeof(h))!=sizeof(h)) return false;
    memset(seen,0,sizeof(seen));
    stagedCount=count; baseGeneration=generation; conflict=false;
    File prior=SD.open(path(current),FILE_READ);
    if (count && (!prior || !prior.seek(headerSize))) return false;
    GroupEntry entry;
    for (int i=0;i<count;++i) {
      if (!readEntry(prior,entry)) return false;
      hashes[i]=hashId(entry.groupId);
      if (i==replace) entry=*updated;
      if (replace<0) { entry.active=entry.canSend=entry.pending=false; entry.key[0]=0; }
      if (!writeEntry(staging,entry)) return false;
    }
    return true;
  }
  bool save(int slot,const GroupEntry& entry) {
    candidate=revision;
    return copyEntries(slot,&entry) && publish();
  }
public:
  int count=0;
  uint64_t revision=0;
  uint32_t generation=0;
  GroupSync sync=GroupSync::Unknown;
  bool ready=false,full=false,offline=false;
  bool available() const { return sync==GroupSync::Synced && !offline; }
  bool begin(const char* uuid) {
    staging.close(); activate(0,{});
    sync=GroupSync::Unknown; ready=full=false;
    if (!validUUID(uuid)) return false;
    strcpy(owner,uuid);
    Index a,b;
    bool first=inspect(path(0),a),second=inspect(path(1),b);
    if (!first && !second) return ready=!SD.exists(path(0)) && !SD.exists(path(1));
    if (second && (!first || am1store::newer(b.generation,a.generation))) activate(1,b);
    else activate(0,a);
    return ready=true;
  }
  // The returned pointer is borrowed until the next lookup or publication.
  const GroupEntry* get(int slot) {
    if (!ready || slot<0 || slot>=count) return nullptr;
    if (slot!=cachedSlot) {
      cachedSlot=-1;
      File f=SD.open(path(current),FILE_READ);
      if (!f || !f.seek(headerSize+slot*recordSize) || !readEntry(f,cached)) { ready=false; return nullptr; }
      cachedSlot=slot;
    }
    return &cached;
  }
  int find(const char* id) {
    for (int i=0;i<count;++i) {
      auto item=get(i);
      if (item && !strcmp(id,item->groupId)) return i;
    }
    return -1;
  }
  bool toggle(int slot,am1::Experience& device) {
    auto entry=get(slot);
    if (!entry || !entry->active) return false;
    GroupEntry edit=*entry;
    edit.muted=!edit.muted; edit.pending=true;
    am1app::freshUuid(edit.key);
    if (edit.muted) edit.cutoff=std::max(edit.cutoff,uint32_t(device.nextId-1));
    return save(slot,edit);
  }
  bool suppress(int slot,int id) {
    auto entry=get(slot);
    if (!entry || id<0) return false;
    if (entry->cutoff>=uint32_t(id)) return true;
    GroupEntry edit=*entry; edit.cutoff=id;
    return save(slot,edit);
  }
  bool startSnapshot(uint64_t version) {
    if (!ready || version<revision) return false;
    candidate=version; full=false;
    return copyEntries();
  }
  bool stage(GroupEntry entry,uint32_t lastId) {
    if (!staging || generation!=baseGeneration) return false;
    if (!validUUID(entry.groupId) || !validUUID(entry.membershipId)) return false;
    const uint32_t hash=hashId(entry.groupId);
    int prior=-1;
    for (int i=0;i<stagedCount;++i) {
      if (hashes[i]!=hash) continue;
      if (i>=count) return false; // A duplicated new row or collision invalidates this generation.
      const auto* old=get(i);
      if (!old) return false;
      if (!strcmp(old->groupId,entry.groupId)) { prior=i; break; }
    }
    if (!ready) return false;
    if (prior>=0) {
      const GroupEntry& old=*get(prior);
      entry.cutoff=old.cutoff;
      if (!strcmp(old.membershipId,entry.membershipId)) {
        if (old.muteRevision>entry.muteRevision) return false;
        if (old.pending && old.muteRevision==entry.muteRevision) {
          entry.muted=old.muted; entry.pending=true; strcpy(entry.key,old.key);
        } else if (old.pending && entry.muted!=old.muted) conflict=true;
      }
    }
    if (entry.muted) entry.cutoff=std::max(entry.cutoff,lastId);
    entry.active=true;
    int slot=prior;
    if (slot<0) {
      if (stagedCount>=capacity) { full=true; return false; }
      slot=stagedCount++;
    }
    if (seen[slot/8]&(1u<<(slot%8))) return false;
    seen[slot/8]|=1u<<(slot%8); hashes[slot]=hash;
    return staging.seek(headerSize+slot*recordSize) && writeEntry(staging,entry);
  }
  bool finishSnapshot(am1::Experience& device,uint32_t now) {
    if (generation!=baseGeneration || !staging || !publish()) return false;
    if (conflict) device.notify("Group mute updated",now);
    sync=GroupSync::Synced;
    return true;
  }
  void discard() { staging.close(); }
};
