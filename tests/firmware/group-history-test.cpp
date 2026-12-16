#include <CapturedSerial.h>
#include "../../GroupControls.h"
#include "../../MessageAlert.h"
#include <iostream>


constexpr const char* own="12345678-1234-4123-8123-123456789000";
constexpr const char* membership="cccccccc-1234-4123-8123-123456789000";
constexpr const char* group="dddddddd-1234-4123-8123-123456789000";

struct Box {
  Storage card;
  am1::Experience home;
  GroupBook book;
  GroupHistory history;
  GroupControls controls{book,history,home};
  Box(){
    assert(card.begin(home) && book.begin(own) && history.begin(book,home,card));
    home.contactCount=16;
    for(auto& active:home.contactActive)active=true;
    home.selectedContact=15;
  }
  void config(int rev,const char* period){
    assert(book.startSnapshot(rev));
    if(period){
      GroupEntry entry;
      strcpy(entry.groupId,group);strcpy(entry.membershipId,period);strcpy(entry.name,"Sibs");
      entry.memberCount=3;entry.canSend=true;
      assert(book.stage(entry,home.nextId-1));
    }
    assert(book.finishSnapshot(home,100) && history.refresh());
  }
  bool arrival(int number,const char* period=membership){
    char id[37];snprintf(id,sizeof(id),"ffffffff-1234-4123-8123-%012d",number);
    File file=SD.open("/am1-box/group.part",FILE_WRITE);assert(file);file.close();
    return history.receive(0,id,period,"Aunt Jeanne",1100,"/am1-box/group.part");
  }
};

int main(){
  Box box;auto& d=box.home;
  assert(d.lastSetting()==5);
  box.config(1,membership);
  assert(d.lastSetting()==6);
  for(int i=0;i<3;i++){
    am1::Message m={d.nextId++,0,1000,false,true,15,false};
    snprintf(m.path,sizeof(m.path),"/am1-box/m-%048x.wav",i+1);assert(d.append(m));
  }
  am1alert::Schedule alerts;
  alerts.observe(d,100);alerts.attempted(6000);
  d.view=am1::SettingsMenu;d.settingsItem=5;d.click(6100);assert(d.view==am1::GroupSettings);
  assert(box.controls.route('k',0,6200) && d.muted);
  assert(box.controls.route('c',0,6300));d.record(6400);assert(d.view==am1::Contacts);
  for(int i=0;i<14;i++)assert(box.arrival(i));
  assert(box.arrival(8));
  alerts.observe(d,6500);
  assert(!alerts.due(d,12500,false) && d.unread()==3 && d.lightCount==3);
  d.play(13000);
  for(int i=0;i<3;i++){assert(d.current()->contact==15);d.audioProgress(1000,14000+i*1000,true);}
  assert(d.playback==am1::Idle && d.unread()==0);
  assert(box.controls.route('b',1,18000));assert(d.inGroup() && d.unreadFor(d.selectedContact)==14);
  auto recent=d.current();assert(recent);
  SD.opens.clear();
  for(int i=0;i<100;i++){auto screen=d;screen.freeze();assert(screen.current()->id==recent->id);}
  assert(SD.opens.empty());
  d.play(18001);assert(d.playback==am1::Idle);
  d.click(18002);assert(d.view==am1::History);
  auto frozen=d;frozen.freeze();
  assert(frozen.unread()==0 && frozen.unreadFor(16)==14 && std::string(frozen.groupSender)=="Aunt Jeanne");
  d.browse(1,18003);
  const int selectedGroupMessage=box.history.row(1)->id;
  d.play(18004);
  assert(d.playbackId==selectedGroupMessage);
  d.audioProgress(1100,20000,true);
  assert(d.playback==am1::Idle && d.unreadFor(16)==13);
  assert(box.book.toggle(0,d) && box.history.refresh());
  Box after;after.config(2,membership);
  assert(after.home.unread()==0 && after.history.select(0) && after.home.unreadFor(16)==13);
  const int oldest=after.home.nextId;
  assert(after.arrival(15) && after.arrival(16) && after.arrival(17));
  assert(after.home.unread()==3 && after.home.unreadFor(16)==16);
  after.home.play(22000);
  for(int offset=0;offset<3;++offset){
    assert(after.home.playback==am1::Playing && after.home.playbackId==oldest+offset);
    after.home.audioProgress(1100,23100+offset*1100,true);
  }
  assert(after.home.playback==am1::Idle && after.home.unread()==0 && after.home.unreadFor(16)==13);
  after.home.play(25400);
  assert(after.home.playback==am1::Idle && !strcmp(after.home.notice,"Open group history"));
  after.home.record(26000);char path[64];
  am1store::pathFor(after.home.groupDraft.message.id,path,sizeof(path));
  assert(after.home.finishRecording(1200,path,27300) && after.card.save(after.home) && after.history.saveDraft());
  Box reboot;reboot.config(3,membership);assert(reboot.history.select(0));
  assert(reboot.home.draft()->state==am1::DraftReady);
  reboot.config(4,nullptr);assert(!reboot.home.groupSend && reboot.history.rows==17);
  reboot.config(5,"bbbbbbbb-1234-4123-8123-123456789000");
  assert(reboot.home.draft()->state==am1::None && !reboot.arrival(99));
  assert(reboot.home.unread()==0 && reboot.home.unreadFor(16)==13);
  assert(reboot.history.erase(true,0) && reboot.history.rows==0);
  assert(!reboot.arrival(99));
  const char* fresh="aaaaaaaa-1234-4123-8123-123456789000";reboot.config(6,fresh);
  SD.failRename=true;assert(!reboot.arrival(99,fresh));SD.failRename=false;
  assert(!reboot.home.unread() && reboot.history.rows==0);
  assert(reboot.arrival(99,fresh) && reboot.history.rows==1);
  assert(reboot.arrival(100,fresh) && reboot.home.unread()==2);
  reboot.home.play(26000);reboot.home.audioProgress(1100,27500,true);
  assert(reboot.home.playback==am1::Playing && reboot.home.unread()==1);
  reboot.home.audioProgress(1100,29000,true);assert(reboot.home.playback==am1::Idle && !reboot.home.unread());
  SD.files.clear();
  Box alone;alone.home.contactCount=0;alone.home.selectFirst();alone.config(1,membership);
  assert(alone.controls.route('b',-1,10) && alone.home.inGroup());
  alone.home.record(20);assert(alone.home.recording());
  auto id=alone.home.draft()->message.id;am1store::pathFor(id,path,sizeof(path));
  assert(alone.home.finishRecording(850,path,870));
  assert(alone.card.save(alone.home) && alone.history.saveDraft());
  alone.home.click(880);assert(alone.home.sendRequested && alone.home.draft()->message.contact==16);
  assert(alone.history.sent(id,900));
  assert(alone.history.row(0)->outgoing && std::string(alone.history.sender())=="You");
  alone.config(2,nullptr);alone.home.record(950);assert(!alone.home.recording());
  assert(alone.history.row(0)->id==id);
  std::cout<<"Full direct card, muted arrivals, manual history, cutoff, reboot and rejoin passed\n";
}
