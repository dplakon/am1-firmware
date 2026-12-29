#include "../../Storage.h"
#include <cassert>
#include <iostream>
uint64_t opens(){uint64_t n=0;for(auto& p:SD.opens)n+=p.second;return n;}
void add(am1::Experience& d,int contact,bool outgoing=false){
 int id=d.nextId++;am1::Message m={id,contact,1000,false,true,contact,outgoing};
 if(outgoing)am1store::pathFor(id,m.path,sizeof(m.path));else{snprintf(m.path,sizeof(m.path),"/am1-box/m-%048x.wav",id);}
 assert(d.append(m));
}
int main(){
 am1::Experience d;Storage store;assert(store.begin(d));d.contactCount=3;
 // New identity: a large archived conversation, a sparse new conversation,
 // and a newly paired empty contact. Old rows must not penalize every frame.
 for(int i=0;i<1000;i++)add(d,0);
 const int received=d.nextId;add(d,1);const int sent=d.nextId;add(d,1,true);
 for(int i=0;i<1000;i++)add(d,0);
 d.contactActive[0]=false;d.contactActive[1]=d.contactActive[2]=true;d.selected.slot=2;
 SD.opens.clear();for(int i=0;i<100;i++)assert(!d.current());
 std::cout<<"100 empty-contact lookups: "<<opens()<<" SD opens"<<std::endl;assert(opens()==0);
 auto before=readOperations;d.selected.slot=1;SD.opens.clear();for(int i=0;i<100;i++)assert(d.current()->id==received);
 std::cout<<"100 card lookups: "<<opens()<<" SD opens"<<std::endl;assert(opens()==0 && before==readOperations);
 d.play(1);assert(d.playbackId==received && readOperations==before);
 d.play(2);add(d,1);
 assert(d.current()->id==received && d.playback==am1::Paused);
 d.play(3);d.audioProgress(1000,1003,true);assert(d.playbackId==d.nextId-1);
 d.stop();assert(store.eraseHistory(d,false,d.nextId-1,1004));
 d.view=am1::History;d.historyRow=1;SD.opens.clear();for(int i=0;i<100;i++){auto f=d;f.freeze();assert(f.current()->id==received);}
 std::cout<<"100 history frames: "<<opens()<<" SD opens"<<std::endl;assert(opens()<10);
 assert(store.atContact(1,0)->id==sent);assert(store.atContact(1,1)->id==received);
 d.awake=false;SD.opens.clear();for(int i=0;i<100;i++){auto f=d;f.freeze();assert(!f.hasFrozenCurrent && !f.hasFrozenHistory);}
 std::cout<<"100 sleeping frames: "<<opens()<<" SD opens"<<std::endl;assert(opens()==0);
 d.awake=true;d.view=am1::Contacts;d.selected.slot=1;
 assert(store.heard(received));SD.opens.clear();assert(!store.latestReceived(true,1) && opens()==0);
 const int next=d.nextId;add(d,1);assert(store.latestReceived(false,1)->id==next);
 assert(store.eraseHistory(d,false,next,1));assert(store.latestReceived(false,1)->id==received);
 assert(store.eraseHistory(d,false,received,2));assert(!store.latestReceived(false,1));assert(store.atContact(1,0)->id==sent);
 Storage reboot;am1::Experience restored;assert(reboot.begin(restored));assert(!reboot.latestReceived(false,1) && reboot.atContact(1,0)->id==sent);
 std::cout<<"Sparse/archived history cache, invalidation, deletion and reboot checks passed\n";
}
