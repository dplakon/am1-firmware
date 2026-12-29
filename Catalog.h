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
  if(SD.statFailurePath==path)return PathState::Unknown;
  return SD.exists(path) ? PathState::Present : PathState::Missing;
#endif
}

// Main-loop only. Codecs own payload validation, the catalog owns framing,
// verification, the committed prefix and the four decoded record slots.
template<class Format>
class Catalog {
public:
 using Record=typename Format::Record;
 static constexpr uint32_t recordBytes=Format::size;
 static constexpr const char* catalog=Format::history;
 static constexpr const char* marker=Format::marker;
 static constexpr auto checkpoints=Format::checkpoints;
 uint32_t slots=0,generation=0;
 int active=-1;
 bool ready=false;
 const char* error="";
 void (*reportDamagedSlot)(uint32_t)=nullptr;
 // The caller can install or change its watchdog hook after boot.
 LegacyStorage* storage=nullptr;
 void progress(){
  if(storage && storage->betweenCardRecords)storage->betweenCardRecords();
 }
 struct Cache {int slot=-1;Record message;};
 Cache cache[4];
 unsigned nextCache=0;
 Record* cachedSlot(int slot){
  for(auto& c:cache)if(c.slot==slot)return &c.message;
  return nullptr;
 }
 Record& remember(int slot,const Record& value){
  auto& c=cache[nextCache++%4];
  c.slot=slot;
  c.message=value;
  return c.message;
 }
 void clearCache(){for(auto& c:cache)c.slot=-1;}
 enum class RecordStatus { Valid, Damaged, Unavailable };
 bool reportedBadRecord=false;
 // Also used by the group GM01 codec and checkpoint writer, never concurrently.
 static_assert(Format::workspace>=recordBytes);
 uint8_t record[Format::workspace],check[Format::workspace];
 static bool decodeRecord(const uint8_t* data,Record& m){
  return am1wav::u32(data+recordBytes-4)==crc(data,recordBytes-4) && Format::decode(data,m);
 }
 RecordStatus raw(uint32_t slot,Record& m){
  progress();
  File f=SD.open(catalog,FILE_READ);
  if(!f || !f.seek(uint64_t(slot)*recordBytes))return readFailure();
  return readSlot(f,slot,m);
 }
 RecordStatus readFailure(){
  ready=false;error="History read failed";return RecordStatus::Unavailable;
 }
 RecordStatus readSlot(File& f,uint32_t slot,Record& m){
  if(f.read(record,recordBytes)!=recordBytes)return readFailure();
  if(decodeRecord(record,m))return RecordStatus::Valid;
  if(!reportedBadRecord && reportDamagedSlot){
    reportDamagedSlot(slot);
    reportedBadRecord=true;
  }
  return RecordStatus::Damaged;
 }
 // The local File owns the only scan handle and closes on every return.
 template<class Visit,class Damaged>
 bool scan(Record& m,Visit visit,Damaged damaged){
  if(!slots)return true;
  File f=SD.open(catalog,FILE_READ);
  if(!f){readFailure();return false;}
  for(uint32_t i=0;i<slots;++i){
   if(i%32==0)delay(1);
   progress();
   const auto status=readSlot(f,i,m);
   if(status==RecordStatus::Unavailable)return false;
   if(status==RecordStatus::Damaged)damaged(i);
   else if(!visit(int(i),m))return false;
  }
  return true;
 }
 // Skip only complete, invalid slots. A failed catalog read cannot establish
 // a safe append boundary and must still stop the operation.
 bool findReadableSlot(int& slot,int step,Record& m){
  for(;slot>=0 && slot<int(slots);slot+=step){
   if(slot%32==0)delay(1);
   const auto status=raw(slot,m);
   if(status!=RecordStatus::Damaged)return status==RecordStatus::Valid;
  }
  return false;
 }
 bool receipt(const char* path,const char* suffix,const char* value){
  char name[88];snprintf(name,sizeof(name),"%s.%s",path,suffix);
  if(!value)return messagePathState(name)==PathState::Present;
  return matchesReceipt(name,value);
 }
 bool scanReceipt(const char* path,const char* suffix,const char* value){
  char name[88];snprintf(name,sizeof(name),"%s.%s",path,suffix);
  const auto state=messagePathState(name);
  if(!value)return state==PathState::Present;
  // Unknown still gets the original exact read, including on stat errors.
  return state!=PathState::Missing && matchesReceipt(name,value);
 }
 bool matchesReceipt(const char* name,const char* value){
  char b[16];
  File f=SD.open(name,FILE_READ);size_t n=strlen(value);
  bool ok=f && f.size()==n && f.read(reinterpret_cast<uint8_t*>(b),n)==n && !memcmp(b,value,n);f.close();return ok;
 }
 bool putReceipt(const char* path,const char* suffix,const char* value){
  char name[88];snprintf(name,sizeof(name),"%s.%s",path,suffix);
  if(!value){
   auto state=messagePathState(name);
   if(state!=PathState::Missing)return state==PathState::Present;
  }else if(receipt(path,suffix,value))return true;
  File f=SD.open(name,FILE_WRITE);
  if(!f)return false;
  size_t n=value?strlen(value):0;
  bool ok=!n || f.write(reinterpret_cast<const uint8_t*>(value),n)==n;
  f.flush();f.close();
  return ok && receipt(path,suffix,value);
 }

 bool heardReceipt(const char* path){return receipt(path,"heard",Format::heard);}
 bool deletedReceipt(const char* path){return receipt(path,Format::removed,Format::deleted);}
 bool markHeardReceipt(const char* path){return putReceipt(path,"heard",Format::heard);}
 bool markDeleted(const char* path){return putReceipt(path,Format::removed,Format::deleted);}

 template<size_t N>
 size_t readCheckpoint(int which,uint8_t (&bytes)[N],uint32_t& length){
  File f=SD.open(checkpoints[which],FILE_READ);
  size_t n=f?f.size():0;
  bool ok=n>=16 && n<=N && f.read(bytes,n)==n;
  f.close();
  if(!ok || memcmp(bytes,Format::magic,8) || am1wav::u32(bytes+8)!=crc(bytes+12,n-12))return 0;
  length=am1wav::u32(bytes+12);
  return length<=INT_MAX && uint64_t(length)*recordBytes<=UINT32_MAX?n:0;
 }
 int newestCopy(const bool (&valid)[2],const uint32_t (&gens)[2]){
  return valid[1] && (!valid[0] || newer(gens[1],gens[0]))?1:0;
 }
 bool commit(uint8_t* bytes,uint8_t* verify,size_t n){
  memcpy(bytes,Format::magic,8);am1wav::put32(bytes+12,slots);am1wav::put32(bytes+8,am1store::crc(bytes+12,n-12));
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
 bool appendRecord(const Record& m,const char* path=catalog){
  if(uint64_t(slots+1)*recordBytes>UINT32_MAX){error="Index file full";return false;}
  Format::encode(record,m);
  am1wav::put32(record+recordBytes-4,crc(record,recordBytes-4));
  const uint32_t offset=slots*recordBytes;
  File f=SD.open(path,"r+");
  bool ok=f && f.seek(offset) && f.write(record,recordBytes)==recordBytes;
  f.flush();f.close();
  f=SD.open(path,FILE_READ);
  ok=ok && f && f.seek(offset) && f.read(check,recordBytes)==recordBytes && !memcmp(check,record,recordBytes);
  f.close();
  if(!ok){error="History save failed";return false;}
  ++slots;
  return true;
 }
};
}
