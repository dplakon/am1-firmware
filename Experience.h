#pragma once
#include <stdint.h>
#include <cstring>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
namespace am1 {
enum Health { Ready, Offline, Full, Missing, Suspended };
enum Playback { Idle, Playing, Paused };
enum View { Contacts, History, SettingsMenu, VolumeEdit, WiFiSettings, DeleteConfirm, ClearConfirm, DiskMenu, USBExport, ContactSettings, AppLinkSettings, ResetWarning, GroupSettings };
enum DraftState { None, Recording, DraftReady };
inline int volumeGainMillionths(int percent) {
  int p=std::max(0,std::min(100,percent));return p*p*p;
}
inline int16_t scaleVolume(int16_t sample,int percent) {
  return int16_t(int64_t(sample)*volumeGainMillionths(percent)/1000000);
}
struct Message { int id=0,sample=0;uint32_t duration=0;bool listened=false,incoming=false;int contact=0;bool outgoing=false; char path[64]={}; uint32_t eventTime=0; };
// Disk-backed history; RAM-only fixtures and the old manifest use the legacy array.
struct ThreadHistory {
 virtual Message* atContact(int slot,int row)=0;
 // Unread-only playback uses arrival order. Unrestricted lookup returns the latest.
 virtual Message* latestReceived(bool unreadOnly,int slot)=0;
 virtual Message* byId(int id)=0;
 virtual bool heard(int id)=0;
 virtual void rememberPlayback(int){}
};
struct HistoryStore : ThreadHistory {
 virtual ~HistoryStore()=default;
 virtual int size()const=0;
 virtual int unreadCount()const=0;
 virtual int receivedCount()const=0;
 virtual int newestFor(int contact)const=0;
 virtual Message* at(int row)=0;
 virtual Message* byPath(const char* path)=0;
 virtual int countFor(int contact) {int n=0;for(int i=0;i<size();i++){auto m=at(i);if(m && m->contact==contact)n++;}return n;}
 virtual int receivedFor(int contact,bool unreadOnly=false){int n=0;for(int i=0;i<size();i++){auto m=at(i);if(m && m->contact==contact && !m->outgoing && (!unreadOnly || !m->listened))n++;}return n;}
 Message* atContact(int contact,int row) override{for(int i=0;i<size();i++){auto m=at(i);if(m && m->contact==contact && row--==0)return m;}return nullptr;}
 virtual bool add(const Message& m)=0;
};
struct Draft { DraftState state=None;Message message;uint32_t started=0; };
enum class ThreadKind : uint8_t { Direct, Group };
struct ThreadRef {
  ThreadKind kind=ThreadKind::Direct;
  uint8_t slot=0;
  bool group()const{return kind==ThreadKind::Group;}
};
static_assert(sizeof(ThreadRef)==2);
struct ThreadInfo {
  ThreadRef ref;
  const char* name;
  bool onDial,canSend,muted;
};
struct Notifications {
  int unread=0,newest=-1;
};

// Only the focused group occupies a draft and playback window in RAM.
// Its index is independent of all legacy card slots.
struct ThreadDirectory : ThreadHistory {
  int total=0;
  int rows=0,incoming=0,unread=0;
  virtual int slots()const=0;
  virtual ThreadInfo info(ThreadRef ref)const=0;
  virtual Notifications notifications(int slot)const=0;
  virtual bool select(int slot)=0;
  virtual bool toggleMute(int slot)=0;
  virtual const char* sender()const=0;
};
struct Experience {
  ThreadDirectory* groups=nullptr;
  ThreadRef selected;
  int listRow=0;
  char groupName[65]{},groupId[37]{},groupSender[97]{};
  bool muted=false,frozenCanSend=false,fromGroups=false;
  Draft groupDraft;
  struct Setting { const char* label; View destination; };
  static constexpr Setting settings[]={
    {"Volume",VolumeEdit},{"Wi-Fi",WiFiSettings},{"Disk",DiskMenu},
    {"Contacts",ContactSettings},{"Groups",GroupSettings},{"AM-1 app",AppLinkSettings},{"Back",Contacts}
  };
  static constexpr int lastSetting(){return sizeof(settings)/sizeof(*settings)-1;}
  bool threadList()const{return view==ContactSettings || view==GroupSettings;}
  int listCount()const{return view==ContactSettings?contactCount:groups?groups->slots():0;}
  ThreadInfo listItem(int row)const{
    return threadInfo({view==GroupSettings?ThreadKind::Group:ThreadKind::Direct,uint8_t(row)});
  }
  // Keep message positions zero-based, including while deliveries arrive.
  static constexpr int muteRow=-1;
  bool onMuteRow()const{return fromGroups && historyRow==muteRow;}
  const char* muteLabel()const{return muted?"Unmute group":"Mute group";}
  int firstHistoryRow()const{return fromGroups && onDial(selected)?muteRow:0;}
  void openListItem(uint32_t now){
    if(listRow>=listCount()){view=SettingsMenu;return;}
    const auto ref=listItem(listRow).ref;
    const auto previous=selected;
    if(!selectThread(ref,now))return;
    clearDepartedDraft(previous);
    fromGroups=ref.group();
    historyRow=firstHistoryRow();
    view=History;
  }
  void leaveHistory(){
    stop();
    if(fromGroups){
      fromGroups=false;
      selectDirect(contactCount);
      view=GroupSettings;
    }else{
      view=Contacts;
      if(!onDial(selected))selectFirst();
    }
  }
  static constexpr int legacyCapacity=24,contactCapacity=16;
  int contactCount=1;bool contactActive[contactCapacity]={true};
  const char* names[contactCapacity]={"Contact"};
  uint32_t durations[contactCapacity]={0};
  Message messages[legacyCapacity];Draft drafts[contactCapacity];
  HistoryStore* history=nullptr;
  bool frozen=false,hasFrozenCurrent=false,hasFrozenHistory=false;
  Message frozenCurrent,frozenHistory;
  int frozenUnread=0,frozenReceived=0,frozenContactCount=0,frozenContactNew=0,frozenContactReceived=0;char frozenName[25]={};
  uint64_t diskFree=0,diskTotal=0;
  void freeze(){
    auto m=awake?current():nullptr;hasFrozenCurrent=m;if(m)frozenCurrent=*m;
    auto h=awake && view==History?selectedRow(historyRow):nullptr;hasFrozenHistory=h;if(h)frozenHistory=*h;
    frozenUnread=unread();frozenReceived=received();frozenContactCount=selectedCount();frozenContactNew=selectedUnread();frozenContactReceived=selectedReceived();
    frozenCanSend=canSend();
    if(selected.group()){snprintf(groupSender,sizeof(groupSender),"%s",groups->sender());}
    else if(isContact())snprintf(frozenName,sizeof(frozenName),"%s",selectedName());
    frozen=true;
  }
  int received()const{if(frozen)return frozenReceived;if(history)return history->receivedCount();int n=0;for(int i=0;i<count;i++)n+=!messages[i].outgoing;return n;}
  int count=0,historyRow=0,nextId=100,playbackId=-1,settingsItem=0,volumePercent=50;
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
  // The direct end position (contactCount) represents the Settings tile.
  bool isContact()const{return selected.group() || selected.slot<contactCount;}
  Draft* draft(){return selected.group()?&groupDraft:isContact()?&drafts[selected.slot]:nullptr;}
  ThreadInfo threadInfo(ThreadRef ref)const{
    if(ref.group())return groups?groups->info(ref):ThreadInfo{ref,"",false,false,false};
    const bool active=ref.slot<contactCount && contactActive[ref.slot];
    const char* name=ref.slot<contactCount?names[ref.slot]:nullptr;
    return {ref,name?name:"Contact",active,active,false};
  }
  bool onDial(ThreadRef ref)const{return threadInfo(ref).onDial;}
  bool canSend()const{return frozen?frozenCanSend:threadInfo(selected).canSend;}
  const char* selectedName()const{
    if(frozen)return selected.group()?groupName:frozenName;
    return threadInfo(selected).name;
  }

  // Positions are transient. Settings follows the last group and is never a thread.
  int settingsPosition()const{return contactCount+(groups?groups->slots():0);}
  ThreadRef threadAt(int position)const{
    if(position<contactCount)return {ThreadKind::Direct,uint8_t(position)};
    return {ThreadKind::Group,uint8_t(position-contactCount)};
  }
  int dialPosition()const{
    if(!isContact())return settingsPosition();
    return selected.slot+(selected.group()?contactCount:0);
  }
  // Only user navigation discards a draft. Boot and directory refresh also select threads.
  void clearDepartedDraft(ThreadRef previous){
    if(previous.group() || previous.slot>=contactCount)return;
    if(!selected.group() && selected.slot==previous.slot)return;
    auto& draft=drafts[previous.slot];
    if(draft.state==DraftReady)draft=Draft{};
  }
  void selectDirect(int slot){
    stop();
    selected={ThreadKind::Direct,uint8_t(slot)};
    groupDraft={};
  }
  bool selectThread(ThreadRef ref,uint32_t now){
    if(!ref.group()){selectDirect(ref.slot);return true;}
    if(groups && groups->select(ref.slot))return true;
    notify("Cannot read group",now);
    return false;
  }
  bool moveDial(int from,int step,uint32_t now){
    const int end=settingsPosition();
    for(int i=from+step;i>=0 && i<=end;i+=step){
      if(i==end){selectDirect(contactCount);return true;}
      const auto ref=threadAt(i);
      if(!onDial(ref))continue;
      return selectThread(ref,now);
    }
    return false;
  }
  void selectFirst(){moveDial(-1,1,lastInteraction);}

  Notifications notificationsFor(ThreadRef ref)const{
    if(ref.group())return groups->notifications(ref.slot);
    if(history)return {history->receivedFor(ref.slot,true),history->newestFor(ref.slot)};
    Notifications result;
    for(int row=0;row<count;++row){
      const auto& m=messages[row];
      if(m.contact!=ref.slot || m.outgoing)continue;
      if(!m.listened)++result.unread;
      if(m.path[0])result.newest=std::max(result.newest,m.id);
    }
    return result;
  }
  Notifications notifications()const{
    Notifications result;
    const int end=settingsPosition();
    for(int i=0;i<end;++i){
      const auto ref=threadAt(i);
      if(!onDial(ref))continue;
      const auto n=notificationsFor(ref);
      result.unread+=n.unread;
      result.newest=std::max(result.newest,n.newest);
    }
    return result;
  }
  int newestIncoming()const{return notifications().newest;}
  int unread()const{return frozen?frozenUnread:notifications().unread;}
  int selectedCount()const{return frozen?frozenContactCount:selected.group()?groups->rows:historyCount(selected.slot);}
  int selectedUnread()const{return frozen?frozenContactNew:selected.group()?groups->unread:unreadFor(selected.slot);}
  int selectedReceived()const{return frozen?frozenContactReceived:selected.group()?groups->incoming:receivedFor(selected.slot);}
  ThreadHistory* selectedHistory()const{
    if(selected.group())return groups;
    return history;
  }
  Message* selectedRow(int row){
    if(row<0)return nullptr;
    if(frozen)return hasFrozenHistory?&frozenHistory:nullptr;
    if(auto store=selectedHistory())return store->atContact(selected.slot,row);
    return historyAt(selected.slot,row);
  }
  bool recording() const {if(groupDraft.state==Recording)return true;for(auto &d:drafts) if(d.state==Recording)return true;return false;}
  int historyCount(int contact) const {if(frozen)return frozenContactCount;if(history)return history->countFor(contact);int n=0;for(int i=0;i<count;i++)n+=messages[i].contact==contact;return n;}
  Message* historyAt(int contact,int row) {
    if(frozen)return hasFrozenHistory?&frozenHistory:nullptr;
    if(history)return history->atContact(contact,row);
    for(int i=0;i<count;i++)if(messages[i].contact==contact && row--==0)return &messages[i];return nullptr;
  }
  Message* latest(int contact) {if(history)return history->latestReceived(false,contact);for(int i=0;i<count;i++)if(messages[i].contact==contact && !messages[i].outgoing)return &messages[i];return nullptr;}
  Message* oldestUnheard() {
    if(auto store=selectedHistory())return store->latestReceived(true,selected.slot);
    for(int i=count-1;i>=0;--i){
      auto& message=messages[i];
      if(message.contact==selected.slot && !message.outgoing && !message.listened)return &message;
    }
    return nullptr;
  }
  Message* find(int id) {
    if(selected.group()){
      if(groupDraft.state==DraftReady && groupDraft.message.id==id)return &groupDraft.message;
    }else for(auto &d:drafts)if(d.state==DraftReady && d.message.id==id)return &d.message;
    if(auto store=selectedHistory())return store->byId(id);
    for(int i=0;i<count;i++)if(messages[i].id==id)return &messages[i];return nullptr;
  }
  static Message* chooseCardMessage(Message* draft,Message* first,Message* latest){
    return draft?draft:first?first:latest;
  }
  Message* current() {
    if(frozen)return hasFrozenCurrent?&frozenCurrent:nullptr;
    if(recording() || !isContact() || (view!=Contacts && view!=History))return nullptr;
    if(playback!=Idle && playbackId>=0) {auto m=find(playbackId);if(m)return m;}
    if(view==History)return selectedRow(historyRow);
    auto d=draft();
    auto preview=d && d->state==DraftReady?&d->message:nullptr;
    auto first=preview?nullptr:oldestUnheard();
    Message* recent=nullptr;
    if(!preview && !first)recent=selected.group()?groups->latestReceived(false,selected.slot):latest(selected.slot);
    return chooseCardMessage(preview,first,recent);
  }
  int receivedFor(int contact) const {if(frozen)return frozenContactReceived;if(history)return history->receivedFor(contact);int n=0;for(int i=0;i<count;i++)n+=messages[i].contact==contact && !messages[i].outgoing;return n;}
  int unreadFor(int contact) const {if(frozen)return frozenContactNew;if(history)return history->receivedFor(contact,true);int n=0;for(int i=0;i<count;i++)n+=messages[i].contact==contact && !messages[i].outgoing && !messages[i].listened;return n;}
  void notify(const char* text,uint32_t now) {notice=text;noticeStart=now;}
  void rememberPlayback(int id){
    if(auto store=selectedHistory())store->rememberPlayback(id);
  }
  void stop() {if(playback!=Idle)rememberPlayback(-1);playback=Idle;position=0;playbackId=-1;}
  void reset(int n,Health h,uint32_t now) {
    history=nullptr;frozen=false;count=0;health=h; // Cloud firmware never seeds demo messages.
    for(int i=0;i<count;i++)messages[i]={i,i%contactCount,durations[i%contactCount],n<10 && i==2,false,i%contactCount,false};
    for(auto &d:drafts)d=Draft{};
    selected={};groupDraft={};fromGroups=false;historyRow=settingsItem=diskItem=0;usbRequested=false;view=Contacts;nextId=100;stop();awake=true;deleteRequested=false;confirmChoice=0;deleteId=-1;sendRequested=sending=false;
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
    if(threadList()){listRow=std::clamp(listRow+delta,0,listCount());return;}
    if(view==WiFiSettings || view==AppLinkSettings)return;
    stop();
    if(view==History){
      const int first=firstHistoryRow();
      historyRow=std::clamp(historyRow+delta,first,std::max(first,selectedCount()-1));
    }
    else{
      const int step=delta<0?-1:1;
      for(int move=0;move<std::abs(delta);++move){
        const auto previous=selected;
        if(!moveDial(dialPosition(),step,now))break;
        clearDepartedDraft(previous);
      }
    }
  }
  bool append(Message message) {
    if(history){
      int before=count;bool ok=history->add(message);count=history->size();
      if(ok && count>before && view==History && before>0 && !selected.group() && message.contact==selected.slot)++historyRow;
      return ok;
    }
    if(count>=legacyCapacity)return false;
    // Preserve the focused history entry when a new item arrives at the front.
    if(view==History && !selected.group() && message.contact==selected.slot && selectedCount()>0)++historyRow;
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
      view=settings[settingsItem].destination;
      if(threadList())listRow=0;
      if(view==DiskMenu){stop();diskItem=0;}
      return;
    }
    if(view==WiFiSettings)return;
    if(threadList()){openListItem(now);return;}
    if(view==History){
      if(onMuteRow()){
        if(!groups->toggleMute(selected.slot))notify("Mute save failed",now);
        return;
      }
      auto item=selectedRow(historyRow);
      if(!item){leaveHistory();return;}
      deleteId=item->id;stop();confirmChoice=0;view=DeleteConfirm;return;
    }
    if(!isContact()){stop();view=SettingsMenu;settingsItem=0;return;}
    auto d=draft();
    if(d->state==DraftReady) {
      if(!canSend()){notify(selected.group()?"Group unavailable":"Could not deliver",now);return;}
      if(health!=Ready){notify("Send unavailable",now);return;}
      if(!history && count>=legacyCapacity){notify("History full",now);return;}
      stop();sendRequested=true;return; // Controller must receive a durable server receipt first.
    }
    stop();fromGroups=false;historyRow=0;view=History;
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
    bool asleep=!awake;wake(now);
    if(threadList()){if(!asleep)view=SettingsMenu;return;}
    if(confirmingDeletion()){cancelDeletion();return;}
    if(view==USBExport)return;
    if(view==DiskMenu){view=SettingsMenu;return;}
    if(view==History){leaveHistory();return;} // Back only; never starts recording here.
    if(view==VolumeEdit || view==AppLinkSettings){view=SettingsMenu;return;}
    if(view==SettingsMenu){view=Contacts;return;}
    if(view!=Contacts || !isContact())return;
    if(!canSend()){if(selected.group())notify("Read-only group",now);return;}
    auto d=draft();
    if(d->state==Recording){finishRequested=true;return;}
    if(health==Missing || health==Full){notify("Storage unavailable",now);return;}
    stop();d->state=Recording;d->started=now;finishRequested=false;recordedMs=0;micLevel=0;micClipped=false;
    const int contact=selected.group()?0:selected.slot;
    d->message={nextId++,contact,0,true,true,contact,true};
  }
  void recordingFailed(const Draft& previous,const char* reason,uint32_t now){
    *draft()=previous;
    finishRequested=saving=false;
    wake(now);notify(reason,now);
  }
  // Capture is completed by the hardware controller only after a WAV is saved.
  bool finishRecording(uint32_t duration,const char* path,uint32_t now) {
    auto d=draft();if(!d || d->state!=Recording || duration<500 || !path || !path[0] || strlen(path)>=sizeof(d->message.path))return false;
    d->message.duration=duration;strcpy(d->message.path,path);d->state=DraftReady;
    finishRequested=false;saving=false;lastInteraction=now;notify("Recording saved",now);return true;
  }
  void play(uint32_t now) {
    wake(now);if(view==AppLinkSettings || threadList() || onMuteRow())return;
    if(recording()){notify("Release to finish",now);return;}
    if(health==Missing){notify("Insert SD card",now);return;}
    if(confirmingDeletion())return;
    auto m=current();
    if(!m){notify("No messages yet",now);return;}
    if(playbackId!=m->id || position>=m->duration)position=0;
    if(playback==Idle && (view==History || draft()->state==None))rememberPlayback(m->id);
    playbackId=m->id;playback=playback==Playing?Paused:Playing;
  }
  bool markHeard(int id){
    auto store=selectedHistory();
    return !store || store->heard(id);
  }
  void audioProgress(uint32_t value,uint32_t now,bool ended=false) {
    auto m=current();if(!m || playback!=Playing)return;
    const int finishedId=m->id;const uint32_t finishedDuration=m->duration;
    position=std::min(value,m->duration);
    uint32_t threshold=std::min(m->duration,std::max(uint32_t(10000),m->duration/2));
    if(position>=threshold && !m->listened){if(markHeard(m->id))m->listened=true;else notify("Heard save failed",now);}
    if(ended || position>=m->duration){
      if(!m->listened && markHeard(m->id))m->listened=true;
      // Only contact playback continues; history and draft previews are single-message.
      if(view==Contacts && draft() && draft()->state==None){
        auto next=oldestUnheard();
        if(next && next->id!=finishedId){
          rememberPlayback(next->id);playbackId=next->id;position=0;lastInteraction=now;return;
        }
      }
      rememberPlayback(-1);position=finishedDuration;playback=Idle;lastInteraction=now;notify("Playback finished",now);
    }
  }
  void tick(uint32_t now) {
    uint32_t elapsed=now-lastTick;lastTick=now;
    if(notice[0] && now-noticeStart>=2200)notice="";
    if(!externalAudio)audioProgress(position+elapsed,now);
    // Recorder owns the duration limit; never substitute sample audio.
    if(awake && playback!=Playing && !recording() && !sending && now-lastInteraction>=60000)sleep();
    lightCount=unread();
    uint32_t cycle=lightCount>=10?3800:lightCount*600+2000;
    if(now-lightStart>=cycle){lightStart=now;}
  }
  bool light(uint32_t now) const {
    if(health==Missing || !lightCount)return false;uint32_t t=now-lightStart;
    return lightCount>=10?t<600 || (t>=900 && t<1500):t<uint32_t(lightCount*600) && t%600<300;
  }
};
}
