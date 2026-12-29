#pragma once
#include "GroupBook.h"
#include "Storage.h"
#include <cerrno>

struct GroupFormat {
  struct Record {
    am1::Message message;
    char membership[37]{},delivery[37]{},label[97]{};
  };
  static constexpr uint32_t size=256,workspace=260;
  static constexpr const char* history="/am1-box/group-history.bin";
  static constexpr const char* marker="/am1-box/group-store.ready";
  static constexpr const char* checkpoints[]={"/am1-box/group-card0.bin","/am1-box/group-card1.bin"};
  static constexpr const char* magic="AM1GRP01";
  static constexpr const char* heard=nullptr;
  static constexpr const char* removed="gone";
  static constexpr const char* deleted=nullptr;

  static constexpr int membership=76,delivery=membership+37,label=delivery+37,event=label+97;
  static_assert(event==247 && event+4+1+4==size);
  static void encode(uint8_t* data,const Record& r){
    auto p=data;
    am1store::encodeMessage(p,r.message);
    memcpy(data+membership,r.membership,37);
    memcpy(data+delivery,r.delivery,37);
    memcpy(data+label,r.label,97);
    am1wav::put32(data+event,r.message.eventTime);
    data[event+4]=0;
  }
  static bool valid(const Record& r){
    const auto& m=r.message;
    return m.id>=100 && m.id<2000000000 && m.duration && m.duration<=am1audio::maxDurationMs &&
      !r.membership[36] && !r.delivery[36] && !r.label[96] &&
      validUUID(r.membership) && (m.outgoing || validUUID(r.delivery));
  }
  static void path(const Record& r,char (&out)[64]){
    if(r.message.outgoing)am1store::pathFor(r.message.id,out,sizeof(out));
    else snprintf(out,sizeof(out),"/am1-box/g-%s.wav",r.delivery);
  }
  static bool decode(const uint8_t* data,Record& r){
    auto p=data;
    auto& m=r.message;
    if(!am1store::decodeCore(p,m) || m.contact>=GroupBook::capacity || !memchr(m.path,0,64))return false;
    memcpy(r.membership,data+membership,37);
    memcpy(r.delivery,data+delivery,37);
    memcpy(r.label,data+label,97);
    m.eventTime=am1wav::u32(data+event);
    if(!valid(r))return false;
    char expected[64];path(r,expected);
    return !strcmp(expected,m.path);
  }
};

class GroupCatalog : public am1store::Catalog<GroupFormat> {
  friend class GroupHistory;
#ifndef ARDUINO_ARCH_ESP32
  friend struct IndexTest;
#endif
  static constexpr const char* staging="/am1-box/group-history.tmp";
  static constexpr int bytes=GroupFormat::workspace;
  bool checkpoint(){
    am1wav::put32(record+16,generation+1);
    return commit(record,check,20);
  }
  bool restore(){
    uint32_t gens[2]{},lengths[2]{};
    bool valid[2]{};
    for(int i=0;i<2;++i){
      valid[i]=readCheckpoint(i,record,lengths[i])==20;
      if(valid[i])gens[i]=am1wav::u32(record+16);
    }
    if(!valid[0] && !valid[1])return false;
    active=newestCopy(valid,gens);
    slots=lengths[active];generation=gens[active];
    File f=SD.open(catalog,FILE_READ);
    return f && f.size()>=slots*recordBytes;
  }
  // GM01 names were consecutive. On a gap, find the next numeric name
  // without allocating a list or opening the audio or descriptor files.
  bool nextAfterGap(const char* dir,int& number){
    File folder=SD.open(dir,FILE_READ);
    if(!folder)return false;
    int next=INT_MAX;
    unsigned visited=0;
    for(;;){
      if(++visited%32==0){progress();delay(1);}
      errno=0;
      auto file=folder.getNextFileName();
      if(!file.length()){
        if(errno)return false;
        break;
      }
      const char* base=strrchr(file.c_str(),'/');
      if(!base || base[1]<'1' || base[1]>'9')continue;
      char* end;
      long n=strtol(base+1,&end,10);
      if(!strcmp(end,".msg") && n>number && n<next)next=int(n);
    }
    number=next;
    return true;
  }
  bool importGroup(const char* group,int slot){
    char dir[64];snprintf(dir,sizeof(dir),"/am1-box/%s",group);
    auto state=am1store::messagePathState(dir);
    if(state==am1store::PathState::Missing)return true;
    if(state==am1store::PathState::Unknown)return false;
    Serial.printf("[GROUP] Importing %s/*.msg\n",dir);
    for(int n=0;n<INT_MAX;){
      progress();
      if(n%32==0)delay(1);
      char source[96];snprintf(source,sizeof(source),"%s/%d.msg",dir,n);
      state=am1store::messagePathState(source);
      if(state==am1store::PathState::Unknown){
        Serial.printf("[GROUP] Cannot inspect %s\n",source);
        return false;
      }
      if(state==am1store::PathState::Missing){
        if(!nextAfterGap(dir,n))return false;
        continue;
      }
      if(!readLegacy(source,work))Serial.printf("[GROUP] Skipping unreadable or damaged %s\n",source);
      else {
        work.message.contact=slot;
        if(!appendRecord(work,staging)){
          Serial.printf("[GROUP] Cannot import %s into %s\n",source,staging);
          return false;
        }
      }
      ++n;
    }
    return true;
  }
  bool migrate(GroupBook& book){
    File f=SD.open(staging,FILE_WRITE);
    if(!f)return false;
    f.close();
    slots=generation=0;active=-1;
    for(int slot=0;slot<book.count;++slot){
      auto e=book.get(slot);
      if(!e || !importGroup(e->groupId,slot)){
        Serial.printf("[GROUP] Import failed at slot %d (%s) in %s\n",slot,e?e->groupId:"unknown",staging);
        return false;
      }
    }
    if(!checkpoint()){
      Serial.printf("[GROUP] Could not verify %s and %s\n",checkpoints[0],checkpoints[1]);
      return false;
    }
    // Only an unpublished catalog from an interrupted import can be replaced.
    const auto prior=am1store::messagePathState(catalog);
    if(prior==am1store::PathState::Unknown ||
       (prior==am1store::PathState::Present && !SD.remove(catalog)) ||
       !SD.rename(staging,catalog) || !restore())return false;
    // Existence is the entire marker, so no partial payload can be published.
    f=SD.open(marker,FILE_WRITE);
    if(!f)return false;
    f.close();
    Serial.printf("[GROUP] Imported %u records into %s\n",unsigned(slots),catalog);
    return am1store::messagePathState(marker)==am1store::PathState::Present;
  }
public:
  Record work;
  bool begin(GroupBook& book,Storage& storage){
    this->storage=&storage;
    reportDamagedSlot=[](uint32_t slot){
      Serial.printf("[GROUP] Skipping damaged group-history.bin slot %u\n",unsigned(slot));
    };
    clearCache();
    const auto state=am1store::messagePathState(marker);
    ready=book.ready && (state==am1store::PathState::Present?restore():
                         state==am1store::PathState::Missing && migrate(book));
    if(!ready)Serial.printf("[GROUP] Cannot open %s or group checkpoints: %s\n",catalog,error);
    return ready;
  }
  bool append(Record& r,int group){
    r.message.contact=group;
    if(!ready || !GroupFormat::valid(r) || !appendRecord(r) || !checkpoint()){
      Serial.printf("[GROUP] Append failed for slot %d in %s: %s\n",group,catalog,error);
      return false;
    }
    return true;
  }
  bool readLegacy(const char* path,Record& out){
    auto& data=record;
    File f=SD.open(path,FILE_READ);
    if(!f || f.size()!=bytes || f.read(data,bytes)!=bytes ||
       memcmp(data,"GM01",4) || am1wav::u32(data+256)!=am1store::crc(data,256))return false;
    auto& m=out.message;
    m={};m.id=am1wav::u32(data+4);m.duration=am1wav::u32(data+8);
    m.eventTime=am1wav::u32(data+12);m.outgoing=data[16];m.listened=m.outgoing;
    memcpy(out.membership,data+17,37);memcpy(out.delivery,data+54,37);memcpy(out.label,data+91,97);
    if(data[16]>1 || !GroupFormat::valid(out))return false;
    GroupFormat::path(out,m.path);
    return true;
  }
  bool publishDraft(const char* path,const am1::Message& m,const char* membership){
    auto& data=record;
    memset(data,0,bytes);
    memcpy(data,"GM01",4);am1wav::put32(data+4,m.id);am1wav::put32(data+8,m.duration);
    am1wav::put32(data+12,m.eventTime);data[16]=m.outgoing;
    memcpy(data+17,membership,37);
    am1wav::put32(data+256,am1store::crc(data,256));
    const char* temp="/am1-box/group.tmp";
    File f=SD.open(temp,FILE_WRITE);
    bool ok=f && f.write(data,bytes)==bytes;
    f.flush();f.close();f=SD.open(temp,FILE_READ);
    ok=ok && f && f.size()==bytes && f.read(check,bytes)==bytes && !memcmp(data,check,bytes);
    f.close();
    if(!ok)return false;
    const auto state=am1store::messagePathState(path);
    if(state==am1store::PathState::Unknown)return false;
    if(state==am1store::PathState::Present && !SD.remove(path))return false;
    return SD.rename(temp,path);
  }
};
