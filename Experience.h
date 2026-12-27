#pragma once
#include <stdint.h>
#include <cstring>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
namespace am1 {
enum Health { Ready, Offline, Full, Missing, Suspended };
enum Playback { Idle, Playing, Paused };
enum View { Contacts, History, SettingsMenu, VolumeEdit, WiFiSettings, DeleteConfirm, ClearConfirm, DiskMenu, USBExport, ContactSettings, AppLinkSettings, ResetWarning, GroupSettings, GroupArchives };
enum DraftState { None, Recording, DraftReady };
inline int volumeGainMillionths(int percent) {
  int p=std::max(0,std::min(100,percent));return p*p*p;
}
inline int16_t scaleVolume(int16_t sample,int percent) {
  return int16_t(int64_t(sample)*volumeGainMillionths(percent)/1000000);
}
struct Message { int id=0,sample=0;uint32_t duration=0;bool listened=false,incoming=false;int contact=0;bool outgoing=false; char path[64]={}; uint32_t eventTime=0; };
// Disk-backed history; RAM-only fixtures and the old manifest use the legacy array.
struct HistoryStore {
 virtual ~HistoryStore()=default;
 virtual int size()const=0;
 virtual int unreadCount()const=0;
 virtual int receivedCount()const=0;
 virtual int newestIncoming()const=0;
 virtual Message* at(int row)=0;
 virtual Message* byId(int id)=0;
 virtual Message* byPath(const char* path)=0;
 // Unread-only playback uses arrival order. Unrestricted lookup returns the latest.
 virtual Message* latestReceived(bool unreadOnly=false,int contact=-1)=0;
 virtual int countFor(int contact) {int n=0;for(int i=0;i<size();i++){auto m=at(i);if(m && m->contact==contact)n++;}return n;}
 virtual int receivedFor(int contact,bool unreadOnly=false){int n=0;for(int i=0;i<size();i++){auto m=at(i);if(m && m->contact==contact && !m->outgoing && (!unreadOnly || !m->listened))n++;}return n;}
 virtual Message* atContact(int contact,int row){for(int i=0;i<size();i++){auto m=at(i);if(m && m->contact==contact && row--==0)return m;}return nullptr;}
 virtual int activeUnread(const bool* active,int capacity){int n=0;for(int i=0;i<capacity;i++)if(active[i])n+=receivedFor(i,true);return n;}
 virtual bool add(const Message& m)=0;
 virtual bool heard(int id)=0;
};
struct Draft { DraftState state=None;Message message;uint32_t started=0; };
// Only the focused group occupies a draft and playback window in RAM.
// Its index is independent of all legacy card slots.
struct GroupInbox {
  int ambient=0,newest=-1,total=0,active=0,archives=0;
  int rows=0,incoming=0,unread=0;
  virtual Message* row(int position)=0;
  virtual Message* latest(bool eligibleUnread)=0;
  virtual Message* byId(int id)=0;
  virtual bool markHeard(int id)=0;
  virtual const char* sender()const=0;
};
struct Experience {
  GroupInbox* groups=nullptr;
  int groupIndex=-1,groupRow=0;
  char groupName[65]{},groupId[37]{},groupSender[97]{};
  bool muted=false,groupSend=false,offline=false;
  Draft groupDraft;
  bool inGroup()const{return groupIndex>=0;}
  bool readOnlyGroup()const{return inGroup() && !groupSend;}
  bool groupDraftOpensHistory()const{return inGroup() && (!groupSend || offline);}
  int lastSetting()const{return 5+(groups && groups->active)+(groups && groups->archives);}
  bool muteSetting()const{return settingsItem==5 && groups && groups->active;}
  bool groupMenu()const{return view==GroupSettings || view==GroupArchives;}
  void exitGroup(){groupIndex=-1;groupDraft={};stop();}

  static constexpr int legacyCapacity=24,contactCapacity=16;
  int contactCount=1;bool contactActive[contactCapacity+1]={true};
  const char* names[contactCapacity+1]={"Contact"};
  uint32_t durations[contactCapacity]={0};
  Message messages[legacyCapacity];Draft drafts[contactCapacity];
  HistoryStore* history=nullptr;
  bool frozen=false,hasFrozenCurrent=false,hasFrozenHistory=false;
  Message frozenCurrent,frozenHistory;
  int frozenUnread=0,frozenReceived=0,frozenContactCount=0,frozenContactNew=0,frozenContactReceived=0;char frozenName[25]={};
  uint64_t diskFree=0,diskTotal=0;
  void freeze(){
    auto m=awake?current():nullptr;hasFrozenCurrent=m;if(m)frozenCurrent=*m;
    auto h=awake && view==History?historyAt(selectedContact,historyRow):nullptr;hasFrozenHistory=h;if(h)frozenHistory=*h;
    frozenUnread=unread();frozenReceived=received();frozenContactCount=historyCount(selectedContact);frozenContactNew=unreadFor(selectedContact);frozenContactReceived=receivedFor(selectedContact);
    if(inGroup()){names[contactCapacity]=groupName;snprintf(groupSender,sizeof(groupSender),"%s",groups->sender());}
    else if(isContact()){snprintf(frozenName,sizeof(frozenName),"%s",names[selectedContact]?names[selectedContact]:"Contact");names[selectedContact]=frozenName;}frozen=true;
  }
  int received()const{if(frozen)return frozenReceived;if(history)return history->receivedCount();int n=0;for(int i=0;i<count;i++)n+=!messages[i].outgoing;return n;}
  int newestIncoming()const{if(history)return std::max(history->newestIncoming(),groups?groups->newest:-1);int id=-1;for(int i=0;i<count;i++)if(!messages[i].outgoing && messages[i].path[0])id=std::max(id,messages[i].id);return id;}
  int count=0,selectedContact=0,historyRow=0,nextId=100,playbackId=-1,settingsItem=0,volumePercent=50;
  Health health=Ready;Playback playback=Idle;View view=Contacts;
  bool awake=true,externalAudio=true;
  int diskItem=0;bool usbRequested=false;
  bool deleteRequested=false;int confirmChoice=0,deleteId=-1;
  bool confirmingDeletion() const {return view==DeleteConfirm || view==ClearConfirm;}
  void cancelDeletion(){view=view==ClearConfirm?DiskMenu:History;confirmChoice=0;deleteRequested=false;deleteId=-1;}
  bool finishRequested=false,saving=false;
  bool sendRequested=false,sending=false;
  int sendPercent=0;const char* sendPhase="";
  uint32_t recordedMs=0; int micLevel=0; bool micClipped=false;
  uint32_t position=0,lastTick=0,lastInteraction=0,noticeStart=0,lightStart=0;
  const char* notice="";int lightCount=0,callPhase=0,caller=0;
  uint32_t callSince=0,callDuration=0;
  const char* callStatus="No active call";
  bool isContact() const {return inGroup() || (selectedContact>=0 && selectedContact<contactCount);}
  Draft* draft() {return inGroup()?&groupDraft:isContact()?&drafts[selectedContact]:nullptr;}
  bool recording() const {if(groupDraft.state==Recording)return true;for(auto &d:drafts) if(d.state==Recording)return true;return false;}
  int historyCount(int contact) const {if(frozen)return frozenContactCount;if(inGroup() && contact==contactCapacity)return groups->rows;if(history)return history->countFor(contact);int n=0;for(int i=0;i<count;i++)n+=messages[i].contact==contact;return n;}
  Message* historyAt(int contact,int row) {
    if(frozen)return hasFrozenHistory?&frozenHistory:nullptr;
    if(inGroup() && contact==contactCapacity)return groups->row(row);if(history)return history->atContact(contact,row);
    for(int i=0;i<count;i++)if(messages[i].contact==contact && row--==0)return &messages[i];return nullptr;
  }
  Message* latest(int contact) {if(inGroup() && contact==contactCapacity)return groups->latest(false);if(history)return history->latestReceived(false,contact);for(int i=0;i<count;i++)if(messages[i].contact==contact && !messages[i].outgoing)return &messages[i];return nullptr;}
  Message* oldestUnheardForSelectedContact() {
    if(inGroup())return groups->latest(true);
    if(history)return history->latestReceived(true,selectedContact);
    for(int i=count-1;i>=0;--i){
      auto& message=messages[i];
      if(message.contact==selectedContact && !message.outgoing && !message.listened)return &message;
    }
    return nullptr;
  }
  Message* find(int id) {
    if(inGroup())return groupDraft.state==DraftReady && groupDraft.message.id==id?&groupDraft.message:groups->byId(id);
    for(auto &d:drafts)if(d.state==DraftReady && d.message.id==id)return &d.message;
    if(history)return history->byId(id);
    for(int i=0;i<count;i++)if(messages[i].id==id)return &messages[i];return nullptr;
  }
  Message* current() {
    if(frozen)return hasFrozenCurrent?&frozenCurrent:nullptr;
    if(recording() || !isContact() || (view!=Contacts && view!=History))return nullptr;
    if(playback!=Idle && playbackId>=0) {auto m=find(playbackId);if(m)return m;}
    if(view==History)return historyAt(selectedContact,historyRow);
    auto d=draft();return d && d->state==DraftReady?&d->message:latest(selectedContact);
  }
  int unread() const {if(frozen)return frozenUnread;if(history)return history->activeUnread(contactActive,contactCount)+(groups?groups->ambient:0);int n=groups?groups->ambient:0;for(int i=0;i<count;i++)n+=contactActive[messages[i].contact] && !messages[i].outgoing && !messages[i].listened;return n;}
  int receivedFor(int contact) const {if(frozen)return frozenContactReceived;if(inGroup() && contact==contactCapacity)return groups->incoming;if(history)return history->receivedFor(contact);int n=0;for(int i=0;i<count;i++)n+=messages[i].contact==contact && !messages[i].outgoing;return n;}
  int unreadFor(int contact) const {if(frozen)return frozenContactNew;if(inGroup() && contact==contactCapacity)return groups->unread;if(history)return history->receivedFor(contact,true);int n=0;for(int i=0;i<count;i++)n+=messages[i].contact==contact && !messages[i].outgoing && !messages[i].listened;return n;}
  void selectFirst(){if(inGroup())exitGroup();selectedContact=0;while(selectedContact<contactCount && !contactActive[selectedContact])++selectedContact;}
  void notify(const char* text,uint32_t now) {notice=text;noticeStart=now;}
  void stop() {playback=Idle;position=0;playbackId=-1;}
  void reset(int n,Health h,uint32_t now) {
    history=nullptr;frozen=false;count=0;health=h; // Cloud firmware never seeds demo messages.
    for(int i=0;i<count;i++)messages[i]={i,i%contactCount,durations[i%contactCount],n<10 && i==2,false,i%contactCount,false};
    for(auto &d:drafts)d=Draft{};
    selectedContact=historyRow=settingsItem=diskItem=0;usbRequested=false;view=Contacts;nextId=100;stop();awake=true;deleteRequested=false;confirmChoice=0;deleteId=-1;sendRequested=sending=false;
    lastTick=lastInteraction=lightStart=now;lightCount=unread();notice="";callPhase=0;callStatus="No active call";
  }
  void wake(uint32_t now) {awake=true;lastInteraction=now;notice="";}
  void sleep() {if(recording() || view==USBExport)return;if(confirmingDeletion())cancelDeletion();stop();awake=false;}
  void browse(int delta,uint32_t now) {
    bool asleep=!awake;wake(now);if(asleep)return;
    if(recording()) {notify("Release to finish",now);return;}
    if(confirmingDeletion()){confirmChoice=std::max(0,std::min(1,confirmChoice+delta));return;}
    if(view==DiskMenu){diskItem=std::max(0,std::min(3,diskItem+delta));return;}
    if(view==USBExport)return;
    if(view==VolumeEdit) {volumePercent=std::max(0,std::min(100,volumePercent+delta*5));return;}
    if(view==SettingsMenu) {settingsItem=std::max(0,std::min(lastSetting(),settingsItem+delta));return;}
    if(view==WiFiSettings || view==ContactSettings || view==AppLinkSettings)return;
    stop();
    if(view==History)historyRow=std::max(0,std::min(std::max(0,historyCount(selectedContact)-1),historyRow+delta));
    else{int step=delta<0?-1:1;for(int move=0;move<std::abs(delta);++move){int next=selectedContact+step;while(next>=0 && next<contactCount && !contactActive[next])next+=step;if(next<0 || next>contactCount)break;selectedContact=next;}}
  }
  bool append(Message message) {
    if(history){
      int before=count;bool ok=history->add(message);count=history->size();
      if(ok && count>before && view==History && before>0 && message.contact==selectedContact)++historyRow;
      return ok;
    }
    if(count>=legacyCapacity)return false;
    // Preserve the focused history entry when a new item arrives at the front.
    if(view==History && message.contact==selectedContact && historyCount(selectedContact)>0)++historyRow;
    for(int i=count;i>0;i--)messages[i]=messages[i-1];messages[0]=message;++count;return true;
  }
  void click(uint32_t now) {
    bool asleep=!awake;wake(now);if(asleep)return;
    if(recording()){notify("Release to finish",now);return;}
    if(confirmingDeletion()){if(confirmChoice==1)deleteRequested=true;else cancelDeletion();return;}
    if(view==USBExport)return;
    if(view==DiskMenu){
      if(diskItem==0){usbRequested=true;return;}
      if(diskItem==2){view=ResetWarning;return;}
      if(diskItem==3){view=SettingsMenu;return;}
      if(!count && !(groups && groups->total)){notify("History is empty",now);return;}stop();confirmChoice=0;view=ClearConfirm;return;
    }
    if(view==VolumeEdit || view==AppLinkSettings){view=SettingsMenu;return;}
    if(view==SettingsMenu){
      if(settingsItem>=5 && settingsItem<lastSetting()){view=muteSetting()?GroupSettings:GroupArchives;groupRow=0;return;}
      if(settingsItem==2){stop();diskItem=0;view=DiskMenu;return;}
      view=settingsItem==0?VolumeEdit:settingsItem==1?WiFiSettings:settingsItem==3?ContactSettings:settingsItem==4?AppLinkSettings:Contacts;return;
    }
    if(view==WiFiSettings || view==ContactSettings)return;
    if(view==History){auto item=historyAt(selectedContact,historyRow);if(!item){view=Contacts;if(!contactActive[selectedContact])selectFirst();return;}deleteId=item->id;stop();confirmChoice=0;view=DeleteConfirm;return;}
    if(!isContact()){stop();view=SettingsMenu;settingsItem=0;return;}
    auto d=draft();
    if(d->state==DraftReady && !groupDraftOpensHistory()) {
      if(!contactActive[selectedContact]){notify("Could not deliver",now);return;}
      if(health!=Ready){notify("Send unavailable",now);return;}
      if(!history && count>=legacyCapacity){notify("History full",now);return;}
      stop();sendRequested=true;return; // Controller must receive a durable server receipt first.
    }
    stop();historyRow=0;view=History;
  }
  bool completeSend(int contact,int id,uint32_t now){
    if(contact<0 || contact>=contactCount || (!history && count>=legacyCapacity))return false;
    auto& d=drafts[contact];
    if(d.state!=DraftReady || d.message.id!=id)return false;
    Message sent=d.message;sent.outgoing=true;sent.listened=true;sent.incoming=true;
    stop();if(!append(sent))return false;d.state=None;sendRequested=false;
    notify("Queued for other box",now);lastInteraction=now;return true;
  }
  void record(uint32_t now) {
    wake(now);
    if(confirmingDeletion()){cancelDeletion();return;}
    if(view==USBExport)return;
    if(view==DiskMenu){view=SettingsMenu;return;}
    if(view==History){stop();view=Contacts;if(!contactActive[selectedContact])selectFirst();return;} // Back only; never starts recording here.
    if(view==VolumeEdit || view==AppLinkSettings){view=SettingsMenu;return;}
    if(view==SettingsMenu){view=Contacts;return;}
    if(view!=Contacts || !isContact() || !contactActive[selectedContact] || readOnlyGroup())return;
    auto d=draft();
    if(d->state==Recording){finishRequested=true;return;}
    if(health==Missing || health==Full){notify("Storage unavailable",now);return;}
    stop();d->state=Recording;d->started=now;finishRequested=false;recordedMs=0;micLevel=0;micClipped=false;
    d->message={nextId++,selectedContact,0,true,true,selectedContact,true};
  }
  // Capture is completed by the hardware controller only after a WAV is saved.
  bool finishRecording(uint32_t duration,const char* path,uint32_t now) {
    auto d=draft();if(!d || d->state!=Recording || duration<500 || !path || !path[0] || strlen(path)>=sizeof(d->message.path))return false;
    d->message.duration=duration;strcpy(d->message.path,path);d->state=DraftReady;
    finishRequested=false;saving=false;lastInteraction=now;notify("Recording saved",now);return true;
  }
  void play(uint32_t now) {
    wake(now);if(view==AppLinkSettings)return;
    if(recording()){notify("Release to finish",now);return;}
    const bool startingInbox=playback==Idle && view==Contacts && isContact() && draft()->state==None;
    Message* m=nullptr;
    if(startingInbox && inGroup()){
      m=oldestUnheardForSelectedContact();
      if(!m){notify("Open group history",now);return;}
    }
    if(health==Missing){notify("Insert SD card",now);return;}
    if(confirmingDeletion())return;
    if(!m)m=startingInbox && unreadFor(selectedContact)>0 ? oldestUnheardForSelectedContact():current();
    if(!m){notify("No messages yet",now);return;}
    if(playbackId!=m->id || position>=m->duration)position=0;
    playbackId=m->id;playback=playback==Playing?Paused:Playing;
  }
  void audioProgress(uint32_t value,uint32_t now,bool ended=false) {
    auto m=current();if(!m || playback!=Playing)return;
    const int finishedId=m->id;const uint32_t finishedDuration=m->duration;
    position=std::min(value,m->duration);
    uint32_t threshold=std::min(m->duration,std::max(uint32_t(10000),m->duration/2));
    if(position>=threshold && !m->listened){if(inGroup()?groups->markHeard(m->id):!history || history->heard(m->id))m->listened=true;else notify("Heard save failed",now);}
    if(ended || position>=m->duration){
      if(!m->listened && (inGroup()?groups->markHeard(m->id):!history || history->heard(m->id)))m->listened=true;
      // Only contact playback continues; history and draft previews are single-message.
      if(view==Contacts && draft() && draft()->state==None){
        auto next=oldestUnheardForSelectedContact();
        if(next && next->id!=finishedId){
          playbackId=next->id;position=0;lastInteraction=now;return;
        }
      }
      position=finishedDuration;playback=Idle;lastInteraction=now;notify("Playback finished",now);
    }
  }
  void tick(uint32_t now) {
    uint32_t elapsed=now-lastTick;lastTick=now;
    if(notice[0] && now-noticeStart>=2200)notice="";
    if(!externalAudio)audioProgress(position+elapsed,now);
    // Recorder owns the duration limit; never substitute sample audio.
    if(awake && playback!=Playing && !recording() && !sending && now-lastInteraction>=60000)sleep();
    uint32_t cycle=lightCount>=10?3800:lightCount*600+2000;
    if(now-lightStart>=cycle){lightCount=unread();lightStart=now;}
  }
  bool light(uint32_t now) const {
    if(health==Missing || !lightCount)return false;uint32_t t=now-lightStart;
    return lightCount>=10?t<600 || (t>=900 && t<1500):t<uint32_t(lightCount*600) && t%600<300;
  }
};
}
