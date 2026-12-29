#pragma once
#include "Experience.h"
#include <new>
#ifdef ARDUINO_ARCH_ESP32
#include <esp_heap_caps.h>
#endif

namespace am1store {
constexpr uint16_t noSlot=0xffff;
struct MessageIndexEntry {
  uint16_t older=noSlot,newer=noSlot;
  uint8_t conversation=0xff,flags=0;
  enum : uint8_t { Sent=1,Heard=2,Eligible=4,Shared=8 };
  bool hidden()const{return conversation==0xff;}
  bool eligible()const{return flags&Eligible;}
};
static_assert(sizeof(MessageIndexEntry)==6);

struct MessageIndexChange {
  MessageIndexEntry entry;
  bool replacePreview;
};
inline MessageIndexChange appendChange(int tail,const am1::Message& m,bool eligible,int pending){
  using Entry=MessageIndexEntry;
  uint8_t flags=(m.outgoing?Entry::Sent:0) | (m.listened?Entry::Heard:0) | (eligible?Entry::Eligible:0);
  return {{uint16_t(tail),noSlot,uint8_t(m.contact),flags},!m.outgoing && !pending};
}
struct ActivePlaybackMessage {
  am1::Message message;
  int slot=-1;
  char sender[97]{};
  bool group=false,eligible=false;
  bool matches(int id,bool grouped)const{return slot>=0 && group==grouped && message.id==id;}
};
static_assert(sizeof(ActivePlaybackMessage)==196);

enum class HistoryIndexState { Indexed,Fallback };
#if defined(ARDUINO_ADAFRUIT_FEATHER_ESP32S3_NOPSRAM)
constexpr unsigned indexLimit=2048;
#else
constexpr unsigned indexLimit=16384;
#endif
struct MessageIndex {
  static constexpr unsigned blockSize=128;
  MessageIndexEntry* blocks[indexLimit/blockSize]{};
  unsigned count=0;
  void release(){
    for(auto& block:blocks){free(block);block=nullptr;}
    count=0;
  }
  MessageIndexEntry& at(unsigned i)const{return blocks[i/blockSize][i%blockSize];}
  void link(unsigned slot,MessageIndexEntry entry){
    at(slot)=entry;
    if(entry.older!=noSlot)at(entry.older).newer=slot;
  }
  // Before the links are published, borrow both link fields for a chain
  // of path fingerprints. A collision only requests a receipt recheck.
  void stage(unsigned slot,MessageIndexEntry entry,uint16_t head,uint16_t fingerprint){
    for(auto i=head;i!=noSlot;i=at(i).older){
      if(at(i).newer!=fingerprint)continue;
      at(i).flags|=MessageIndexEntry::Shared;
      entry.flags|=MessageIndexEntry::Shared;
      break;
    }
    entry.older=head;entry.newer=fingerprint;
    at(slot)=entry;
  }
  template<class Tail>
  void finishLinks(Tail tail){
    for(unsigned i=0;i<count;++i){
      auto& entry=at(i);
      if(entry.hidden())continue;
      auto& previous=tail(entry.conversation);
      entry.older=uint16_t(previous);entry.newer=noSlot;
      if(previous>=0)at(previous).newer=i;
      previous=i;
    }
  }
  void unlink(unsigned slot){
    auto& entry=at(slot);
    if(entry.older!=noSlot)at(entry.older).newer=entry.newer;
    if(entry.newer!=noSlot)at(entry.newer).older=entry.older;
    entry={};
  }
  int nextEligible(int slot,bool forward)const{
    while(slot>=0 && slot!=noSlot){
      const auto& e=at(slot);
      if(e.eligible())return slot;
      slot=forward?e.newer:e.older;
    }
    return -1;
  }
  void heard(int slot){
    auto& e=at(slot);
    e.flags=(e.flags | MessageIndexEntry::Heard) & ~MessageIndexEntry::Eligible;
  }
};

// The two catalogs share one lifetime. No storage or directory calls here.
struct HistoryIndexBudget {
  MessageIndex direct,group;
  void* previews=nullptr;
  HistoryIndexState state=HistoryIndexState::Indexed;
#ifndef ARDUINO_ARCH_ESP32
  unsigned freeBytes=UINT32_MAX,warnings=0;
  int allocationsLeft=-1;
#endif
  HistoryIndexBudget()=default;
  HistoryIndexBudget(const HistoryIndexBudget&)=delete;
  ~HistoryIndexBudget(){release();}
  void release(){
    direct.release();group.release();
    free(previews);previews=nullptr;
  }
  bool indexed()const{return state==HistoryIndexState::Indexed;}
  unsigned available()const{
#ifdef ARDUINO_ARCH_ESP32
    return heap_caps_get_free_size(MALLOC_CAP_8BIT | (indexLimit==2048?MALLOC_CAP_INTERNAL:MALLOC_CAP_SPIRAM));
#else
    return freeBytes;
#endif
  }
  void fallback(const char* reason){
    if(!indexed())return;
    state=HistoryIndexState::Fallback;
    const char* format="[INDEX] warning state=fallback reason=%s direct_slots=%u group_slots=%u free_bytes=%u\n";
#ifdef ARDUINO_ARCH_ESP32
    Serial.printf(format,reason,direct.count,group.count,available());
#else
    ++warnings;
    printf(format,reason,direct.count,group.count,available());
#endif
    release();
  }
  void* allocate(size_t bytes){
    if(indexLimit==2048 && available()<40960+bytes+16){fallback("low_memory");return nullptr;}
#ifdef ARDUINO_ARCH_ESP32
    void* p=heap_caps_malloc(bytes,MALLOC_CAP_8BIT | (indexLimit==2048?MALLOC_CAP_INTERNAL:MALLOC_CAP_SPIRAM));
#else
    void* p=allocationsLeft==0?nullptr:malloc(bytes);
    if(allocationsLeft>0)--allocationsLeft;
#endif
    if(!p)fallback("allocation");
    else if(indexLimit==2048 && available()<40960){
      free(p);fallback("low_memory");return nullptr;
    }
    return p;
  }
  void reserve(MessageIndex& catalog,unsigned slots){
    if(!indexed())return;
    catalog.count=slots;
    if(direct.count+group.count>indexLimit){fallback("capacity");return;}
    for(unsigned i=0;i<slots;i+=MessageIndex::blockSize){
      auto& block=catalog.blocks[i/MessageIndex::blockSize];
      if(block)continue;
      auto memory=allocate(sizeof(MessageIndexEntry)*MessageIndex::blockSize);
      if(!memory)return;
      block=new(memory) MessageIndexEntry[MessageIndex::blockSize];
    }
  }
  void rebuild(MessageIndex& catalog,unsigned slots){
    reserve(catalog,slots);
    if(indexed())for(unsigned i=0;i<slots;++i)catalog.at(i)={};
  }
};
#ifdef ARDUINO_ARCH_ESP32
static_assert(sizeof(MessageIndex::blocks)==(indexLimit==2048?64:512));
static_assert(sizeof(HistoryIndexBudget)==2*sizeof(MessageIndex::blocks)+16);
#endif
}
