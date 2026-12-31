#include "../../Storage.h"
#include "../../ArchiveBinding.h"
#include <cassert>
#include <iostream>
void append(am1::Experience& d,int id,bool outgoing=false){
 am1::Message m={id,0,1000,false,true,0,outgoing};
 if(outgoing)am1store::pathFor(id,m.path,sizeof(m.path));else{snprintf(m.path,sizeof(m.path),"/am1-box/m-%048x.wav",id);}
 d.nextId=id+1;assert(d.append(m));
}
// Byte-for-byte output of the same append on ebb360c.
void directGolden(){
 Storage storage;am1::Experience home;assert(storage.begin(home));
 am1::Message m={100,0,500,false,true,0,false};
 snprintf(m.path,sizeof(m.path),"/am1-box/m-%048x.wav",m.id);
 assert(home.append(m));
 auto hex=[](const char* path){
   std::string value;
   for(auto byte:SD.files.at(path)->bytes){
     char pair[3];snprintf(pair,sizeof(pair),"%02x",byte);value+=pair;
   }
   return value;
 };
 assert(hex("/am1-box/history.bin")=="64000000f4010000000000002f616d312d626f782f6d2d3030303030303030303030303030303030303030303030303030303030303030303030303030303030303030303036342e77617600a0644b31");
 for(auto checkpoint:{"/am1-box/card0.bin","/am1-box/card1.bin"})
   assert(hex(checkpoint)=="414d314341524431591a4c4801000000414d314e45543032020000002e0000008f7840d7007c5c3e65000000320000000000000000000000000000000000");
 SD.files.clear();
}
void recordAdmission(){
 Storage card;am1::Experience home;assert(card.begin(home));
 const auto payload=Storage::recordingAdmissionBytes;
 SD.capacity=SD.usedBytes()+Storage::reserveBytes+payload;
 card.space(home);
 const unsigned reads=SD.spaceReads;
 for(int i=0;i<100;++i)assert(card.canFit(payload) && !card.canFit(payload+1));
 assert(SD.spaceReads==reads);
 char path[64];
 for(int id=100;id<112;++id){
  am1store::pathFor(id,path,sizeof(path));
  if(id%2)strcat(path,".part");
  File file=SD.open(path,FILE_WRITE);uint8_t sample=1;
  assert(file.write(&sample,1)==1);file.close();
 }
 card.space(home);assert(!card.canFit(payload));
 const auto before=readOperations;
 assert(card.unusedId(100)<0 && readOperations-before<=8 && !card.idsExhausted());
 assert(card.unusedId(100)<0 && card.unusedId(100)<0 && card.unusedId(100)==112);
 assert(card.unusedId(2000000000)<0 && card.idsExhausted());
 for(int id=100;id<112;++id){
  am1store::pathFor(id,path,sizeof(path));
  if(id%2)strcat(path,".part");
  assert(SD.remove(path));
 }
 card.space(home);assert(card.canFit(payload));
 SD.capacity=1;card.space(home);assert(!card.canFit(0));
 SD.capacity=64*1024*1024;SD.files.clear();
}
void singleUseId(){
 Storage card;
 card.prepareId(200);
 const auto reads=readOperations;
 assert(card.unusedId(199)==200 && readOperations==reads);
 const char* part="/am1-box/rec-00000200.wav.part";
 const char* wav="/am1-box/rec-00000200.wav";
 File file=SD.open(part,FILE_WRITE);file.close();
 SD.unreadablePath=part;
 assert(!SD.open(part,FILE_READ) && card.unusedId(200)==201);
 card.prepareId(201);
 assert(SD.rename(part,wav));
 am1::Experience home;card.space(home); // Transfer completion reconciles the cache.
 const auto afterRename=readOperations;
 assert(card.unusedId(201)==201 && readOperations==afterRename+2);
 SD.unreadablePath=wav;
 Storage reopened;
 assert(!SD.open(wav,FILE_READ) && reopened.unusedId(200)==201);
 SD.unreadablePath.clear();SD.files.clear();
}
void scanReceipts(){
 Storage card;am1::Experience home;assert(card.begin(home));
 for(int i=100;i<=105;++i)append(home,i);
 auto path=[&](int id){return std::string(card.byId(id)->path);};
 auto put=[](const std::string& name,const char* value){
  auto f=SD.open(name.c_str(),FILE_WRITE);
  assert(f.write(reinterpret_cast<const uint8_t*>(value),strlen(value))==strlen(value));
 };
 const auto missing=path(100),heard=path(101)+".heard",deleted=path(102)+".deleted";
 const auto wrong=path(103),unreadable=path(104)+".deleted";
 put(heard,ContactFormat::heard);
 put(deleted,ContactFormat::deleted);
 put(wrong+".heard","AM1-HEARX\n");
 put(wrong+".deleted","AM1-DELETEX\n");
 put(unreadable,ContactFormat::deleted);
 SD.unreadablePath=unreadable;
 SD.statFailurePath=heard; // Unknown, but the exact contents can still be read.
 const auto history=ContactFormat::history;
 SD.files.at(history)->bytes[5*ContactFormat::size]^=1;
 SD.opens.clear();
 const auto writes=writeOperations;
 Storage reboot;assert(reboot.begin(home));
 assert(reboot.size()==4 && reboot.unreadCount()==3 && writes==writeOperations);
 assert(SD.opens[history]==1 && SD.files.at(history).use_count()==1);
 assert(!SD.opens.count(missing+".heard") && !SD.opens.count(missing+".deleted"));
 assert(SD.opens[heard]==1 && SD.opens[deleted]==1 && SD.opens[unreadable]==1);
 assert(reboot.at(0)->id==104 && !reboot.byId(103)->listened);
 assert(!reboot.byId(102) && reboot.byId(101)->listened && !reboot.byId(100)->listened);
 assert(SD.opens[history]>1 && SD.files.at(history).use_count()==1);
 SD.statFailurePath=unreadable;
 assert(reboot.begin(home) && reboot.size()==4 && reboot.unreadCount()==3);
 SD.statFailurePath.clear();
 SD.unreadablePath=history;
 assert(!reboot.begin(home) && !reboot.ready && !strcmp(reboot.error,"History read failed"));
 SD.unreadablePath.clear();
 SD.files.at(history)->bytes.pop_back();
 SD.opens.clear();
 assert(!reboot.begin(home) && !reboot.ready && !strcmp(reboot.error,"History read failed"));
 assert(SD.opens[history]==1 && SD.files.at(history).use_count()==1);
 SD.files.clear();
}
void emptyFileTransfers(){
 File file(std::make_shared<FakeFileData>(),true);
 uint8_t byte=42;
 assert(file.read(&byte,1)==0 && byte==42);
 assert(file.write(nullptr,0)==0);
 writeBudget=0;
 assert(file.write(&byte,1)==0 && file.size()==0);
 writeBudget=-1;
 assert(file.write(&byte,1)==1 && file.size()==1);
 assert(file.seek(0));
 byte=0;
 assert(file.read(&byte,1)==1 && byte==42);
}
int main(){
 emptyFileTransfers();
 scanReceipts();
 singleUseId();
 recordAdmission();
 directGolden();
 const char* box="11111111-1111-4111-8111-111111111111";
 const char* epoch="22222222-2222-4222-8222-222222222222";
 auto openArchive=[](const char* box,const char* epoch){
   return am1::openArchive(box,epoch,[]{ return !SD.exists("/am1-box"); });
 };
 using am1::ArchiveAccess;
 writeBudget=5;
 assert(openArchive(box,epoch)==ArchiveAccess::Locked && !SD.exists("/am1-owner.bin"));
 writeBudget=-1;
 SD.failRename=true;
 assert(openArchive(box,epoch)==ArchiveAccess::Locked);
 SD.failRename=false;
 assert(openArchive(epoch,box)==ArchiveAccess::Locked); // A complete foreign staging file is evidence.
 assert(openArchive(box,epoch)==ArchiveAccess::Ready);
 assert(SD.rename("/am1-owner.bin","/am1-revoked.bin"));
 assert(openArchive(box,epoch)==ArchiveAccess::Locked);
 assert(SD.rename("/am1-revoked.bin","/am1-owner.bin"));
 SD.files.at("/am1-owner.bin")->bytes[3]^=1;
 assert(openArchive(box,epoch)==ArchiveAccess::Locked);
 SD.files.clear();
 // Migration retains old audio/index, current draft, volume, listened flags and dates.
 am1::Experience old;old.reset(0,am1::Ready,0);LegacyStorage legacy;assert(legacy.begin(old));
 for(int id=100;id<124;id++)append(old,id);
 old.volumePercent=75;old.record(0);char draft[64];am1store::pathFor(old.draft()->message.id,draft,sizeof(draft));assert(old.finishRecording(1000,draft,1000));assert(legacy.save(old));
 auto original0=SD.files["/am1-box/state0.bin"]->bytes,original1=SD.files["/am1-box/state1.bin"]->bytes;
 assert(openArchive(box,epoch)==ArchiveAccess::Legacy && !SD.exists("/am1-owner.bin"));
 Storage interrupted;am1::Experience partial;writeBudget=0;assert(!interrupted.begin(partial) && !SD.exists("/am1-box/card-store.ready"));writeBudget=-1;
 // Power loss inside the first checkpoint must leave a retryable import.
 writeBudget=24*80+5;
 Storage tornRoot;assert(!tornRoot.begin(partial));writeBudget=-1;
 assert(!SD.exists("/am1-box/history.bin"));
 Storage store;am1::Experience d;assert(store.begin(d));assert(d.count==24 && d.volumePercent==75 && d.draft()->state==am1::DraftReady);
 assert(SD.files["/am1-box/state0.bin"]->bytes==original0 && SD.files["/am1-box/state1.bin"]->bytes==original1);
 for(int id=125;id<2125;id++)append(d,id);
 assert(d.count==2024 && d.unread()==2024);assert(store.save(d));
 // Sequential paging both ways, including the old/new boundary, with four cached records.
 for(int row=0;row<d.count;row++){auto m=d.historyAt(0,row);assert(m);assert(m->id==(row<2000?2124-row:123-(row-2000)));}
 for(int row=d.count-1;row>=0;row--){auto m=d.historyAt(0,row);assert(m && m->id==(row<2000?2124-row:123-(row-2000)));}
 writeBudget=2;assert(!store.heard(2124) && d.unread()==2024);writeBudget=-1;
 assert(store.heard(2124));assert(d.unread()==2023);
 // A missing marker must not replay the stale 24-message legacy index.
 const auto catalog=SD.files["/am1-box/history.bin"]->bytes;
 assert(SD.remove("/am1-box/card-store.ready"));
 Storage reboot;am1::Experience r;assert(reboot.begin(r));assert(r.count==2024 && r.unread()==2023 && r.historyAt(0,0)->listened);
 assert(SD.exists("/am1-box/card-store.ready") && SD.files["/am1-box/history.bin"]->bytes==catalog);
 assert(r.draft()->state==am1::DraftReady && r.volumePercent==75);
 static_assert(sizeof(Storage)<20000 && sizeof(am1::Experience)<5000,
               "Keep duplicate manifest buffers out of the Wi-Fi heap budget");
 // Physical capacity, not history count, is the admission limit.
 SD.capacity=SD.usedBytes()+Storage::reserveBytes+100;reboot.space(r);assert(!reboot.canFit(1000));
 am1::Message extra={r.nextId++,0,1000,true,true,0,true};am1store::pathFor(extra.id,extra.path,sizeof(extra.path));assert(!r.append(extra) && r.count==2024);
 SD.capacity=64*1024*1024;reboot.space(r);assert(r.append(extra));assert(r.count==2025);
 // A torn catalog record is outside the committed length and can be overwritten.
 extra.id=r.nextId++;am1store::pathFor(extra.id,extra.path,sizeof(extra.path));writeBudget=20;assert(!r.append(extra));writeBudget=-1;
 Storage afterTorn;am1::Experience t;assert(afterTorn.begin(t) && t.count==2025);assert(t.append(extra));
 // One corrupted checkpoint still recovers the complete committed catalog.
 SD.files["/am1-box/card0.bin"]->bytes[8]^=1;
 Storage fallback;am1::Experience f;assert(fallback.begin(f) && f.count==2026);
 // Duplicate delivery after a lost ACK doesn't add another row, including after reboot.
 auto known=*f.historyAt(0,0);int before=f.count;assert(f.append(known) && f.count==before);assert(fallback.byPath(known.path));
 // Freeze a frame: rendering must not consult the card or change while messages arrive.
 f.view=am1::History;f.historyRow=0;auto frozen=f;frozen.freeze();int displayed=frozen.historyAt(0,0)->id;
 assert(fallback.eraseHistory(f,false,known.id,100));assert(!fallback.byPath(known.path) && fallback.wasDeleted(known.path));
 assert(frozen.historyAt(0,0)->id==displayed && frozen.count==before);
 // Power loss after a send is indexed but before its draft-clear save is safe.
 auto sent=f.draft()->message;assert(fallback.add(sent));
 Storage sentBoot;am1::Experience sentState;assert(sentBoot.begin(sentState));
 assert(sentState.draft()->state==am1::None && sentBoot.byId(sent.id));
 // Both roots losing integrity must not trigger a new migration from stale legacy history.
 auto checkpoint0=SD.files["/am1-box/card0.bin"]->bytes,checkpoint1=SD.files["/am1-box/card1.bin"]->bytes;
 SD.files["/am1-box/card0.bin"]->bytes={0};SD.files["/am1-box/card1.bin"]->bytes={0};Storage rootsBroken;am1::Experience bad;assert(!rootsBroken.begin(bad));
 SD.files["/am1-box/card0.bin"]->bytes=checkpoint0;SD.files["/am1-box/card1.bin"]->bytes=checkpoint1;
 // Catalog corruption cannot silently reset or truncate history.
 SD.files["/am1-box/history.bin"]->bytes[4]^=1;Storage broken;am1::Experience b;
 auto damaged=SD.files["/am1-box/history.bin"]->bytes;
 assert(broken.begin(b) && broken.ready && b.count==sentState.count-1);
 assert(!broken.byId(100) && broken.byId(101) && broken.at(b.count-1)->id==101);
 assert(SD.files.at("/am1-box/history.bin")->bytes==damaged);
 assert(SD.remove("/am1-box/card-store.ready"));
 Storage recovered;assert(recovered.begin(b) && SD.exists("/am1-box/card-store.ready"));
 // A short catalog is a structural failure. Never append into missing committed bytes.
 auto& index=SD.files.at("/am1-box/history.bin")->bytes;
 index.pop_back();
 Storage truncated;assert(!truncated.begin(b) && !truncated.ready && index.size()==damaged.size()-1);
 index=damaged;
 assert(SD.remove("/am1-box/card-store.ready"));
 assert(SD.remove("/am1-box/card0.bin") && SD.remove("/am1-box/card1.bin"));
 Storage orphan;assert(!orphan.begin(b) && SD.files["/am1-box/history.bin"]->bytes==damaged);
 std::cout<<"SD history: legacy migration, 2026 messages, paging, reboot, free-space limit and torn-write recovery passed\n";
}
