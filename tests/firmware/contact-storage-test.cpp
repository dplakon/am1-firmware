#include "../../Storage.h"
#include "../../ContactProtocol.h"
#include <cassert>
#include <iostream>
const char* own="11111111-1111-4111-8111-111111111111";
const char* legacy="22222222-2222-4222-8222-222222222222";
const char* third="33333333-3333-4333-8333-333333333333";
int main(){
 SD.files.clear();am1::Experience d;Storage store;assert(store.begin(d));
 ContactBook book;assert(book.begin(own,legacy,"Cecilia"));book.attach(d);assert(d.contactCount==1 && d.contactActive[0]);
 am1contacts::Snapshot snapshot;strcpy(snapshot.self,own);strcpy(snapshot.name,"Parents");snapshot.count=2;
 // Reverse UUID order in a snapshot; the old conversation must still be slot 0.
 strcpy(snapshot.contacts[0].uuid,third);strcpy(snapshot.contacts[0].name,"Grandma");snapshot.contacts[0].active=true;
 strcpy(snapshot.contacts[1].uuid,legacy);strcpy(snapshot.contacts[1].name,"Cecilia");snapshot.contacts[1].active=true;
 assert(am1contacts::apply(snapshot,book));book.attach(d);assert(book.find(legacy)==0 && book.find(third)==1 && d.contactCount==2);
 assert(d.names[0]==std::string("Cecilia") && d.names[1]==std::string("Grandma"));
 for(int i=0;i<4;i++){
  am1::Message m={100+i,i%2,1000,false,true,i%2,false};char key[33];snprintf(key,33,"%032x",i+1);am1receive::pathFor(key,m.path,64);d.nextId=m.id+1;assert(d.append(m));
 }
 assert(store.save(d));assert(d.historyCount(0)==2 && d.historyCount(1)==2);
 assert(d.unreadFor(0)==2 && d.unreadFor(1)==2 && d.unread()==4);
 d.selectedContact=1;assert(d.latest(1)->id==103);d.play(1);d.audioProgress(1000,2,true);assert(d.playbackId==101);d.audioProgress(1000,3,true);assert(d.playback==am1::Idle && d.unreadFor(0)==2 && d.unreadFor(1)==0);
 d.selectedContact=0;d.record(5);assert(d.finishRecording(1000,"/am1-net/rec-00000104.wav",6));
 d.selectedContact=1;d.record(7);assert(d.finishRecording(1000,"/am1-net/rec-00000105.wav",8));assert(store.save(d));
 Storage reboot;am1::Experience restored;assert(reboot.begin(restored));ContactBook restoredBook;assert(restoredBook.begin(own,legacy,"Cecilia"));restoredBook.attach(restored);
 assert(restored.drafts[0].state==am1::DraftReady && restored.drafts[1].state==am1::DraftReady && restored.historyAt(0,0)->id==102 && restored.historyAt(1,0)->id==103);
 assert(restoredBook.remove(0));restoredBook.attach(restored);assert(restored.unread()==0);restored.selectFirst();assert(restored.selectedContact==1);restored.browse(1,10);assert(!restored.isContact() && restored.selectedContact==2);
 restoredBook=ContactBook{};assert(restoredBook.begin(own,legacy,"Cecilia"));assert(restoredBook.items[0].removePending && !restoredBook.items[0].active);
 // A stale server snapshot cannot undo an offline removal.
 assert(am1contacts::apply(snapshot,restoredBook));assert(!restoredBook.items[0].active);
 restoredBook.attach(restored);restored.view=am1::History;restored.selectedContact=0;restored.play(12);assert(restored.playback==am1::Playing);restored.stop();restored.record(13);assert(restored.view==am1::Contacts && restored.selectedContact==1);
 restoredBook.items[0].removePending=false;assert(restoredBook.save());assert(am1contacts::apply(snapshot,restoredBook));assert(restoredBook.find(legacy)==0 && restoredBook.items[0].active);
 // Preserve a pre-contact-mgmt AM1NET01 checkpoint with one draft.
 am1::Experience old;old.nextId=101;old.drafts[0].state=am1::DraftReady;old.drafts[0].message={100,0,1000,true,true,0,true};strcpy(old.drafts[0].message.path,"/am1-net/rec-00000100.wav");
 uint8_t bytes[4096];size_t n=am1store::encode(old,7,bytes);n-=15;memcpy(bytes,"AM1NET01",8);am1wav::put32(bytes+12,n);am1wav::put32(bytes+16,am1store::crc(bytes+24,n-24));am1wav::put32(bytes+20,am1store::crc(bytes,20));
 am1::Experience upgraded;uint32_t gen;assert(am1store::decode(bytes,n,upgraded,gen));assert(upgraded.drafts[0].state==am1::DraftReady && upgraded.drafts[1].state==am1::None);
 // Contact storage failures never fall back to a freshly paired empty book.
 writeBudget=100;assert(!restoredBook.remove(1) && !restoredBook.ready);writeBudget=-1;
 ContactBook recovery;assert(recovery.begin(own,legacy,"Cecilia"));assert(recovery.find(third)==1);assert(!ContactBook{}.begin(third,legacy,"Cecilia"));
 auto a=SD.files["/am1-net/contacts0.bin"],b=SD.files["/am1-net/contacts1.bin"];a->bytes[0]^=1;b->bytes[0]^=1;assert(!ContactBook{}.begin(own,legacy,"Cecilia"));
 // Sender UUID metadata must be present for contact-aware receivers; legacy parser still accepts old framing.
 char wire[600];snprintf(wire,sizeof(wire),"AM1-CONTACTS 1\nSELF %s 506172656e7473\nCONTACT %s 1 436563696c6961\nEND\n",own,legacy);am1contacts::Snapshot parsed;assert(am1contacts::parse(wire,parsed) && parsed.count==1);
 // Exercise every record and the short final verification chunk with the
 // shared I/O workspace; successive books must not retain each other's bytes.
 SD.files.clear();ContactBook full;assert(full.begin(own,legacy,"Cecilia"));full.count=16;
 for(int i=0;i<full.count;i++){
  auto& c=full.items[i];snprintf(c.uuid,sizeof(c.uuid),"%08x-2222-4222-8222-222222222222",i+10);
  snprintf(c.name,sizeof(c.name),"Box %d",i);snprintf(c.alias,sizeof(c.alias),"Alias %d",i);
  c.active=i%2==0;c.removePending=!c.active;
 }
 assert(full.save());ContactBook loaded;assert(loaded.begin(own,legacy,"Unused"));assert(loaded.count==16);
 for(int i=0;i<16;i++){assert(!strcmp(full.items[i].uuid,loaded.items[i].uuid));assert(!strcmp(full.items[i].alias,loaded.items[i].alias));assert(full.items[i].active==loaded.items[i].active && full.items[i].removePending==loaded.items[i].removePending);}
 // A partial write to the second checkpoint leaves the complete first copy
 // available, including the final contact beyond all full 64-byte chunks.
 strcpy(loaded.items[15].alias,"Last entry");writeBudget=1487+100;assert(!loaded.save());writeBudget=-1;
 ContactBook recoveredFull;assert(recoveredFull.begin(own,legacy,"Unused"));assert(!strcmp(recoveredFull.items[15].alias,"Last entry"));
 std::cout<<"Multi-contact stable IDs, filtered playback, draft migration, archives, offline deletion and storage recovery passed\n";
}
