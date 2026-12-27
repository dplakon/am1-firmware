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
    File file=SD.open("/am1-box/group.part",FILE_WRITE);
    uint8_t sample=uint8_t(number);
    assert(file && file.write(&sample,1)==1);file.close();
    return history.receive(0,id,period,"Aunt Jeanne",1100,"/am1-box/group.part");
  }
};

void damagedHistory(bool unreadable){
  Box box;
  box.config(1,membership);
  assert(box.arrival(1) && box.arrival(2) && box.arrival(3));
  const std::string dir=std::string("/am1-box/")+group+"/";
  if(unreadable)SD.unreadablePath=dir+"1.msg";
  else SD.files.at(dir+"1.msg")->bytes[10]^=1;
  std::map<std::string,std::vector<uint8_t>> original;
  for(const auto& item:SD.files)original[item.first]=item.second->bytes;
  Serial.lines.clear();
  box.book.sync=GroupBook::Sync::Pending;
  assert(box.history.changed() && box.history.refresh(true) && !box.history.changed());
  assert(box.history.select(0) && box.history.rows==2 && box.history.unread==2);
  assert(box.history.row(0)->id==102 && box.history.row(1)->id==100);
  assert(!box.history.byId(101) && box.history.byId(100));
  assert(box.history.latest(true)->id==100);
  assert(SD.files.at(box.history.row(1)->path)->bytes.at(0)==1);
  assert(SD.files.at(box.history.row(0)->path)->bytes.at(0)==3);
  SD.opens.clear();
  for(int i=0;i<100;++i)assert(!box.history.changed() && box.history.refresh());
  assert(SD.opens.empty() && SD.files.size()==original.size());
  for(const auto& item:original)assert(SD.files.at(item.first)->bytes==item.second);
  assert(box.arrival(4) && box.arrival(4) && box.history.rows==3);
  assert(SD.files.count(dir+"3.msg") && !SD.files.count(dir+"4.msg"));
  assert(Serial.lines.find("1.msg")!=std::string::npos && std::count(Serial.lines.begin(),Serial.lines.end(),'\n')==1);
  for(const auto& item:original)
    if(item.first.find(dir)==0 || item.first.find(".wav")!=std::string::npos)
      assert(SD.files.at(item.first)->bytes==item.second);
  Box reboot;
  assert(reboot.history.select(0) && reboot.history.rows==3 && reboot.history.row(2)->id==100);
  reboot.book.sync=GroupBook::Sync::Confirmed;
  assert(reboot.history.refresh() && reboot.history.select(0));
  reboot.home.record(10);
  char path[64];
  int id=reboot.home.groupDraft.message.id;
  am1store::pathFor(id,path,sizeof(path));
  SD.open(path,FILE_WRITE).close();
  assert(reboot.home.finishRecording(900,path,910) && reboot.card.save(reboot.home));
  assert(reboot.history.saveDraft() && reboot.history.sent(id,920));
  assert(SD.files.count(dir+"4.msg") && SD.files.at(dir+"1.msg")->bytes==original.at(dir+"1.msg"));
  SD.unreadablePath.clear();
  if(unreadable)assert(reboot.history.refresh(true) && reboot.history.rows==5);
  SD.files.clear();
}

void interruptedGroupPublish(){
  Box box;
  box.config(1,membership);
  const char* delivery="ffffffff-1234-4123-8123-000000000001";
  const std::string path=std::string("/am1-box/g-")+delivery+".wav";
  const char* staged="/am1-box/group.part";
  const std::vector<uint8_t> original(513,42);
  auto write=[](const char* name,const std::vector<uint8_t>& bytes){
    File file=SD.open(name,FILE_WRITE);
    assert(file && file.write(bytes.data(),bytes.size())==bytes.size());
    file.close();
  };
  write(path.c_str(),original);
  auto existing=SD.files.at(path);
  auto different=original;
  different.back()^=1;
  write(staged,different);
  assert(!box.history.receive(0,delivery,membership,"Alex",1100,staged));
  assert(box.history.total==0 && SD.files.at(path)==existing && existing->bytes==original);
  write(staged,original);
  assert(box.history.receive(0,delivery,membership,"Alex",1100,staged));
  assert(box.history.total==1 && SD.files.at(path)==existing && existing->bytes==original);
  assert(!SD.exists(staged));
  SD.files.clear();
}

void fullGroupBook(){
  Box box;
  assert(box.book.startSnapshot(1));
  for(int i=0;i<GroupBook::capacity;++i){
    GroupEntry entry;
    snprintf(entry.groupId,sizeof(entry.groupId),"dddddddd-1234-4123-8123-%012d",i);
    snprintf(entry.membershipId,sizeof(entry.membershipId),"cccccccc-1234-4123-8123-%012d",i);
    snprintf(entry.name,sizeof(entry.name),"Group %d",i);
    entry.canSend=true;
    assert(box.book.stage(entry,0));
  }
  assert(box.book.finishSnapshot(box.home,0) && box.history.refresh());
  for(int i=0;i<GroupBook::capacity;++i){
    const auto entry=*box.book.get(i);
    for(int n=0;n<2;++n){
      char delivery[37];
      snprintf(delivery,sizeof(delivery),"ffffffff-1234-4123-8123-%012d",2*i+n);
      SD.open("/am1-box/group.part",FILE_WRITE).close();
      assert(box.history.receive(i,delivery,entry.membershipId,entry.name,900,"/am1-box/group.part"));
    }
  }
  Box reboot;
  const auto reads=readOperations;
  for(int i=GroupBook::capacity-1;i>=0;--i){
    assert(reboot.history.select(i) && reboot.history.rows==2);
    assert(reboot.history.latest(true)->id==100+2*i);
    assert(reboot.history.latest(false)->id==101+2*i);
    assert(std::string(reboot.history.sender())=="Group "+std::to_string(i));
  }
  assert(readOperations==reads);
  SD.files.clear();
}

void cachedCards(){
  Box box;
  auto& d=box.home;
  auto& h=box.history;
  assert(box.book.startSnapshot(1));
  for(int i=0;i<3;++i){
    GroupEntry entry;
    strcpy(entry.groupId,group);entry.groupId[0]='a'+i;
    strcpy(entry.membershipId,membership);entry.membershipId[0]='a'+i;
    strcpy(entry.name,i==0?"First":"Other");
    entry.canSend=i!=1;
    assert(box.book.stage(entry,0));
  }
  assert(box.book.finishSnapshot(d,0) && h.refresh());
  const char* first="accccccc-1234-4123-8123-123456789000";
  assert(box.arrival(1,first) && box.arrival(2,first) && box.arrival(3,first));
  const char* third="ffffffff-1234-4123-8123-000000000004";
  SD.open("/am1-box/group.part",FILE_WRITE).close();
  assert(h.receive(2,third,membership,"Sam",800,"/am1-box/group.part"));
  assert(h.refresh(true));
  auto reads=readOperations;
  assert(box.controls.route('b',1,10) && d.groupIndex==0);
  for(int i=0;i<25;++i){
    assert(h.select(0) && h.rows==3 && h.unread==3 && !strcmp(d.groupName,"First"));
    assert(h.latest(true)->id==100 && h.latest(false)->id==102);
    auto screen=d;screen.freeze();
    assert(screen.current()->id==102 && !strcmp(screen.groupSender,"Aunt Jeanne"));
    assert(box.controls.route('b',1,11) && d.groupIndex==1 && !d.groupSend);
    assert(box.controls.route('b',1,11) && d.groupIndex==2);
    screen=d;screen.freeze();
    assert(screen.current()->id==103 && !strcmp(screen.groupSender,"Sam"));
    assert(box.controls.route('b',-1,12) && d.groupIndex==1);
    assert(box.controls.route('b',-1,12) && d.groupIndex==0);
    assert(h.select(1) && !d.groupSend && !h.latest(true) && !h.latest(false));
  }
  assert(readOperations==reads);
  assert(h.select(0) && h.markHeard(100) && h.markHeard(100));
  assert(h.unread==2 && h.ambient==3 && h.latest(true)->id==101);
  assert(h.markHeard(102) && h.latest(false)->listened && h.ambient==2);
  assert(h.select(2) && h.markHeard(103) && h.newest==101);
  assert(h.select(0) && h.unread==1 && h.latest(false)->listened);
  std::map<std::string,std::vector<uint8_t>> original;
  for(auto& item:SD.files)original[item.first]=item.second->bytes;
  assert(h.erase(false,102) && h.total==3 && h.rows==2 && h.latest(false)->id==101);
  assert(box.book.toggle(0,d) && h.changed() && !h.select(0) && h.refresh());
  assert(d.muted && !h.latest(true) && !h.ambient && h.unread==1);
  assert(h.erase(true,0) && !h.total && !h.latest(false));
  for(auto& item:original)
    if(item.first.find(".wav")!=std::string::npos || item.first.find(".msg")!=std::string::npos)
      assert(SD.files.at(item.first)->bytes==item.second);
  SD.files.clear();
}

void draftRecovery(){
  Box box;
  box.config(1,membership);
  for(int i=0;i<12;++i)assert(box.arrival(i));
  assert(box.history.select(0));
  auto& d=box.home;
  d.record(10);
  char path[64];
  const int old=d.groupDraft.message.id;
  am1store::pathFor(old,path,sizeof(path));
  SD.open(path,FILE_WRITE).close();
  assert(d.finishRecording(800,path,810) && box.card.save(d) && box.history.saveDraft());
  d.exitGroup();
  auto reads=readOperations;
  assert(box.history.select(0) && d.current()->id==old && readOperations==reads);
  d.record(900);
  int id=d.groupDraft.message.id;
  am1store::pathFor(id,path,sizeof(path));
  assert(d.finishRecording(950,path,1850) && box.card.save(d) && box.history.prepareDraft());
  Box beforeRename;
  assert(beforeRename.history.select(0) && beforeRename.home.current()->id==old);
  File wav=SD.open(path,FILE_WRITE);
  uint8_t sample=42;
  assert(wav.write(&sample,1)==1);wav.close();
  Box afterRename;
  auto& h=afterRename.history;
  assert(h.select(0) && afterRename.home.groupDraft.state==am1::DraftReady);
  assert(afterRename.home.current()->id==id && afterRename.home.current()->duration==950);
  assert(afterRename.home.readOnlyGroup());
  afterRename.home.click(1900);
  assert(afterRename.home.view==am1::History && !afterRename.home.sendRequested);
  afterRename.home.play(1901);
  assert(afterRename.home.playbackId==111);
  afterRename.home.record(1902);
  assert(afterRename.home.inGroup() && afterRename.home.current()->id==id);
  afterRename.config(2,membership);
  assert(afterRename.home.groupSend);
  afterRename.home.offline=true;
  afterRename.home.click(1910);
  assert(afterRename.home.view==am1::History && !afterRename.home.sendRequested);
  afterRename.home.record(1911);
  afterRename.home.offline=false;
  afterRename.home.click(1912);
  assert(afterRename.home.sendRequested && afterRename.home.current()->id==id);
  afterRename.home.sendRequested=false;
  SD.failRename=true;
  assert(!h.sent(id,2000) && afterRename.home.current()->id==id);
  SD.failRename=false;
  SD.opens.clear();
  assert(h.sent(id,2100) && h.rows==13 && h.total==13 && h.incoming==12);
  for(auto& item:SD.opens)assert(item.first.find(".msg")==std::string::npos);
  reads=readOperations;
  assert(h.select(0) && afterRename.home.groupDraft.state==am1::None);
  assert(h.latest(false)->id==111 && h.latest(true)->id==100 && readOperations==reads);
  SD.opens.clear();
  Box reboot;
  for(auto& item:SD.opens)if(item.first.find(".msg")!=std::string::npos)assert(item.second==1);
  reads=readOperations;
  assert(reboot.history.select(0) && reboot.home.groupDraft.state==am1::None && readOperations==reads);
  assert(reboot.history.row(0)->id==id && readOperations>reads);
  assert(SD.files.at(path)->bytes==std::vector<uint8_t>{42});
  SD.files.clear();
}

void savedGroupsBeforeSync(){
  Box original;
  original.config(1,membership);
  assert(original.arrival(1));
  std::map<std::string,std::vector<uint8_t>> saved;
  for(const auto& file:SD.files)
    if(file.first.find(".msg")!=std::string::npos || file.first.find(".wav")!=std::string::npos)
      saved[file.first]=file.second->bytes;
  assert(saved.size()==2);

  Box reboot;
  auto& d=reboot.home;
  auto& h=reboot.history;
  assert(reboot.book.sync==GroupBook::Sync::Pending && h.active==1 && !h.archives);
  assert(d.unread()==1 && d.lightCount==1 && h.newest==100);
  d.sleep();
  auto sleeping=d;sleeping.freeze();
  assert(sleeping.unread()==1);
  d.wake(1);
  const auto reads=readOperations;
  assert(reboot.controls.route('b',1,2) && d.groupIndex==0);
  assert(reboot.controls.route('b',1,3) && !d.isContact());
  assert(reboot.controls.route('b',-1,4) && d.groupIndex==0);
  assert(readOperations==reads && d.readOnlyGroup());
  assert(reboot.controls.route('c',0,5) && !d.recording());
  d.record(6);
  assert(!d.recording() && !d.sendRequested);
  d.play(7);
  assert(d.playback==am1::Playing && d.playbackId==100);
  d.audioProgress(1100,1107,true);
  assert(!d.unread() && !d.lightCount && h.newest==-1);
  reboot.config(2,membership);
  assert(d.groupSend);
  reboot.config(3,nullptr);
  Box inactive;
  assert(!inactive.history.active && inactive.history.archives==1);
  assert(inactive.controls.route('b',1,10) && !inactive.home.isContact());
  assert(inactive.controls.route('b',-1,11) && !inactive.home.inGroup());
  for(const auto& file:saved)assert(SD.files.at(file.first)->bytes==file.second);
  SD.files.clear();
}

int main(){
  savedGroupsBeforeSync();
  fullGroupBook();
  cachedCards();
  draftRecovery();
  damagedHistory(false);
  damagedHistory(true);
  interruptedGroupPublish();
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
  SD.open(path,FILE_WRITE).close();
  assert(after.home.finishRecording(1200,path,27300) && after.card.save(after.home) && after.history.saveDraft());
  Box reboot;reboot.config(3,membership);assert(reboot.history.select(0));
  assert(reboot.home.draft()->state==am1::DraftReady);
  reboot.config(4,nullptr);assert(!reboot.home.groupSend && reboot.history.rows==17);
  assert(!reboot.home.inGroup());
  reboot.config(5,"bbbbbbbb-1234-4123-8123-123456789000");
  assert(reboot.history.select(0) && reboot.home.draft()->state==am1::None && !reboot.arrival(99));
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
  assert(!alone.home.inGroup() && alone.history.archives==1);
  alone.home.view=am1::GroupArchives;
  assert(alone.controls.route('k',0,951) && alone.home.view==am1::History);
  assert(alone.history.row(0)->id==id);
  std::cout<<"Full direct card, muted arrivals, manual history, cutoff, reboot and rejoin passed\n";
}
