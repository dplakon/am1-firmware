#include "../../Storage.h"
#include "../../ContactBook.h"
#include <cassert>
#include <iostream>
const char* own="11111111-1111-4111-8111-111111111111";
void add(am1app::Allowlist& list,const char* id,const char* name) {
 auto& e=list.entries[list.entryCount++];
 strcpy(e.userId,id); e.userIdBytes=strlen(id);
 strcpy(e.displayName,name); e.displayNameBytes=strlen(name);
}
void checkContactPlayback(bool interruptAfterFirst){
 SD.files.clear();
 am1::Experience home;
 Storage card;
 assert(card.begin(home));
 for(int contact:{0,1,0,1,0}){
  am1::Message message={home.nextId++,0,1000,false,true,contact,false};
  snprintf(message.path,sizeof(message.path),"/am1-box/m-%048x.wav",message.id);
  assert(home.append(message));
 }
 assert(card.save(home));
 home.sleep();
 home.wake(10);
 assert(home.playback==am1::Idle);
 home.play(20);
 assert(home.playbackId==100);
 home.audioProgress(1000,1020,true);
 assert(card.byId(100)->listened && home.playbackId==102);
 if(!interruptAfterFirst){
  home.audioProgress(1000,2020,true);
  assert(home.playbackId==104);
  home.audioProgress(1000,3020,true);
  assert(home.playback==am1::Idle && home.unreadFor(0)==0 && home.unreadFor(1)==2);
  return;
 }
 home.stop();
 home.play(1030);
 assert(home.playbackId==102);

 Storage rebootedCard;
 am1::Experience restored;
 assert(rebootedCard.begin(restored));
 assert(restored.unreadFor(0)==2 && restored.unreadFor(1)==2);
 restored.play(10);
 assert(restored.playbackId==102);
 restored.audioProgress(1000,1010,true);
 assert(restored.playbackId==104 && restored.playback==am1::Playing);
 restored.audioProgress(1000,2010,true);
 assert(restored.playback==am1::Idle && restored.unreadFor(0)==0 && restored.unreadFor(1)==2);
 restored.play(2100);
 assert(restored.playbackId==104);
 restored.audioProgress(1000,3100,true);
 assert(restored.playback==am1::Idle);

 // Select B's newest row while B's oldest message is still unheard.
 restored.contactCount=2;
 restored.contactActive[1]=true;
 restored.browse(1,3200);
 restored.click(3210);
 assert(restored.view==am1::History && restored.historyRow==0);
 restored.play(3220);
 assert(restored.playbackId==103);
 restored.audioProgress(1000,4220,true);
 assert(restored.playback==am1::Idle && restored.unreadFor(1)==1);
}
int main(){
 checkContactPlayback(false);
 checkContactPlayback(true);
 SD.files.clear();am1::Experience d;Storage store;assert(store.begin(d));
 ContactBook book;assert(book.begin(own));book.attach(d);assert(!d.isContact());
 am1app::Allowlist users;
 add(users,"user-a","Cecilia");add(users,"user-b","Grandma");
 assert(book.apply(&users,d)==0 && d.isContact() && d.contactCount==2);
 std::swap(users.entries[0],users.entries[1]);
 assert(book.apply(&users,d)==0 && book.find("user-a")==0 && book.find("user-b")==1);
 assert(d.names[0]==std::string("Cecilia") && d.names[1]==std::string("Grandma"));
 for(int i=0;i<4;i++){
  am1::Message m={100+i,i%2,1000,false,true,i%2,false};snprintf(m.path,sizeof(m.path),"/am1-box/m-%048x.wav",i+1);d.nextId=m.id+1;assert(d.append(m));
 }
 assert(store.save(d));assert(d.historyCount(0)==2 && d.historyCount(1)==2);
 assert(d.unreadFor(0)==2 && d.unreadFor(1)==2 && d.unread()==4);
 d.selectFirst();assert(d.selected.slot==0);
 d.browse(1,0);assert(d.isContact() && d.selected.slot==1);
 d.browse(1,0);assert(!d.isContact());
 d.browse(-1,0);assert(d.isContact() && d.selected.slot==1);
 assert(d.latest(1)->id==103);d.play(1);assert(d.playbackId==101);d.audioProgress(1000,2,true);assert(d.playbackId==103);d.audioProgress(1000,3,true);assert(d.playback==am1::Idle && d.unreadFor(0)==2 && d.unreadFor(1)==0);
 d.browse(-1,5);d.record(5);assert(d.finishRecording(1000,"/am1-box/rec-00000104.wav",6));
 d.play(6);
 assert(d.playbackId==d.drafts[0].message.id);
 d.audioProgress(1000,7,true);
 assert(d.playback==am1::Idle && d.unreadFor(0)==2);
 assert(store.save(d));
 SD.opens.clear();auto stats=SD.stats;
 d.browse(1,7);assert(d.drafts[0].state==am1::None && store.saveDiscardedDrafts(d));
 assert(SD.opens.size()==2 && SD.opens.at(ContactFormat::checkpoints[0])==2 &&
        SD.opens.at(ContactFormat::checkpoints[1])==2 && SD.stats==stats);
 d.browse(-1,7);assert(d.draft()->state==am1::None && d.current()->id==100);
 d.browse(1,7);d.record(7);assert(d.finishRecording(1000,"/am1-box/rec-00000105.wav",8));assert(store.save(d));
 Storage reboot;am1::Experience restored;assert(reboot.begin(restored));
 ContactBook restoredBook;assert(restoredBook.begin(own));restoredBook.attach(restored);
 assert(!restoredBook.items[0].active && !restoredBook.items[1].active);
 assert(restored.drafts[0].state==am1::None && restored.drafts[1].state==am1::DraftReady);
 assert(restored.historyAt(0,0)->id==102 && restored.historyAt(1,0)->id==103);
 users.entryCount=1;
 assert(restoredBook.apply(&users,restored)==0 && !restoredBook.items[0].active && restoredBook.items[1].active);
 users.entryCount=2;strcpy(users.entries[1].displayName,"June");users.entries[1].displayNameBytes=4;
 assert(restoredBook.apply(&users,restored)==0 && restoredBook.items[0].active && !strcmp(restored.names[0],"June"));
 restoredBook.apply(nullptr,restored);assert(!restored.isContact());
 for(int i=2;i<16;++i){char id[20];snprintf(id,sizeof(id),"owner-%d",i);add(users,id,id);}
 restoredBook.apply(&users,restored);assert(restoredBook.ready && restoredBook.count==16);
 am1app::Allowlist fresh;add(fresh,"replacement","New contact");
 assert(restoredBook.apply(&fresh,restored)==1 && restoredBook.find("replacement")==-1);
 strcpy(users.entries[15].displayName,"Last entry");users.entries[15].displayNameBytes=10;
 writeBudget=1493+5;restoredBook.apply(&users,restored);assert(!restoredBook.ready);writeBudget=-1;
 ContactBook recovered;assert(recovered.begin(own) && recovered.count==16 && !strcmp(recovered.items[15].name,"Last entry"));
 assert(!ContactBook{}.begin("22222222-2222-4222-8222-222222222222"));
 for(auto path:{"/am1-box/users0.bin","/am1-box/users1.bin"})SD.files[path]->bytes[0]^=1;
 assert(!ContactBook{}.begin(own));
 std::cout<<"Allowlist names, stable user slots, drafts, archived history, capacity and torn writes passed\n";
}
