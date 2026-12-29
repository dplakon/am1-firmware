#include <CapturedSerial.h>
#include "../../GroupHistory.h"
#include "../../MessageAlert.h"
#include "../../ContactSettingsUI.h"
#include "../../ContactsUI.h"
#include "../../DisplayCanvas.h"
#include <iostream>


constexpr const char* own="12345678-1234-4123-8123-123456789000";
constexpr const char* membership="cccccccc-1234-4123-8123-123456789000";
constexpr const char* group="dddddddd-1234-4123-8123-123456789000";

struct Box {
  Storage card;
  am1::Experience home;
  GroupBook book;
  GroupHistory history;
  Box(){
    assert(card.begin(home) && book.begin(own) && history.begin(book,home,card));
    home.contactCount=16;
    for(auto& active:home.contactActive)active=true;
    home.selected.slot=15;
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
  Storage card;am1::Experience home;GroupBook book;
  assert(card.begin(home) && book.begin(own) && book.startSnapshot(1));
  GroupEntry entry;
  strcpy(entry.groupId,group);strcpy(entry.membershipId,membership);strcpy(entry.name,"Sibs");
  entry.canSend=true;
  assert(book.stage(entry,0) && book.finishSnapshot(home,0));
  home.nextId=103;assert(card.save(home));
  const std::string dir=std::string("/am1-box/")+group+"/";
  SD.mkdir(dir.substr(0,dir.size()-1).c_str());
  for(int i=0;i<3;++i){
    uint8_t data[260]{};
    memcpy(data,"GM01",4);am1wav::put32(data+4,100+i);am1wav::put32(data+8,1100);
    am1wav::put32(data+12,1704067200+i);
    memcpy(data+17,membership,37);
    char delivery[37];snprintf(delivery,sizeof(delivery),"ffffffff-1234-4123-8123-%012d",i+1);
    memcpy(data+54,delivery,37);memcpy(data+91,"Jeanne",7);
    am1wav::put32(data+256,am1store::crc(data,256));
    const auto file=dir+std::to_string(i==2?10:i)+".msg";
    assert(SD.open(file.c_str(),FILE_WRITE).write(data,260)==260);
    const auto wav=std::string("/am1-box/g-")+delivery+".wav";
    uint8_t sample=i+1;
    assert(SD.open(wav.c_str(),FILE_WRITE).write(&sample,1)==1);
  }
  if(unreadable)SD.unreadablePath=dir+"1.msg";
  else SD.files.at(dir+"1.msg")->bytes[10]^=1;
  Serial.lines.clear();
  Box box;
  assert(box.history.select(0) && box.history.row(0)->eventTime==1704067202);
  assert(std::string(box.history.sender())=="Jeanne");
  std::map<std::string,std::vector<uint8_t>> original;
  for(const auto& item:SD.files)original[item.first]=item.second->bytes;
  box.book.sync=GroupSync::Synced;
  // Availability alone no longer rescans files. Force the damage scan.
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
  assert(box.arrival(3) && box.history.rows==2); // Imported delivery replay.
  assert(box.arrival(4) && box.arrival(4) && box.history.rows==3);
  assert(!SD.files.count(dir+"3.msg") && SD.files.at(GroupFormat::history)->bytes.size()==3*256);
  assert(Serial.lines.find("1.msg")!=std::string::npos && Serial.lines.find("1.msg")==Serial.lines.rfind("1.msg"));
  for(const auto& item:original)
    if(item.first.find(dir)==0 || item.first.find(".wav")!=std::string::npos)
      assert(SD.files.at(item.first)->bytes==item.second);
  Box reboot;
  assert(reboot.history.select(0) && reboot.history.rows==3 && reboot.history.row(2)->id==100);
  reboot.book.sync=GroupSync::Synced;
  assert(reboot.history.refresh() && reboot.history.select(0));
  reboot.home.record(10);
  char path[64];
  int id=reboot.home.groupDraft.message.id;
  am1store::pathFor(id,path,sizeof(path));
  SD.open(path,FILE_WRITE).close();
  assert(reboot.home.finishRecording(900,path,910) && reboot.card.save(reboot.home));
  assert(reboot.history.saveDraft() && reboot.history.sent(id,920));
  assert(!SD.files.count(dir+"4.msg") && SD.files.at(dir+"1.msg")->bytes==original.at(dir+"1.msg"));
  SD.unreadablePath.clear();
  if(unreadable)assert(reboot.history.refresh(true) && reboot.history.rows==4);
  SD.files.clear();
}

// A legacy send left its draft descriptors on the card. The newest draft
// must stay suppressed even if that send was subsequently hidden.
void importedSentDraft(){
  Box box;
  box.config(1,membership);
  assert(box.history.select(0));
  for(int i=0;i<2;++i){
    box.home.record(1000*i);
    char path[64];
    am1store::pathFor(box.home.groupDraft.message.id,path,sizeof(path));
    SD.open(path,FILE_WRITE).close();
    assert(box.home.finishRecording(900,path,1000*i+900));
    assert(box.card.save(box.home) && box.history.saveDraft());
  }
  const std::string dir=std::string("/am1-box/")+group+"/";
  const auto descriptor=dir+membership;
  auto data=SD.files.at(descriptor+".1")->bytes;
  memcpy(data.data()+91,"You",4);
  am1wav::put32(data.data()+256,am1store::crc(data.data(),256));
  const auto source=dir+"0.msg";
  assert(SD.open(source.c_str(),FILE_WRITE).write(data.data(),data.size())==data.size());
  for(auto path:{GroupFormat::history,GroupFormat::marker,GroupFormat::checkpoints[0],GroupFormat::checkpoints[1]})
    SD.files.erase(path);
  SD.opens.clear();
  Box imported;
  assert(SD.opens.at(descriptor+".0")==1 && SD.opens.at(descriptor+".1")==1);
  assert(imported.history.select(0) && imported.home.groupDraft.state==am1::None);
  assert(imported.history.row(0)->outgoing && imported.history.row(0)->id==101);
  assert(imported.history.erase(false,101));
  Box reboot;
  assert(reboot.history.select(0) && !reboot.history.rows && reboot.home.groupDraft.state==am1::None);
  assert(SD.files.at(source)->bytes==data);
  SD.files.clear();
}

void interruptedAppend(){
  const std::string audio="/am1-box/g-ffffffff-1234-4123-8123-000000000001.wav";
  for(int budget:{40,256+5,256+20+5}){
    Box box;
    box.config(1,membership);
    // ID reservation rotates both direct copies before the WAV rename.
    writeBudget=2*SD.files.at("/am1-box/card0.bin")->bytes.size()+budget;
    assert(!box.arrival(1));
    writeBudget=-1;
    auto original=SD.files.at(audio);
    assert(original->bytes==std::vector<uint8_t>{1});
    Box retry;
    assert(retry.history.total==(budget>276?1:0));
    assert(retry.arrival(1) && retry.arrival(1) && retry.history.total==1);
    assert(SD.files.at(audio)==original && SD.files.at(GroupFormat::history)->bytes.size()==256);
    assert(retry.history.select(0));
    const int id=retry.history.row(0)->id;
    assert(retry.history.heard(id));
    Box heard;
    assert(!heard.home.unread() && heard.history.select(0) && heard.history.row(0)->listened);
    assert(heard.history.erase(false,id));
    Box gone;
    assert(!gone.history.total && gone.arrival(1) && !gone.history.total);
    assert(SD.files.at(audio)==original);
    for(auto& file:SD.files)assert(file.first.find(".msg")==std::string::npos);
    SD.files.clear();
  }
}

void rebuildReceipts(){
  Box box;
  box.config(1,membership);
  assert(box.arrival(1) && box.arrival(2) && box.arrival(3));
  assert(box.history.select(0));
  const auto heard=std::string(box.history.row(2)->path)+".heard";
  const auto gone=std::string(box.history.row(1)->path)+".gone";
  SD.open(heard.c_str(),FILE_WRITE).close();
  SD.open(gone.c_str(),FILE_WRITE).close();
  SD.unreadablePath=heard; // Group receipts only require presence.
  const auto history=GroupFormat::history;
  SD.opens.clear();
  auto writes=writeOperations;
  assert(box.history.refresh(true) && box.history.rows==2 && box.history.unread==1);
  assert(SD.opens[history]==1 && SD.files.at(history).use_count()==1);
  assert(!SD.opens.count(heard) && !SD.opens.count(gone) && writes==writeOperations);
  assert(box.history.row(0)->id==102 && box.history.row(1)->listened);
  assert(SD.opens[history]>1 && SD.files.at(history).use_count()==1);
  SD.statFailurePath=gone;
  assert(box.history.refresh(true) && box.history.rows==3 && box.history.unread==2);
  SD.statFailurePath=heard;
  assert(box.history.refresh(true) && box.history.rows==2 && box.history.unread==2);
  SD.statFailurePath.clear();
  SD.unreadablePath.clear();

  // A decoded record for a missing group stops the visitor early.
  box.book.count=0;
  SD.opens.clear();
  assert(!box.history.refresh(true));
  assert(SD.opens[history]==1 && SD.files.at(history).use_count()==1);
  box.book.count=1;
  SD.files.at(history)->bytes.pop_back();
  SD.opens.clear();
  assert(!box.history.refresh(true) && box.history.stale());
  assert(SD.opens[history]==1 && SD.files.at(history).use_count()==1);
  SD.files.clear();
}

void catalogDamage(){
  Box box;
  box.config(1,membership);
  assert(box.arrival(1) && box.arrival(2) && box.arrival(3));
  auto& bytes=SD.files.at(GroupFormat::history)->bytes;
  bytes[256+150]^=1;
  SD.files.at(GroupFormat::checkpoints[0])->bytes[8]^=1;
  Box fallback;
  assert(fallback.history.select(0) && fallback.history.rows==2);
  assert(fallback.history.row(0)->id==102 && fallback.history.row(1)->id==100);
  assert(fallback.arrival(4) && fallback.history.rows==3);
  assert(bytes[256+150]!=uint8_t('A') && bytes.size()==4*256);
  bytes.pop_back();
  auto before=writeOperations;
  GroupHistory broken;
  assert(!broken.begin(fallback.book,fallback.home,fallback.card));
  assert(before==writeOperations && bytes.size()==4*256-1);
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
  assert(reboot.home.unread()==2*GroupBook::capacity);
  reboot.home.browse(GroupBook::capacity+1,1);
  assert(!reboot.home.isContact());
  for(int i=GroupBook::capacity-1;i>=0;--i){
    reboot.home.browse(-1,2);
    assert(reboot.home.selected.group() && reboot.home.selected.slot==i && reboot.history.rows==2);
    assert(reboot.history.latest(true)->id==100+2*i);
    auto frame=reboot.home;frame.freeze();assert(frame.current()->id==100+2*i);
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
  d.browse(1,10);assert(d.selected.group() && d.selected.slot==0);
  for(int i=0;i<25;++i){
    assert(h.select(0) && h.rows==3 && h.unread==3 && !strcmp(d.groupName,"First"));
    assert(h.latest(true)->id==100);
    auto screen=d;screen.freeze();
    assert(screen.current()->id==100 && !strcmp(screen.groupSender,"Aunt Jeanne"));
    d.browse(1,11);assert(d.selected.slot==1 && !d.canSend());
    d.browse(1,11);assert(d.selected.group() && d.selected.slot==2);
    screen=d;screen.freeze();
    assert(screen.current()->id==103 && !strcmp(screen.groupSender,"Sam"));
    d.browse(-2,12);assert(d.selected.group() && d.selected.slot==0);
    assert(h.select(1) && !d.canSend() && !h.latest(true) && !h.latest(false));
  }
  assert(readOperations==reads);
  assert(h.select(0) && h.heard(100) && h.heard(100));
  assert(h.unread==2 && d.unread()==3 && h.latest(true)->id==101);
  assert(h.heard(102) && h.latest(false)->listened && d.unread()==2);
  assert(h.select(2) && h.heard(103) && d.newestIncoming()==101);
  assert(h.select(0) && h.unread==1 && h.latest(false)->listened);
  std::map<std::string,std::vector<uint8_t>> original;
  for(auto& item:SD.files)original[item.first]=item.second->bytes;
  assert(h.erase(false,102) && h.total==3 && h.rows==2 && h.latest(false)->id==101);
  assert(box.book.toggle(0,d) && h.changed() && !h.select(0) && h.refresh());
  assert(d.muted && !h.latest(true) && !d.unread() && h.unread==1);
  assert(h.erase(true,0) && !h.total && !h.latest(false));
  for(auto& item:original)
    if(item.first.find(".wav")!=std::string::npos || item.first.find(".msg")!=std::string::npos)
      assert(SD.files.at(item.first)->bytes==item.second);
  SD.files.clear();
}

void directDraftNavigation(){
  Box box;
  auto& d=box.home;
  d.record(10);
  const int id=d.draft()->message.id;
  d.browse(-1,20);
  assert(d.recording() && d.selected.slot==15 && d.draft()->message.id==id);
  assert(!strcmp(d.notice,"Release to finish"));
  char path[64];am1store::pathFor(id,path,sizeof(path));
  const uint8_t sample=42;
  const char* recordings[]={path,"/am1-box/old.part"};
  for(auto name:recordings)
    assert(SD.open(name,FILE_WRITE).write(&sample,1)==1);
  assert(d.finishRecording(800,path,810) && box.card.save(d));
  auto files=SD.files;
  d.browse(1,820);
  assert(!d.isContact() && d.drafts[15].state==am1::None && box.card.saveDiscardedDrafts(d));
  d.browse(-1,830);
  assert(d.selected.slot==15 && d.draft()->state==am1::None);
  for(auto& file:files)assert(SD.files.count(file.first));
  for(auto name:recordings)
    assert(SD.files.at(name)->bytes==std::vector<uint8_t>{sample});
  Box reboot;
  assert(reboot.home.draft()->state==am1::None);
  reboot.config(1,membership);
  auto& home=reboot.home;
  home.record(900);
  am1store::pathFor(home.draft()->message.id,path,sizeof(path));
  assert(home.finishRecording(800,path,1700));
  home.browse(1,1710);
  assert(home.selected.group() && home.drafts[15].state==am1::None);
  home.browse(-1,1720);
  assert(!home.selected.group() && home.draft()->state==am1::None);
  home.selectFirst();
  home.record(1800);
  am1store::pathFor(home.draft()->message.id,path,sizeof(path));
  assert(home.finishRecording(800,path,2600));
  assert(reboot.card.save(home));
  const auto writes=writeOperations;
  home.browse(0,2605);
  home.browse(-1,2610);
  assert(reboot.card.saveDiscardedDrafts(home) && writeOperations==writes);
  assert(home.selected.slot==0 && home.draft()->state==am1::DraftReady);
  home.view=am1::ContactSettings;home.listRow=0;home.click(2620);
  assert(home.draft()->state==am1::DraftReady);
  home.view=am1::ContactSettings;home.listRow=1;home.click(2630);
  assert(home.selected.slot==1 && home.drafts[0].state==am1::None);
  assert(reboot.card.saveDiscardedDrafts(home) && writeOperations>writes);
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
  d.browse(-1,820);
  assert(!d.selected.group() && d.groupDraft.state==am1::None);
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
  writeBudget=100;
  assert(!h.sent(id,2000) && afterRename.home.current()->id==id);
  writeBudget=-1;
  SD.opens.clear();
  assert(h.sent(id,2100) && h.rows==13 && h.total==13 && h.incoming==12);
  for(auto& item:SD.opens)assert(item.first.find(".msg")==std::string::npos);
  reads=readOperations;
  assert(h.select(0) && afterRename.home.groupDraft.state==am1::None);
  assert(h.latest(true)->id==100 && readOperations==reads);
  assert(h.latest(false)->id==111);
  SD.opens.clear();
  Box reboot;
  for(auto& item:SD.opens)assert(item.first.find(".msg")==std::string::npos);
  reads=readOperations;
  assert(reboot.history.select(0) && reboot.home.groupDraft.state==am1::None && readOperations==reads);
  assert(reboot.history.row(0)->id==id && readOperations>reads);
  assert(SD.files.at(path)->bytes==std::vector<uint8_t>{42});
  SD.files.clear();
}

void dialNotifications(){
  Box box;
  auto& d=box.home;
  d.contactCount=4;
  d.contactActive[0]=d.contactActive[2]=false;
  box.config(1,membership);
  for(int slot:{1,3,1,2}){
    am1::Message m={d.nextId++,0,1000,false,true,slot,false};
    snprintf(m.path,sizeof(m.path),"/am1-box/m-%048x.wav",m.id);
    assert(d.append(m));
  }
  assert(d.unread()==3 && d.newestIncoming()==102);
  assert(box.arrival(1) && box.arrival(2));
  assert(d.unread()==5 && d.newestIncoming()==105);
  d.selectFirst();
  int reachable=0;
  for(int slot:{1,3}){
    assert(!d.selected.group() && d.selected.slot==slot);
    reachable+=d.selectedUnread();
    d.browse(1,10);
  }
  assert(d.selected.group() && d.selected.slot==0);
  reachable+=d.selectedUnread();
  assert(reachable==d.unread());
  d.browse(1,11);assert(!d.isContact());
  d.browse(-3,12);assert(!d.selected.group() && d.selected.slot==1);
  d.play(20);assert(d.playbackId==100);
  d.audioProgress(1000,1020,true);assert(d.playbackId==102);
  d.audioProgress(1000,2020,true);assert(d.playback==am1::Idle);
  d.browse(1,2030);d.play(2040);assert(d.playbackId==101);
  d.audioProgress(1000,3040,true);
  assert(d.unread()==2 && d.unreadFor(2)==1);
  // A direct send and deletion must stay in slot 3 with group data present.
  d.record(3100);
  char path[64];am1store::pathFor(d.draft()->message.id,path,sizeof(path));
  SD.open(path,FILE_WRITE).close();
  assert(d.finishRecording(500,path,3600) && box.card.save(d));
  d.click(3601);
  assert(d.sendRequested && d.draft()->message.contact==3);
  int sent=d.draft()->message.id;
  assert(d.completeSend(3,sent,3602) && box.card.save(d));
  d.click(3603);
  assert(d.view==am1::History && d.selectedCount()==2 && d.current()->id==sent);
  d.click(3604);d.browse(1,3605);d.click(3606);
  assert(d.deleteRequested && d.deleteId==sent && box.card.eraseHistory(d,false,sent,3607));
  d.cancelDeletion();assert(d.selectedCount()==1 && d.unread()==2);
  d.record(3608);
  d.contactActive[1]=d.contactActive[3]=false;
  d.selectFirst();assert(d.selected.group());
  am1alert::Schedule alerts;
  alerts.observe(d,4000);
  assert(alerts.due(d,9000,false));
  alerts.attempted(9000);
  assert(!alerts.due(d,68999,false) && alerts.due(d,69000,false));
  d.tick(69000);assert(d.light(69000));
  box.config(2,nullptr);
  d.tick(70000);alerts.observe(d,70000);
  assert(!d.isContact() && !d.unread() && d.newestIncoming()==-1);
  assert(!d.lightCount && !d.light(70000) && !alerts.due(d,130000,false));
  d.wake(70001);d.browse(-1,70002);assert(!d.isContact());
  d.click(70003);d.settingsItem=4;d.click(70004);
  assert(d.view==am1::GroupSettings);d.click(70005);
  assert(d.view==am1::History && d.selectedCount()==2 && d.selectedUnread()==2);
  d.record(70006);assert(!d.isContact() && !d.unread());
  SD.files.clear();
}

void openGroups(am1::Experience& d){
  d.browse(200,1);assert(!d.isContact());
  d.click(2);assert(d.view==am1::SettingsMenu);
  const char* expected[]={"Volume","Wi-Fi","Disk","Contacts","Groups","AM-1 app","Back"};
  assert(d.lastSetting()==6);
  for(int i=0;i<=d.lastSetting();++i)assert(!strcmp(d.settings[i].label,expected[i]));
  d.browse(4,3);d.click(4);
  assert(d.view==am1::GroupSettings && !d.listRow);
}

void playAndDelete(Box& box,int id){
  auto& d=box.home;
  assert(d.current() && d.current()->id==id);
  d.play(100);
  assert(d.playback==am1::Playing && d.playbackId==id);
  d.audioProgress(1100,1200,true);
  assert(d.playback==am1::Idle && d.current()->listened);
  d.click(1201);
  assert(d.view==am1::DeleteConfirm && d.deleteId==id && !d.deleteRequested);
  d.browse(1,1202);d.click(1203);
  assert(d.deleteRequested && box.history.erase(false,d.deleteId));
  d.cancelDeletion();
  assert(d.view==am1::History && !d.find(id));
}

void checkSettingsFrame(am1::Experience frame){
  frame.freeze();
  GFXcanvas16 full(320,240);
  DisplayCanvas band;
  ContactSettingsUI list(full),stripes(band);
  if(frame.threadList()){
    list.capture(frame);stripes.capture(frame);
    list.draw(0,240,false);
  }else ContactsUI(full).draw(frame,0,true,true);
  const auto reads=readOperations;
  for(int y=0;y<240;y+=DisplayCanvas::bandRows){
    band.beginBand(y);
    if(frame.threadList())stripes.draw(y,y+DisplayCanvas::bandRows,false);
    else ContactsUI(band).draw(frame,0,true,true,"","","",y,y+DisplayCanvas::bandRows);
    assert(!memcmp(full.getBuffer()+320*y,band.getBuffer(),320*DisplayCanvas::bandRows*sizeof(uint16_t)));
  }
  assert(readOperations==reads);
}

void settingsHistory(){
  Box box;
  box.config(1,membership);
  auto& d=box.home;
  assert(box.arrival(1) && box.arrival(2) && d.unread()==2);
  d.health=am1::Offline;
  openGroups(d);
  assert(d.listCount()==1 && d.listItem(0).onDial && !d.listItem(0).muted);
  d.click(5);
  assert(d.view==am1::History && d.onMuteRow() && !strcmp(d.muteLabel(),"Mute group"));
  checkSettingsFrame(d);
  assert(box.arrival(3) && d.onMuteRow() && !d.current());
  d.play(6);assert(d.playback==am1::Idle);
  writeBudget=25;d.click(7);writeBudget=-1;
  assert(!strcmp(d.notice,"Mute save failed") && !d.muted && d.unread()==3);
  d.click(8);
  assert(d.onMuteRow() && !strcmp(d.muteLabel(),"Unmute group") && !d.unread());
  auto pending=*box.book.get(0);
  assert(pending.pending && pending.muted && d.selectedUnread()==3);

  Box reboot;
  auto& home=reboot.home;
  home.health=am1::Offline;
  openGroups(home);
  checkSettingsFrame(home);
  char label[32];
  ContactSettingsUI::label(label,home.listItem(0));
  assert(!strcmp(label,"Muted Sibs") && !home.unread());
  assert(reboot.book.get(0)->pending && !strcmp(reboot.book.get(0)->key,pending.key));
  home.click(10);assert(!strcmp(home.muteLabel(),"Unmute group"));
  checkSettingsFrame(home);
  home.click(11);assert(!home.muted && !home.unread() && reboot.book.get(0)->pending);
  assert(reboot.arrival(4) && home.unread()==1 && home.onMuteRow());
  home.browse(1,12);assert(home.current()->id==103);
  home.browse(1,13);assert(home.current()->id==102);
  home.browse(-1,14);playAndDelete(reboot,103);
  assert(home.selectedCount()==3 && home.current()->id==102 && !home.unread());
  home.record(1300);assert(home.view==am1::GroupSettings && home.listRow==0);

  Box left;
  auto& saved=left.home;
  assert(!left.book.get(0)->muted && !saved.unread());
  assert(left.book.startSnapshot(2));
  auto other=*left.book.get(0);
  other.groupId[0]='a';strcpy(other.name,"Other");
  assert(left.book.stage(other,0) && left.book.finishSnapshot(saved,0) && left.history.refresh());
  saved.browse(1,1);assert(saved.selected.group() && saved.selected.slot==1);
  openGroups(saved);
  assert(saved.listCount()==2 && saved.listItem(1).onDial);
  ContactSettingsUI::label(label,saved.listItem(0));
  assert(!strcmp(label,"~ Sibs") && !saved.listItem(0).canSend);
  checkSettingsFrame(saved);
  saved.click(20);saved.browse(-1,21);
  checkSettingsFrame(saved);
  assert(saved.view==am1::History && !saved.onMuteRow() && !saved.canSend());
  assert(saved.current()->id==102 && !saved.sendRequested);
  saved.browse(1,22);playAndDelete(left,101);
  assert(saved.selectedCount()==2 && saved.current()->id==100);
  saved.record(1400);assert(saved.view==am1::GroupSettings);
  saved.browse(1,1401);saved.click(1402);assert(saved.onMuteRow());
  left.config(3,nullptr);
  assert(!saved.onMuteRow() && !saved.canSend() && !saved.current());
  saved.record(1403);assert(saved.view==am1::GroupSettings && saved.listRow==1);
  saved.browse(1,1404);saved.click(1405);
  assert(saved.view==am1::SettingsMenu && saved.settingsItem==4);
  saved.browse(-1,1406);saved.click(1407);saved.click(1408);
  assert(saved.view==am1::History && !saved.selected.group() && !saved.onMuteRow());
  SD.files.clear();
  std::cout<<"Settings lists, offline mute reboot, active and left group play/delete and Back passed\n";
}

int main(){
  directDraftNavigation();
  settingsHistory();
  dialNotifications();
  fullGroupBook();
  cachedCards();
  draftRecovery();
  damagedHistory(false);
  damagedHistory(true);
  interruptedGroupPublish();
  importedSentDraft();
  interruptedAppend();
  rebuildReceipts();
  catalogDamage();
  Box box;auto& d=box.home;
  assert(d.lastSetting()==6);
  box.config(1,membership);
  assert(d.lastSetting()==6);
  for(int i=0;i<3;i++){
    am1::Message m={d.nextId++,0,1000,false,true,15,false};
    snprintf(m.path,sizeof(m.path),"/am1-box/m-%048x.wav",i+1);assert(d.append(m));
  }
  am1alert::Schedule alerts;
  alerts.observe(d,100);alerts.attempted(6000);
  d.view=am1::SettingsMenu;d.settingsItem=4;d.click(6100);assert(d.view==am1::GroupSettings);
  d.click(6150);assert(d.onMuteRow());d.click(6200);assert(d.muted);
  d.record(6300);d.record(6350);d.record(6400);assert(d.view==am1::Contacts);
  d.browse(-2,6401);assert(d.selected.slot==15);
  for(int i=0;i<14;i++)assert(box.arrival(i));
  assert(box.arrival(8));
  alerts.observe(d,6500);
  assert(!alerts.due(d,12500,false) && d.unread()==3 && d.lightCount==3);
  d.play(13000);
  for(int i=0;i<3;i++){assert(d.current()->contact==15);d.audioProgress(1000,14000+i*1000,true);}
  assert(d.playback==am1::Idle && d.unread()==0);
  d.browse(1,18000);assert(d.selected.group() && d.selectedUnread()==14);
  auto recent=d.current();assert(recent);
  SD.opens.clear();
  for(int i=0;i<100;i++){auto screen=d;screen.freeze();assert(screen.current()->id==recent->id);}
  assert(SD.opens.empty());
  d.play(18001);assert(d.playback==am1::Playing && d.playbackId==recent->id);
  d.click(18002);assert(d.view==am1::History);
  auto frozen=d;frozen.freeze();
  assert(frozen.unread()==0 && frozen.selectedUnread()==14 && std::string(frozen.groupSender)=="Aunt Jeanne");
  d.browse(1,18003);
  const int selectedGroupMessage=box.history.row(1)->id;
  d.play(18004);
  assert(d.playbackId==selectedGroupMessage);
  d.audioProgress(1100,20000,true);
  assert(d.playback==am1::Idle && d.selectedUnread()==13);
  assert(box.book.toggle(0,d) && box.history.refresh());
  Box after;after.config(2,membership);
  assert(after.home.unread()==0 && after.history.select(0) && after.home.selectedUnread()==13);
  const int oldest=after.home.nextId;
  assert(after.arrival(15) && after.arrival(16) && after.arrival(17));
  assert(after.home.unread()==3 && after.home.selectedUnread()==16);
  after.home.play(22000);
  for(int offset=0;offset<3;++offset){
    assert(after.home.playback==am1::Playing && after.home.playbackId==oldest+offset);
    after.home.audioProgress(1100,23100+offset*1100,true);
  }
  assert(after.home.playback==am1::Idle && after.home.unread()==0 && after.home.selectedUnread()==13);
  after.home.play(25400);
  assert(after.home.playback==am1::Playing && after.home.playbackId==oldest+2);
  after.home.record(26000);char path[64];
  am1store::pathFor(after.home.groupDraft.message.id,path,sizeof(path));
  SD.open(path,FILE_WRITE).close();
  assert(after.home.finishRecording(1200,path,27300) && after.card.save(after.home) && after.history.saveDraft());
  Box reboot;reboot.config(3,membership);assert(reboot.history.select(0));
  assert(reboot.home.draft()->state==am1::DraftReady);
  reboot.config(4,nullptr);assert(!reboot.home.selected.group() && reboot.history.rows==17);
  reboot.config(5,"bbbbbbbb-1234-4123-8123-123456789000");
  assert(reboot.history.select(0) && reboot.home.draft()->state==am1::None && !reboot.arrival(99));
  assert(reboot.home.unread()==0 && reboot.home.selectedUnread()==13);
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
  alone.home.browse(-1,10);assert(alone.home.selected.group());
  alone.home.record(20);assert(alone.home.recording());
  auto id=alone.home.draft()->message.id;am1store::pathFor(id,path,sizeof(path));
  assert(alone.home.finishRecording(850,path,870));
  assert(alone.card.save(alone.home) && alone.history.saveDraft());
  alone.home.click(880);assert(alone.home.sendRequested && alone.home.selected.group());
  assert(alone.history.sent(id,900));
  assert(alone.history.row(0)->outgoing && std::string(alone.history.sender())=="You");
  alone.config(2,nullptr);alone.home.record(950);assert(!alone.home.recording());
  assert(alone.history.row(0)->id==id);
  std::cout<<"Full direct card, muted arrivals, manual history, cutoff, reboot and rejoin passed\n";
}
