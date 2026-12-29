#pragma once
#include "Catalog.h"
#include "MessageIndex.h"

struct ContactFormat {
 using Record=am1::Message;
 static constexpr uint32_t size=80,workspace=size;
 static constexpr const char* history="/am1-box/history.bin";
 static constexpr const char* marker="/am1-box/card-store.ready";
 static constexpr const char* checkpoints[]={"/am1-box/card0.bin","/am1-box/card1.bin"};
 static constexpr const char* magic="AM1CARD1";
 static constexpr const char* heard="AM1-HEARD\n";
 static constexpr const char* removed="deleted";
 static constexpr const char* deleted="AM1-DELETED\n";
 static bool decode(const uint8_t* p,Record& m){return am1store::decodeMessage(p,m);}
 static void encode(uint8_t* p,const Record& m){am1store::encodeMessage(p,m);}
};

class Storage : public LegacyStorage, public am1::HistoryStore, private am1store::Catalog<ContactFormat> {
 friend class GroupHistory;
#ifndef ARDUINO_ARCH_ESP32
 friend struct IndexTest;
#endif
 struct DirectCardSummary {
  am1::Message message;
  uint16_t first=am1store::noSlot,display=am1store::noSlot;
 };
 static_assert(sizeof(DirectCardSummary)==96);
 am1store::HistoryIndexBudget budget;
 am1store::ActivePlaybackMessage playing;
 DirectCardSummary* cards()const{return static_cast<DirectCardSummary*>(budget.previews);}
 void prepareCards(bool deleting){
  if(!deleting)budget.rebuild(budget.direct,slots);
  if(!budget.indexed())return;
  constexpr unsigned n=am1::Experience::contactCapacity;
  if(!cards())budget.previews=budget.allocate(n*sizeof(DirectCardSummary));
  if(cards())new(cards()) DirectCardSummary[n];
 }
 using Index=am1store::Catalog<ContactFormat>;
 using Index::slots;
 using Index::active;
 using Index::generation;
 uint64_t freeBytes=0;
 int nextProbe=100,checkedId=-1;
 int total=0,newCount=0,received=0,newest=-1,maxId=99;
 int contactTotal[am1::Experience::contactCapacity]={},contactReceived[am1::Experience::contactCapacity]={},contactNew[am1::Experience::contactCapacity]={};
 int contactNewest[am1::Experience::contactCapacity];
 int contactTail[am1::Experience::contactCapacity],contactLatest[am1::Experience::contactCapacity];
 int filteredContact=-1,filteredRow=-1,filteredSlot=-1;
 am1::Experience meta;
 int cursorRow=-1,cursorSlot=-1;
 void resetRows(){cursorRow=cursorSlot=-1;filteredContact=filteredRow=filteredSlot=-1;}
 void invalidate(){clearCache();resetRows();}
 am1::Message* load(int slot,const am1::Message& rawMessage){
  if(auto hit=cachedSlot(slot))return hit;
  auto& message=remember(slot,rawMessage);
  message.listened|=heardReceipt(message.path);message.eventTime=readDate(message.path);return &message;
 }
 am1::Message* loadSlot(int slot){
  if(auto hit=cachedSlot(slot))return hit;
  am1::Message m;if(raw(slot,m)!=RecordStatus::Valid)return nullptr;return load(slot,m);
 }
 void indexMessage(am1::Message m,int slot,bool heard,bool link=true){
  if(!m.outgoing)m.listened=heard;
  // Only the legacy manifest could import multiple direct rows per WAV.
  // Keep its bounded prefix in the existing migration scratch space.
  if(slot<am1::Experience::legacyCapacity)recovered.messages[slot]=m;
  if(cards()){
   auto change=am1store::appendChange(contactTail[m.contact],m,!heard && !m.outgoing,contactNew[m.contact]);
   if(link)budget.direct.link(slot,change.entry);
   if(change.replacePreview){
    auto& card=cards()[m.contact];
    card.display=slot;
    card.first=heard?am1store::noSlot:slot;
    card.message=m;
   }
  }
  contactTail[m.contact]=slot;
  ++total;++contactTotal[m.contact];
  if(m.outgoing)return;
  contactLatest[m.contact]=slot;
  ++received;++contactReceived[m.contact];
  newest=std::max(newest,m.id);
  contactNewest[m.contact]=std::max(contactNewest[m.contact],m.id);
  if(!heard){++newCount;++contactNew[m.contact];}
 }
 void include(const am1::Message& m,int slot){
  bool heard=m.outgoing || m.listened || scanReceipt(m.path,"heard",ContactFormat::heard);
  indexMessage(m,slot,heard);
 }
 template<class Remove>
 bool scan(Remove remove,bool deleting){
  prepareCards(deleting);
  for(auto& old:recovered.messages)old.path[0]=0;
  std::fill(contactNewest,contactNewest+am1::Experience::contactCapacity,-1);
  std::fill(contactTail,contactTail+am1::Experience::contactCapacity,-1);std::fill(contactLatest,contactLatest+am1::Experience::contactCapacity,-1);
  std::fill(contactTotal,contactTotal+am1::Experience::contactCapacity,0);std::fill(contactReceived,contactReceived+am1::Experience::contactCapacity,0);std::fill(contactNew,contactNew+am1::Experience::contactCapacity,0);total=newCount=received=0;newest=-1;maxId=99;invalidate();
  am1::Message message;
  bool ok=Index::scan(message,[this,&remove,deleting](int slot,const am1::Message& m){
   maxId=std::max(maxId,m.id);
   if(deleting && cards()){
    // Recount from the retained rows while the catalog is open. Only
    // removed rows and their immediate neighbours need link changes.
    const auto& entry=budget.direct.at(slot);
    if(entry.hidden())return true;
    if(remove(m))budget.direct.unlink(slot);
    else indexMessage(m,slot,entry.flags & am1store::MessageIndexEntry::Heard,false);
   }else if(!scanReceipt(m.path,ContactFormat::removed,ContactFormat::deleted) && !remove(m))include(m,slot);
   return true;
  },[this,deleting](unsigned slot){if(deleting && cards())budget.direct.unlink(slot);});
  if(!ok)budget.fallback("direct_read");
  return ok;
 }
 bool scan(){return scan([](const am1::Message&){return false;},false);}
 bool readMeta(int which,am1::Experience& target,uint32_t& gen,uint32_t& length){
  const auto n=readCheckpoint(which,bytes,length);
  return n>=47 && am1store::decode(bytes+16,n-16,target,gen) && target.count==0;
 }
 bool checkpoint(){
  size_t n=am1store::encode(meta,generation+1,bytes+16);if(!n){error="Invalid saved state";return false;}n+=16;
  return commit(bytes,verify,n);
 }
 void metadata(const am1::Experience& d){meta=d;meta.history=nullptr;meta.frozen=false;meta.count=0;}
 void attach(am1::Experience& d){d.history=this;d.frozen=false;d.count=total;d.nextId=std::max(d.nextId,maxId+1);}
public:
 using Index::reportDamagedSlot;
 using Index::ready;
 using Index::error;
 static constexpr uint64_t reserveBytes=65536;
 static constexpr uint64_t recordingAdmissionBytes=am1audio::maxWavBytes+8192;
 // Idle checks are single-use. Consume the result before assigning the
 // name, even if creating the .part or finalizing the WAV later fails.
 void invalidateId(){checkedId=-1;}
 int unusedId(int start){
  const int cached=checkedId;
  invalidateId();
  if(cached>=start)return cached;
  return probeId(start);
 }
private:
 int probeId(int start){
  nextProbe=std::max(start,nextProbe);
  for(int n=0;n<4 && !idsExhausted();++n,++nextProbe){
   char path[64],temp[72];
   am1store::pathFor(nextProbe,path,sizeof(path));
   snprintf(temp,sizeof(temp),"%s.part",path);
   if(am1store::messagePathState(path)==am1store::PathState::Missing &&
      am1store::messagePathState(temp)==am1store::PathState::Missing){
    return nextProbe;
   }
  }
  return -1;
 }
public:
 bool idsExhausted() const{return nextProbe>=2000000000;}
 void prepareId(int start){
  if(checkedId<start && !idsExhausted())checkedId=probeId(start);
 }
 bool canFit(uint64_t payload) const{
  return freeBytes>=reserveBytes && payload<=freeBytes-reserveBytes;
 }
 // Refresh on mount, after transfers/deletes and at idle checkpoints.
 void space(am1::Experience& d){
  invalidateId(); // Reconcile out-of-band card changes along with free space.
  d.diskTotal=SD.totalBytes();
  const uint64_t used=SD.usedBytes();
  freeBytes=d.diskFree=d.diskTotal>used?d.diskTotal-used:0;
 }
 bool slowCards()const{return !budget.indexed();}
 bool begin(am1::Experience& d){
  budget.release();playing={};invalidate();
  freeBytes=0;nextProbe=100;checkedId=-1;
  Index::storage=this;
  ready=false;
  auto& scratch=recovered; // Import first, then reuse for checkpoint validation.
  const bool marked=SD.exists(marker);
  const bool hasRoot=SD.exists(checkpoints[0]) || SD.exists(checkpoints[1]);
  // Never open the live catalog for truncation. A marker alone cannot
  // distinguish first boot from damage to an already migrated card.
  const char* staging="/am1-box/history.tmp";
  // Publish only after both checkpoints verify. A staged catalog without
  // a published one means we can repeat the import from untouched state.
  if(!marked && !SD.exists(catalog) && (!hasRoot || SD.exists(staging))){
   // Import only the verified old manifest, never arbitrary orphan WAVs.
   if(!LegacyStorage::begin(scratch,false)){error=LegacyStorage::error;return false;}
   File f=SD.open(staging,FILE_WRITE);if(!f){error="History save failed";return false;}f.close();slots=0;
   for(int i=scratch.count-1;i>=0;i--){
    auto& m=scratch.messages[i];char name[88];snprintf(name,sizeof(name),"%s.deleted",m.path);
    // Old delete-intent receipts may exist for messages still in the old index.
    if(SD.exists(name) && !SD.remove(name)){error="Migration failed";return false;}
    if(!appendRecord(m,staging))return false;
   }
   metadata(scratch);active=-1;generation=0;if(!checkpoint())return false;
   if(!SD.rename(staging,catalog)){error="Migration failed";return false;}
  }
  if(!SD.exists(catalog)){error="History damaged";return false;}
  if(marked){
   File flag=SD.open(marker,FILE_READ);char check[10];bool ok=flag && flag.size()==10 && flag.read(reinterpret_cast<uint8_t*>(check),10)==10 && !memcmp(check,"AM1-CARD1\n",10);flag.close();
   if(!ok){error="History damaged";return false;}
  }
  uint32_t gens[2]={},lengths[2]={};bool valid[2]={readMeta(0,scratch,gens[0],lengths[0]),readMeta(1,scratch,gens[1],lengths[1])};
  if(!valid[0] && !valid[1]){error="History damaged";return false;}
  active=newestCopy(valid,gens);
  if(!readMeta(active,meta,generation,slots) || !scan())return false;
  if(!marked){
   const char* tmp="/am1-box/card-store.tmp";File f=SD.open(tmp,FILE_WRITE);
   const char* text="AM1-CARD1\n";bool ok=f && f.write(reinterpret_cast<const uint8_t*>(text),10)==10;f.flush();f.close();
   f=SD.open(tmp,FILE_READ);char check[10];ok=ok && f && f.size()==10 && f.read(reinterpret_cast<uint8_t*>(check),10)==10 && !memcmp(check,text,10);f.close();
   if(!ok || !SD.rename(tmp,marker)){error="Migration failed";return false;}
  }
  d=meta;attach(d);
  // A committed send can survive a power loss before draft clearing is saved.
  for(auto& draft:d.drafts)if(draft.state==am1::DraftReady && byId(draft.message.id))draft.state=am1::None;
  // A clean boot must not rotate two healthy checkpoints. Still repair a torn
  // pair or persist recovered metadata (next ID or a committed draft).
  const bool repair=!valid[0] || !valid[1] || gens[0]!=gens[1] || lengths[0]!=lengths[1];
  ready=true;
  if(!save(d,repair)){ready=false;return false;}
  space(d);prepareId(d.nextId);return true;
 }
 bool saveDiscardedDrafts(const am1::Experience& d){
  for(int i=0;i<d.contactCapacity;++i)
   if(meta.drafts[i].state==am1::DraftReady && d.drafts[i].state==am1::None)return save(d);
  return true;
 }
 bool save(const am1::Experience& d,bool force=false){
  if(!ready){error="SD state unavailable";return false;}
  // Only small preferences/draft metadata is saved; history lives in the catalog.
  bool changed=d.nextId!=meta.nextId || d.volumePercent!=meta.volumePercent;
  for(int i=0;i<d.contactCapacity;i++)changed|=d.drafts[i].state!=meta.drafts[i].state || d.drafts[i].message.id!=meta.drafts[i].message.id || strcmp(d.drafts[i].message.path,meta.drafts[i].message.path);
  if(!changed && !force)return true;
  metadata(d);return checkpoint();
 }
 int size()const override{return total;}
 int unreadCount()const override{return newCount;}
 int receivedCount()const override{return received;}
 int newestFor(int contact)const override{return contactNewest[contact];}
 int countFor(int contact) override{return contact>=0 && contact<am1::Experience::contactCapacity?contactTotal[contact]:0;}
 int receivedFor(int contact,bool unreadOnly=false) override{return contact>=0 && contact<am1::Experience::contactCapacity?(unreadOnly?contactNew[contact]:contactReceived[contact]):0;}
 am1::Message* atContact(int contact,int row) override{
  if(row<0 || row>=countFor(contact))return nullptr;if(contactTotal[contact]==total)return at(row);
  if(contact==filteredContact && row==filteredRow)return loadSlot(filteredSlot);
  int slot=contactTail[contact],ordinal=0,step=-1;
  if(contact==filteredContact && filteredRow>=0){
   if(row>filteredRow){slot=filteredSlot-1;ordinal=filteredRow+1;}
   else if(filteredRow-row<row){slot=filteredSlot+1;ordinal=filteredRow-1;step=1;}
  }
  am1::Message m;
  for(;findReadableSlot(slot,step,m);slot+=step){
   if(m.contact!=contact || wasDeleted(m.path))continue;
   if(ordinal==row){filteredContact=contact;filteredRow=row;filteredSlot=slot;return load(slot,m);}ordinal+=step<0?1:-1;
  }return nullptr;
 }
 am1::Message* at(int row) override{
  if(row<0 || row>=total)return nullptr;
  if(row==cursorRow){for(auto& c:cache)if(c.slot==cursorSlot)return &c.message;}
  int slot=int(slots)-1,ordinal=0,step=-1;
  if(cursorRow>=0 && row>cursorRow){slot=cursorSlot-1;ordinal=cursorRow+1;}
  else if(cursorRow>=0 && row<cursorRow && cursorRow-row<row){slot=cursorSlot+1;ordinal=cursorRow-1;step=1;}
  am1::Message m;
  for(;findReadableSlot(slot,step,m);slot+=step){
   if(wasDeleted(m.path))continue;
   if(ordinal==row){cursorRow=row;cursorSlot=slot;return load(slot,m);}ordinal+=step<0?1:-1;
  }return nullptr;
 }
 am1::Message* byId(int id) override{
  if(id>maxId || id<0)return nullptr;
  if(playing.matches(id,false))return &playing.message;
  for(auto& c:cache)if(c.slot>=0 && c.message.id==id)return &c.message;
  am1::Message m;
  for(int i=int(slots)-1;findReadableSlot(i,-1,m);i--){
   if(m.id==id && !wasDeleted(m.path))return load(i,m);
  }
  return nullptr;
 }
 am1::Message* byPath(const char* path) override{
  for(auto& c:cache)if(c.slot>=0 && !strcmp(c.message.path,path))return &c.message;
  am1::Message m;
  for(int i=int(slots)-1;findReadableSlot(i,-1,m);i--){
   if(!strcmp(m.path,path) && !wasDeleted(m.path))return load(i,m);
  }
  return nullptr;
 }
 am1::Message* latestReceived(bool unreadOnly=false,int contact=-1) override{
  if(contact>=am1::Experience::contactCapacity)return nullptr;
  if(contact>=0){
   if(!contactReceived[contact] || (unreadOnly && !contactNew[contact]))return nullptr;
   if(cards()){
    auto& card=cards()[contact];
    if(unreadOnly || card.display==contactLatest[contact])return &card.message;
   }
   if(!unreadOnly)return loadSlot(contactLatest[contact]);
  }
  if(newest<0 || (unreadOnly && !newCount))return nullptr;
  if(!unreadOnly)return byId(newest);
  // Slots are appended in receipt order, including during legacy migration.
  am1::Message m;
  for(int i=0;findReadableSlot(i,1,m);++i){
   if((contact<0 || m.contact==contact) && !m.outgoing && !m.listened &&
      !wasDeleted(m.path) && !heardReceipt(m.path))return load(i,m);
  }return nullptr;
 }
 bool add(const am1::Message& m) override{
  if(!ready || !am1store::validMessage(m)){error="Invalid message";return false;}
  if(auto existing=byId(m.id)){return !strcmp(existing->path,m.path) && existing->duration==m.duration && existing->contact==m.contact && existing->outgoing==m.outgoing;}
  if(!ready)return false;
  if(scanReceipt(m.path,ContactFormat::removed,ContactFormat::deleted))return !m.outgoing;
  if(!canFit(recordBytes+8192)){error="SD full";return false;}
  if(!appendRecord(m))return false; // The committed prefix is unchanged.
  meta.nextId=std::max(meta.nextId,m.id+1);
  if(!checkpoint()){recoverCommit();return false;}
  maxId=std::max(maxId,m.id);
  budget.reserve(budget.direct,slots);
  include(m,int(slots)-1);
  resetRows();return true;
 }
private:
 void recoverCommit(){
  // A verified first copy can survive a failed second write. Keep the
  // restart requirement and never acknowledge this append.
  uint32_t gens[2]{},lengths[2]{};
  bool valid[2]={readMeta(0,recovered,gens[0],lengths[0]),readMeta(1,recovered,gens[1],lengths[1])};
  if(!valid[0] && !valid[1]){budget.fallback("checkpoint");return;}
  slots=lengths[newestCopy(valid,gens)];
  scan();
 }
 int knownSlot(int id)const{
  if(playing.matches(id,false))return playing.slot;
  if(cards())for(int i=0;i<am1::Experience::contactCapacity;++i){
   const auto& card=cards()[i];
   if(card.display!=am1store::noSlot && card.message.id==id)return card.display;
  }
  for(auto& c:cache)if(c.slot>=0 && c.message.id==id)return c.slot;
  return -1;
 }
 void advance(int contact,int slot){
  auto& links=budget.direct;
  links.heard(slot);
  auto& card=cards()[contact];
  if(card.first!=slot)return;
  int next=links.nextEligible(slot,true);
  card.first=uint16_t(next);
  int display=next<0?contactLatest[contact]:next;
  if(display==slot){card.message.listened=true;return;}
  am1::Message m;
  if(raw(display,m)!=RecordStatus::Valid){scan();return;}
  card.display=display;card.message=m;card.message.listened=next<0;
 }
public:
 void rememberPlayback(int id)override{
  if(id<0){playing.slot=-1;return;}
  int slot=knownSlot(id);
  if(slot<0)return;
  auto m=cachedSlot(slot);
  if(!m && cards())m=&cards()[budget.direct.at(slot).conversation].message;
  if(m)playing={*m,slot};
 }
 bool heard(int id)override{
  auto m=byId(id);if(!m || m->listened)return bool(m);
  if(!markHeardReceipt(m->path)){
   error="Heard save failed";
   if(scan() && playing.matches(id,false))playing.message.listened=heardReceipt(m->path);
   return false;
  }
  int slot=knownSlot(id),contact=m->contact;
  m->listened=true;
  if(auto hit=cachedSlot(slot))hit->listened=true;
  for(auto& old:recovered.messages){
   if(old.id!=id && !strcmp(old.path,m->path))return scan();
  }
  if(m->outgoing){if(cards())budget.direct.heard(slot);}
  else{
   --newCount;--contactNew[contact];
   if(cards())advance(contact,slot);
  }
  return true;
 }
 bool wasDeleted(const char* path){return deletedReceipt(path);}
 bool eraseHistory(am1::Experience& d,bool all,int id,uint32_t now){
  if(!ready || d.recording() || d.sending){error="Delete unavailable";return false;}
  bool clean=true,changed=false;
  // Resolve the selected row before walking so an earlier legacy alias
  // is hidden by the same durable receipt. The UI already cached this row.
  char target[64]{};
  if(!all){
   auto selected=byId(id);if(!selected)return false;
   strcpy(target,selected->path);
  }
  bool failed=false;
  bool ok=scan([&](const am1::Message& m){
   if(failed || (!all && strcmp(target,m.path)))return false;
   if(!markDeleted(m.path)){
    error="Delete save failed";failed=true;clean=false;
    return wasDeleted(m.path);
   }
   changed=true;
   bool shared=false;
   for(auto& draft:d.drafts)if(draft.state!=am1::None && !strcmp(draft.message.path,m.path))shared=true;
   if(!shared && SD.exists(m.path) && !SD.remove(m.path)){error="Some files kept";clean=false;}
   delay(1);
   return true;
  },true);
  if(!ok || (failed && !scan())){ready=false;return false;}
  attach(d);d.stop();d.historyRow=std::max(0,std::min(d.historyRow,total-1));d.lightCount=d.unread();d.lightStart=now;space(d);
  if(clean)error="";return clean && changed;
 }
};
