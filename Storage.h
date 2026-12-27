#pragma once
#include "LegacyStorage.h"
#include <limits.h>
#ifdef ARDUINO_ARCH_ESP32
#include <cerrno>
#include <sys/stat.h>
#endif

namespace am1store {
enum class PathState { Missing, Present, Unknown };

// ESP32 SD.exists() opens the file. An occupied but unreadable slot must
// never look like the end of history or a free destination for a rename.
inline PathState messagePathState(const char* path) {
#ifdef ARDUINO_ARCH_ESP32
  const char* mount=SD.mountpoint();
  if(!mount)return PathState::Unknown;
  char full[112];
  int n=snprintf(full,sizeof(full),"%s%s",mount,path);
  if(n<0 || size_t(n)>=sizeof(full))return PathState::Unknown;
  struct stat entry;
  if(stat(full,&entry)==0)return PathState::Present;
  return errno==ENOENT ? PathState::Missing : PathState::Unknown;
#else
  return SD.exists(path) ? PathState::Present : PathState::Missing;
#endif
}
}

// Card-backed, append-only catalog. Two verified checkpoints commit its length;
// an interrupted append beyond that length is ignored and overwritten on retry.
// Message data stays immutable. Small durable receipts track heard/deleted state.
class Storage : public LegacyStorage, public am1::HistoryStore {
 static constexpr uint32_t recordBytes=80;
 static constexpr const char* catalog="/am1-box/history.bin";
 static constexpr const char* marker="/am1-box/card-store.ready";
 const char* checkpoints[2]={"/am1-box/card0.bin","/am1-box/card1.bin"};
 uint32_t slots=0,generation=0;int active=-1,total=0,newCount=0,received=0,newest=-1,maxId=99;
 int contactTotal[am1::Experience::contactCapacity]={},contactReceived[am1::Experience::contactCapacity]={},contactNew[am1::Experience::contactCapacity]={};
 int contactNewest[am1::Experience::contactCapacity];
 int contactTail[am1::Experience::contactCapacity],contactLatest[am1::Experience::contactCapacity];
 int filteredContact=-1,filteredRow=-1,filteredSlot=-1;
 am1::Experience meta;
 struct Cache {int slot=-1;am1::Message message;};Cache cache[4];int nextCache=0,cursorRow=-1,cursorSlot=-1;
 enum class RecordStatus { Valid, Damaged, Unavailable };
 bool reportedBadRecord=false;
 static bool decodeRecord(const uint8_t (&record)[recordBytes],am1::Message& m){
  const uint8_t* p=record;
  return am1wav::u32(record+76)==am1store::crc(record,76) && am1store::decodeMessage(p,m);
 }
 RecordStatus raw(uint32_t slot,am1::Message& m){
  if(betweenCardRecords)betweenCardRecords();
  File f=SD.open(catalog,FILE_READ);uint8_t record[recordBytes];
  bool ok=f && f.seek(uint64_t(slot)*recordBytes) && f.read(record,sizeof(record))==sizeof(record);f.close();
  if(!ok){ready=false;error="History read failed";return RecordStatus::Unavailable;}
  if(decodeRecord(record,m))return RecordStatus::Valid;
  if(!reportedBadRecord && reportDamagedSlot){
    reportDamagedSlot(slot);
    reportedBadRecord=true;
  }
  return RecordStatus::Damaged;
 }
 // Skip only complete, invalid slots. A failed catalog read cannot establish
 // a safe append boundary and must still stop the operation.
 bool findReadableSlot(int& slot,int step,am1::Message& m){
  for(;slot>=0 && slot<int(slots);slot+=step){
   if(slot%32==0)delay(1);
   const auto status=raw(slot,m);
   if(status!=RecordStatus::Damaged)return status==RecordStatus::Valid;
  }
  return false;
 }
 bool receipt(const char* path,const char* suffix,const char* value){
  char name[88],b[16];snprintf(name,sizeof(name),"%s.%s",path,suffix);File f=SD.open(name,FILE_READ);size_t n=strlen(value);
  bool ok=f && f.size()==n && f.read(reinterpret_cast<uint8_t*>(b),n)==n && !memcmp(b,value,n);f.close();return ok;
 }
 bool putReceipt(const char* path,const char* suffix,const char* value){
  if(receipt(path,suffix,value))return true;
  char name[88];snprintf(name,sizeof(name),"%s.%s",path,suffix);File f=SD.open(name,FILE_WRITE);if(!f)return false;
  size_t n=strlen(value);bool ok=f.write(reinterpret_cast<const uint8_t*>(value),n)==n;f.flush();f.close();return ok && receipt(path,suffix,value);
 }
 void invalidate(){for(auto& c:cache)c.slot=-1;cursorRow=cursorSlot=-1;filteredContact=filteredRow=filteredSlot=-1;}
 am1::Message* load(int slot,const am1::Message& rawMessage){
  for(auto& c:cache)if(c.slot==slot)return &c.message;
  auto& c=cache[nextCache++%4];c.slot=slot;c.message=rawMessage;
  c.message.listened|=receipt(c.message.path,"heard","AM1-HEARD\n");c.message.eventTime=readDate(c.message.path);return &c.message;
 }
 am1::Message* loadSlot(int slot){
  for(auto& c:cache)if(c.slot==slot)return &c.message;
  am1::Message m;if(raw(slot,m)!=RecordStatus::Valid)return nullptr;return load(slot,m);
 }
 void indexMessage(const am1::Message& m,int slot,bool heard){
  contactTail[m.contact]=slot;
  ++total;++contactTotal[m.contact];
  if(m.outgoing)return;
  contactLatest[m.contact]=slot;
  ++received;++contactReceived[m.contact];
  newest=std::max(newest,m.id);
  contactNewest[m.contact]=std::max(contactNewest[m.contact],m.id);
  if(!heard){++newCount;++contactNew[m.contact];}
 }
 bool scan(){
  std::fill(contactNewest,contactNewest+am1::Experience::contactCapacity,-1);
  std::fill(contactTail,contactTail+am1::Experience::contactCapacity,-1);std::fill(contactLatest,contactLatest+am1::Experience::contactCapacity,-1);
  std::fill(contactTotal,contactTotal+am1::Experience::contactCapacity,0);std::fill(contactReceived,contactReceived+am1::Experience::contactCapacity,0);std::fill(contactNew,contactNew+am1::Experience::contactCapacity,0);total=newCount=received=0;newest=-1;maxId=99;invalidate();
  for(uint32_t i=0;i<slots;i++){
   if(i%32==0)delay(1);
   am1::Message m;
   const auto status=raw(i,m);
   if(status==RecordStatus::Unavailable)return false;
   if(status==RecordStatus::Damaged)continue;
   maxId=std::max(maxId,m.id);
   if(!wasDeleted(m.path)){
    const bool heard=m.outgoing || m.listened || receipt(m.path,"heard","AM1-HEARD\n");
    indexMessage(m,int(i),heard);
   }
  }
  return true;
 }
 bool readMeta(int which,am1::Experience& target,uint32_t& gen,uint32_t& length){
  File f=SD.open(checkpoints[which],FILE_READ);size_t n=f?f.size():0;
  bool ok=n>=47 && n<=sizeof(bytes) && f.read(bytes,n)==n;f.close();
  if(!ok || memcmp(bytes,"AM1CARD1",8) || am1wav::u32(bytes+8)!=am1store::crc(bytes+12,n-12))return false;
  length=am1wav::u32(bytes+12);if(length>INT_MAX || uint64_t(length)*recordBytes>UINT32_MAX)return false;
  return am1store::decode(bytes+16,n-16,target,gen) && target.count==0;
 }
 bool checkpoint(){
  size_t n=am1store::encode(meta,generation+1,bytes+16);if(!n){error="Invalid saved state";return false;}n+=16;
  memcpy(bytes,"AM1CARD1",8);am1wav::put32(bytes+12,slots);am1wav::put32(bytes+8,am1store::crc(bytes+12,n-12));
  // Both checkpoints contain the same committed catalog length before success.
  for(int pass=0;pass<2;pass++){
   int target=active==0?1:0;File f=SD.open(checkpoints[target],FILE_WRITE);
   bool ok=f && f.write(bytes,n)==n;f.flush();f.close();
   f=SD.open(checkpoints[target],FILE_READ);ok=ok && f && f.size()==n && f.read(verify,n)==n && !memcmp(bytes,verify,n);f.close();
   if(!ok){ready=false;error="Restart for storage";return false;}
   active=target;
  }
  ++generation;error="";return true;
 }
 void metadata(const am1::Experience& d){meta=d;meta.history=nullptr;meta.frozen=false;meta.count=0;}
 bool appendRecord(const am1::Message& m,const char* path=catalog){
  if(uint64_t(slots+1)*recordBytes>UINT32_MAX){error="Index file full";return false;}
  uint8_t record[recordBytes],check[recordBytes];uint8_t* p=record;am1store::encodeMessage(p,m);am1wav::put32(p,am1store::crc(record,76));
  File f=SD.open(path,"r+");bool ok=f && f.seek(uint64_t(slots)*recordBytes) && f.write(record,sizeof(record))==sizeof(record);f.flush();f.close();
  f=SD.open(path,FILE_READ);ok=ok && f && f.seek(uint64_t(slots)*recordBytes) && f.read(check,sizeof(check))==sizeof(check) && !memcmp(check,record,sizeof(record));f.close();
  if(!ok){error="History save failed";return false;}++slots;return true;
 }
 void attach(am1::Experience& d){d.history=this;d.frozen=false;d.count=total;d.nextId=std::max(d.nextId,maxId+1);}
public:
 void (*reportDamagedSlot)(uint32_t)=nullptr;
 bool ready=false;const char* error="";
 static constexpr uint64_t reserveBytes=65536;
 static constexpr uint64_t recordingAdmissionBytes=am1audio::maxWavBytes+8192;
 bool canFit(uint64_t payload){uint64_t capacity=SD.totalBytes(),used=SD.usedBytes();return capacity>used && payload<=capacity-used && capacity-used-payload>=reserveBytes;}
 void space(am1::Experience& d){d.diskTotal=SD.totalBytes();uint64_t used=SD.usedBytes();d.diskFree=d.diskTotal>used?d.diskTotal-used:0;}
 bool begin(am1::Experience& d){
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
  active=valid[1] && (!valid[0] || am1store::newer(gens[1],gens[0]))?1:0;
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
  space(d);return true;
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
   if(!unreadOnly)return loadSlot(contactLatest[contact]);
  }
  if(newest<0 || (unreadOnly && !newCount))return nullptr;
  if(!unreadOnly)return byId(newest);
  // Slots are appended in receipt order, including during legacy migration.
  am1::Message m;
  for(int i=0;findReadableSlot(i,1,m);++i){
   if((contact<0 || m.contact==contact) && !m.outgoing && !m.listened &&
      !wasDeleted(m.path) && !receipt(m.path,"heard","AM1-HEARD\n"))return load(i,m);
  }return nullptr;
 }
 bool add(const am1::Message& m) override{
  if(!ready || !am1store::validMessage(m)){error="Invalid message";return false;}
  if(auto existing=byId(m.id)){return !strcmp(existing->path,m.path) && existing->duration==m.duration && existing->contact==m.contact && existing->outgoing==m.outgoing;}
  if(!ready)return false;
  if(!canFit(recordBytes+8192)){error="SD full";return false;}
  if(!appendRecord(m))return false;
  meta.nextId=std::max(meta.nextId,m.id+1);
  if(!checkpoint())return false; // No caller acknowledges a failed commit.
  maxId=std::max(maxId,m.id);
  indexMessage(m,int(slots)-1,m.listened);
  invalidate();return true;
 }
 bool heard(int id) override{
  auto m=byId(id);if(!m || m->listened)return bool(m);
  if(!putReceipt(m->path,"heard","AM1-HEARD\n")){error="Heard save failed";return false;}
  m->listened=true;if(!m->outgoing){--newCount;--contactNew[m->contact];}return true;
 }
 bool wasDeleted(const char* path){return receipt(path,"deleted","AM1-DELETED\n");}
 bool eraseHistory(am1::Experience& d,bool all,int id,uint32_t now){
  if(!ready || d.recording() || d.sending){error="Delete unavailable";return false;}
  bool clean=true,changed=false;
  for(uint32_t i=0;i<slots;i++){
   am1::Message m;if(raw(i,m)!=RecordStatus::Valid){clean=false;break;}
   if((!all && m.id!=id) || wasDeleted(m.path))continue;
   if(!putReceipt(m.path,"deleted","AM1-DELETED\n")){error="Delete save failed";clean=false;break;}
   changed=true;
   // Tombstone is durable before audio removal; retries can never resurrect it.
   bool shared=false;for(auto& draft:d.drafts)if(draft.state!=am1::None && !strcmp(draft.message.path,m.path))shared=true;
   if(!shared && SD.exists(m.path) && !SD.remove(m.path)){error="Some files kept";clean=false;}
   delay(1);
  }
  if(!scan()){ready=false;return false;}attach(d);d.stop();d.historyRow=std::max(0,std::min(d.historyRow,total-1));d.lightCount=d.unread();d.lightStart=now;space(d);
  if(clean)error="";return clean && changed;
 }
};
