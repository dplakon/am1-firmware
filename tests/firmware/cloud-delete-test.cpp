#include "../../Storage.h"
#include <cassert>
#include <iostream>
void add(am1::Experience& d,bool incoming=false){
 int id=d.nextId++;am1::Message m={id,0,1000,false,true,0,!incoming};
 if(incoming){char key[33];snprintf(key,sizeof(key),"%032x",id);am1receive::pathFor(key,m.path,sizeof(m.path));}
 else am1store::pathFor(id,m.path,sizeof(m.path));
 auto f=SD.open(m.path,FILE_WRITE);uint8_t bytes[80]={};assert(f.write(bytes,80)==80);f.close();assert(d.append(m));
}
int main(){
 Storage store;am1::Experience d;assert(store.begin(d));for(int i=0;i<24;i++)add(d,i%2);assert(store.save(d));
 int originalNext=d.nextId;d.view=am1::History;d.historyRow=0;int selected=d.messages[0].id;
 d.click(1);assert(d.view==am1::DeleteConfirm && !d.confirmChoice && d.deleteId==selected && !d.deleteRequested);
 d.click(2);assert(d.view==am1::History && d.count==24); // Default cancel.
 d.click(3);d.browse(1,4);d.record(5);assert(d.view==am1::History && d.count==24);
 d.click(6);d.browse(1,7);d.sleep();d.wake(8);assert(!d.confirmingDeletion() && !d.deleteRequested);
 d.click(9);d.browse(1,10);d.click(11);assert(d.deleteRequested);
 auto removed=d.messages[0];d.deleteRequested=false;
 assert(store.eraseHistory(d,false,selected,12));d.cancelDeletion();assert(d.count==23 && d.nextId==originalNext);
 assert(!SD.exists(removed.path) && store.wasDeleted(removed.path));
 // Both recovery slots retain deletion, even if newest slot is corrupted later.
 auto slots=SD.files;for(const char* name:{"/am1-net/state0.bin","/am1-net/state1.bin"}){
  auto bytes=SD.files[name]->bytes;SD.files[name]->bytes={0};Storage reboot;am1::Experience r;assert(reboot.begin(r) && r.count==23);SD.files[name]->bytes=bytes;
 }
 d.view=am1::Contacts;d.record(20);char draft[64];am1store::pathFor(d.draft()->message.id,draft,sizeof(draft));
 auto f=SD.open(draft,FILE_WRITE);uint8_t one=42;f.write(&one,1);f.close();assert(d.finishRecording(1000,draft,21));assert(store.save(d));
 d.view=am1::SettingsMenu;d.settingsItem=2;d.click(22);assert(d.view==am1::DiskMenu);d.browse(1,22);d.click(22);assert(d.view==am1::ClearConfirm && !d.confirmChoice);
 d.browse(1,23);d.click(24);assert(d.deleteRequested);d.deleteRequested=false;
 assert(store.eraseHistory(d,true,-1,25));d.cancelDeletion();assert(d.count==0 && d.view==am1::DiskMenu && d.drafts[0].state==am1::DraftReady && SD.exists(draft));
 Storage reboot;am1::Experience r;assert(reboot.begin(r) && r.count==0 && r.nextId==d.nextId && r.drafts[0].state==am1::DraftReady);
 add(r);assert(r.count==1);assert(reboot.save(r)); // Capacity recovered, format unchanged.
 auto retained=r.messages[0];writeBudget=0;assert(!reboot.eraseHistory(r,true,-1,30));assert(r.count==1 && SD.exists(retained.path));writeBudget=-1;
 Storage failboot;am1::Experience after;assert(failboot.begin(after) && after.count==1);
 // A delete receipt alone cannot remove the existing indexed message.
 add(after,true);assert(failboot.save(after));auto in=after.messages[0];writeBudget=12;
 assert(!failboot.eraseHistory(after,false,in.id,40));assert(after.find(in.id) && SD.exists(in.path) && failboot.wasDeleted(in.path));writeBudget=-1;
 Storage boot2;am1::Experience unchanged;assert(boot2.begin(unchanged) && unchanged.find(in.id));
 // If mirroring fails after the first durable commit, retain WAVs for recovery.
 uint8_t encoded[4096];am1::Experience candidate=unchanged;candidate.count=0;auto size=am1store::encode(candidate,1,encoded);
 writeBudget=size;assert(boot2.eraseHistory(unchanged,true,-1,50));assert(!unchanged.count && boot2.error[0]);assert(SD.exists(in.path));writeBudget=-1;
 std::cout<<"Delete confirmation/cancel, full-history recovery, draft preservation, receipt persistence, two-slot recovery and write-failure safety passed\n";
}
