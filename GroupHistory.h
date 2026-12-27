#pragma once
#include "GroupCatalog.h"
#include <memory>

class GroupHistory : public am1::ThreadDirectory {
  GroupBook* book=nullptr;
  Storage* card=nullptr;
  am1::Experience* home=nullptr;
  uint32_t version=0;bool available=false;
  GroupCatalog index;
  using Record=GroupFormat::Record;
  Record cached;
  struct Metadata {
    int id=0;
    uint32_t duration=0,eventTime=0;
    static Metadata from(const am1::Message& m){return {m.id,m.duration,m.eventTime};}
    am1::Message message()const{
      am1::Message m;
      m.id=id;m.duration=duration;m.eventTime=eventTime;
      return m;
    }
  };
  struct Preview {
    Metadata data;
    char delivery[37]{},label[97]{};
    bool listened=false,eligible=false;
    void capture(const Record& r,bool playable){
      data=Metadata::from(r.message);
      strcpy(delivery,r.delivery);strcpy(label,r.label);
      listened=r.message.listened;eligible=playable;
    }
  };
  struct Summary {
    int visible=0,received=0,fresh=0,eligible=0;
    int tail=-1,latest=-1,first=-1,last=-1;
  };
  struct View {
    Metadata draft;
    Preview display;
    char groupId[37]{},name[65]{};
    bool active=false,canSend=false,muted=false;
  };
  struct Slot {
    Summary summary;
    View view;
  };
  static_assert(sizeof(Summary)==32 && sizeof(Preview)==148 && sizeof(View)==268 && sizeof(Slot)==300);
  // Grow in small fixed blocks. Stable slots never move or need reallocation.
  static constexpr int blockSize=8;
  std::unique_ptr<Slot[]> blocks[GroupBook::capacity/blockSize];
  Slot& itemAt(int i)const{return blocks[i/blockSize][i%blockSize];}
  Slot* focus=nullptr;
  int cachedRow=-1;
  bool cachedEligible=false;
  bool complete=false;
  static void draftName(char (&out)[96],const GroupEntry& e,int copy) {
    snprintf(out,sizeof(out),"/am1-box/%s/%s.%d",e.groupId,e.membershipId,copy);
  }
  static bool eligibleForPlayback(const GroupEntry& e,const Record& r) {
    return e.active && !e.muted && !r.message.listened && !r.message.outgoing &&
      uint32_t(r.message.id)>e.cutoff && !strcmp(e.membershipId,r.membership);
  }
  bool directory(const GroupEntry& e) {
    char path[64];snprintf(path,sizeof(path),"/am1-box/%s",e.groupId);
    return SD.exists(path) || SD.mkdir(path);
  }
  // After an interrupted publish the delivery WAV may already be in place.
  // Only reuse it if it matches the verified download, byte for byte.
  bool saveAudio(const char* staged,const char* destination) {
    const auto state=am1store::messagePathState(destination);
    if(state==am1store::PathState::Unknown)return false;
    if(state==am1store::PathState::Missing)return SD.rename(staged,destination);
    File existing=SD.open(destination,FILE_READ),incoming=SD.open(staged,FILE_READ);
    if(!existing || !incoming || existing.size()!=incoming.size())return false;
    auto& a=index.record;auto& b=index.check;
    size_t remaining=existing.size();
    while(remaining){
      if(card->betweenCardRecords)card->betweenCardRecords();
      size_t n=std::min(remaining,sizeof(a));
      if(existing.read(a,n)!=n || incoming.read(b,n)!=n || memcmp(a,b,n))return false;
      remaining-=n;
    }
    incoming.close();
    SD.remove(staged);
    return true;
  }

  static void include(Slot& item,const GroupEntry& e,const Record& r,int position){
    auto& s=item.summary;
    s.tail=position;
    ++s.visible;
    if(r.message.outgoing)return;
    s.latest=position;
    ++s.received;
    if(!r.message.listened)++s.fresh;
    const bool playable=eligibleForPlayback(e,r);
    if(!s.eligible)item.view.display.capture(r,playable);
    if(playable){
      if(!s.eligible)s.first=position;
      ++s.eligible;s.last=r.message.id;
    }
  }
  bool loadDraft(const GroupEntry& e,Metadata& draft){
    draft={};
    if(!e.active)return true;
    for(int copy=0;copy<2;++copy){
      char path[96];draftName(path,e,copy);
      const auto state=am1store::messagePathState(path);
      if(state==am1store::PathState::Unknown)return false;
      if(state==am1store::PathState::Missing)continue;
      auto& r=index.work;
      if(!index.readLegacy(path,r) || !r.message.outgoing || strcmp(e.membershipId,r.membership)){
        Serial.printf("[GROUP] Cannot read draft %s\n",path);
        return false;
      }
      // The alternate draft descriptor may precede the final WAV rename.
      const auto audio=am1store::messagePathState(r.message.path);
      if(audio==am1store::PathState::Unknown)return false;
      if(audio==am1store::PathState::Present && r.message.id>draft.id)draft=Metadata::from(r.message);
    }
    return true;
  }

  bool configure(int slot){
    auto& block=blocks[slot/blockSize];
    if(!block)block.reset(new(std::nothrow) Slot[blockSize]);
    auto e=book->get(slot);
    if(!block || !e)return false;
    auto& item=itemAt(slot);
    item.summary={};
    auto& v=item.view;
    strcpy(v.groupId,e->groupId);strcpy(v.name,e->name);
    v.active=e->active;v.canSend=e->canSend;v.muted=e->muted;
    return loadDraft(*e,v.draft);
  }
  bool rebuild(){
    index.clearCache();
    for(int i=0;i<book->count;++i)if(!configure(i))return false;
    auto& r=index.work;
    for(int i=0;index.findReadableSlot(i,1,r);++i){
      const int group=r.message.contact;
      auto e=book->get(group);
      if(!e)return false;
      auto& item=itemAt(group);
      if(r.message.outgoing && r.message.id==item.view.draft.id)item.view.draft={};
      if(index.deletedReceipt(r.message.path))continue;
      r.message.listened|=index.heardReceipt(r.message.path);
      include(item,*e,r,i);
    }
    return index.ready;
  }
  void counts(){
    const auto& s=focus->summary;
    rows=s.visible;incoming=s.received;unread=s.fresh;cachedRow=-1;cached.message={};cached.label[0]=0;
  }
  void describe(Slot& slot){
    focus=&slot;counts();
    auto& item=slot.view;
    strcpy(home->groupName,item.name);strcpy(home->groupId,item.groupId);home->muted=item.muted;
    auto& draft=home->groupDraft;
    if(draft.state==am1::Recording)return;
    draft={};
    if(item.draft.id){
      draft.state=am1::DraftReady;
      draft.message=item.draft.message();
      draft.message.outgoing=draft.message.listened=true;
      am1store::pathFor(item.draft.id,draft.message.path,sizeof(draft.message.path));
    }
  }

  Record* load(int position){
    if(auto hit=index.cachedSlot(position))return hit;
    auto& r=index.work;
    if(index.raw(position,r)!=GroupCatalog::RecordStatus::Valid)return nullptr;
    r.message.listened|=index.heardReceipt(r.message.path);
    return &index.remember(position,r);
  }
  am1::Message* lookup(int position,int id){
    if(!focus || stale())return nullptr;
    if((position>=0 && position==cachedRow) || (id>0 && id==cached.message.id))return &cached.message;
    auto entry=book->get(home->selected.slot);
    if(!entry)return nullptr;
    int visible=0;
    for(int i=focus->summary.tail;i>=0;--i){
      if(i%32==0)delay(1);
      auto r=load(i);
      if(!index.ready)return nullptr;
      if(!r || r->message.contact!=home->selected.slot || index.deletedReceipt(r->message.path))continue;
      if(position==visible || id==r->message.id){
        cachedRow=visible;cached=*r;cachedEligible=eligibleForPlayback(*entry,*r);
        return &cached.message;
      }
      ++visible;
    }
    return nullptr;
  }
public:
  bool begin(GroupBook& groups,am1::Experience& device,Storage& storage){
    book=&groups;card=&storage;home=&device;device.groups=this;
    complete=false;focus=nullptr;
    if(!index.begin(groups,storage) || !refresh(true))return false;
    device.selectFirst();
    return true;
  }
  // Availability changes send permission without invalidating saved cards.
  bool stale()const{return !index.ready || !complete || version!=book->generation;}
  bool changed()const{return home && (stale() || available!=book->available());}
  bool matches(const GroupEntry& e)const{
    if(!focus || changed() || !home->selected.group() || strcmp(home->groupId,e.groupId))return false;
    const auto current=book->get(home->selected.slot);
    return current && !strcmp(current->membershipId,e.membershipId);
  }
  bool refresh(bool force=false){
    if(!home || (!force && !changed()))return true;
    if(!force && !stale()){
      available=book->available();
      updateCounts();
      return true;
    }
    complete=false;
    if(!index.ready || !rebuild()){
      Serial.printf("[GROUP] Cannot rebuild group-history.bin: %s\n",index.error);
      home->notify("Group read failed",millis());
      return false;
    }
    version=book->generation;available=book->available();complete=true;
    updateCounts();
    return true;
  }
private:
  void updateCounts(){
    total=0;
    for(int i=0;i<book->count;++i){
      auto& item=itemAt(i);
      const auto& s=item.summary;
      total+=s.visible;
      if(home->selected.group() && home->selected.slot==i)describe(item);
    }
    if(home->view==am1::Contacts && home->isContact() && !home->onDial(home->selected))home->selectFirst();
    if(home->onMuteRow() && !home->onDial(home->selected))home->historyRow=0;
    home->lightCount=home->unread();
  }
public:
  int slots()const override{return book->ready && !stale()?book->count:0;}
  am1::ThreadInfo info(am1::ThreadRef ref)const override{
    if(ref.slot>=slots())return {ref,"",false,false,false};
    const auto& item=itemAt(ref.slot).view;
    return {ref,item.name,item.active,item.active && book->available() && item.canSend,item.muted};
  }
  am1::Notifications notifications(int index)const override{
    const auto& s=itemAt(index).summary;
    return {s.eligible,s.last};
  }
  bool toggleMute(int slot)override{
    return book->toggle(slot,*home) && refresh();
  }
  bool select(int index)override{
    if(index<0 || index>=slots())return false;
    home->stop();describe(itemAt(index));
    home->selected={am1::ThreadKind::Group,uint8_t(index)};home->historyRow=0;return true;
  }
  // Reserve the alternate descriptor before the recorder publishes its verified WAV.
  bool prepareDraft() {
    auto e=book->get(home->selected.slot);
    if(!e || !e->active || !matches(*e) || !directory(*e))return false;
    char path[96];
    // Replace the older copy. A failed recording must retain the previous draft.
    for(int i=0;i<2;++i){
      draftName(path,*e,i);auto& old=index.work;
      const auto state=am1store::messagePathState(path);
      if(state==am1store::PathState::Unknown)return false;
      if(state==am1store::PathState::Missing)break;
      if(!index.readLegacy(path,old))return false;
      if(old.message.id!=focus->view.draft.id)break;
      if(i==1)return false;
    }
    return index.publishDraft(path,home->groupDraft.message,e->membershipId);
  }
  void draftSaved(){
    focus->view.draft=Metadata::from(home->groupDraft.message);
  }
  bool saveDraft(){
    if(!prepareDraft())return false;
    draftSaved();
    return true;
  }
  bool sent(int id,uint32_t now) {
    auto e=book->get(home->selected.slot);auto& d=home->groupDraft;
    if(!e || !matches(*e) || id!=d.message.id || d.state!=am1::DraftReady)return false;
    auto& r=index.work;
    r.message=d.message;strcpy(r.membership,e->membershipId);
    memset(r.delivery,0,sizeof(r.delivery));memset(r.label,0,sizeof(r.label));strcpy(r.label,"You");
    if(!index.append(r,home->selected.slot))return false;
    focus->view.draft={};d={};
    include(*focus,*e,r,index.slots-1);
    ++total;counts();
    home->stop();home->notify("Queued for group",now);
    return true;
  }
  bool receive(int slot,const char* deliveryId,const char* membershipId,const char* senderLabel,
               uint32_t durationMs,const char* stagedPath){
    auto entry=book->get(slot);
    if(!entry || !entry->active || strcmp(entry->membershipId,membershipId) || !validUUID(deliveryId) ||
       !durationMs || durationMs>am1audio::maxDurationMs || strlen(senderLabel)>96)return false;
    GroupEntry e=*entry;
    if(strcmp(stagedPath,"/am1-box/group.part"))return false;
    if(!index.ready)return false;
    auto& r=index.work;
    for(int i=int(index.slots)-1;index.findReadableSlot(i,-1,r);--i){
      if(r.message.contact==slot && !strcmp(deliveryId,r.delivery)){
        SD.remove(stagedPath);
        return refresh();
      }
    }
    card->space(*home); // Include the staged group WAV in admission.
    if(!index.ready || !card->canFit(8192+GroupFormat::size) || home->nextId>=2000000000)return false;
    auto& m=r.message;m={};
    memset(r.label,0,sizeof(r.label));
    m.id=home->nextId++;m.duration=durationMs;m.eventTime=uint32_t(time(nullptr));
    strcpy(r.membership,membershipId);strcpy(r.delivery,deliveryId);strcpy(r.label,senderLabel);
    snprintf(m.path,sizeof(m.path),"/am1-box/g-%s.wav",deliveryId);
    if(!card->save(*home))return false;
    if(e.muted){
      // A muted group already has no eligible rows. Advancing only its
      // cutoff cannot change any cached count or display entry.
      const bool current=!stale();
      if(!book->suppress(slot,m.id))return false;
      if(current)version=book->generation;
    }
    if(!SD.exists(stagedPath))return false;
    if(!saveAudio(stagedPath,m.path))return false;
    if(!index.append(r,slot))return false;
    if(home->onDial({am1::ThreadKind::Group,uint8_t(slot)}) && eligibleForPlayback(e,r))home->lightStart=millis();
    if(home->view==am1::History && home->selected.group() && home->selected.slot==slot && rows && !home->onMuteRow())++home->historyRow;
    if(stale())return refresh(true);
    available=book->available();
    include(itemAt(slot),e,r,index.slots-1);
    updateCounts();
    return true;
  }
  bool erase(bool all,int id){
    if(!home)return true;
    if(!index.ready)return false;
    bool ok=true;
    auto& m=index.work.message;
    for(uint32_t i=0;i<index.slots;++i){
      if(i%32==0)delay(1);
      if(index.raw(i,index.work)!=GroupCatalog::RecordStatus::Valid){ok=false;break;}
      if(!all && (!home->selected.group() || m.contact!=home->selected.slot || m.id!=id))continue;
      if(!index.markDeleted(m.path)){ok=false;break;}
    }
    home->stop();
    bool refreshed=refresh(true);
    home->historyRow=std::max(home->firstHistoryRow(),std::min(home->historyRow,rows-1));
    return refreshed && ok;
  }
  const char* sender()const override{return cached.label;}
  am1::Message* atContact(int slot,int n)override{
    return slot==home->selected.slot?row(n):nullptr;
  }
  am1::Message* latestReceived(bool eligible,int slot)override{
    return slot==home->selected.slot?latest(eligible):nullptr;
  }
  am1::Message* row(int n){return n>=0 && n<rows?lookup(n,-1):nullptr;}
  am1::Message* byId(int id)override{return lookup(-1,id);}
  am1::Message* latest(bool eligible){
    if(!focus || stale())return nullptr;
    if(eligible && !focus->summary.eligible)return nullptr;
    const auto& s=focus->summary;
    if(!s.received)return nullptr;
    cachedRow=-1;
    if(!eligible && s.eligible && s.latest!=s.first){
      auto latest=load(s.latest);
      if(!latest)return nullptr;
      cached=*latest;
      auto e=book->get(home->selected.slot);
      if(!e)return nullptr;
      cachedEligible=eligibleForPlayback(*e,cached);
      return &cached.message;
    }
    const auto& preview=focus->view.display;
    cachedEligible=preview.eligible;
    cached.message=preview.data.message();cached.message.listened=preview.listened;
    cached.message.contact=home->selected.slot;
    snprintf(cached.message.path,sizeof(cached.message.path),"/am1-box/g-%s.wav",preview.delivery);
    strcpy(cached.label,preview.label);
    return &cached.message;
  }
  bool heard(int id)override{
    auto m=byId(id);
    if(!m || stale() || !index.markHeardReceipt(m->path))return false;
    if(m->listened)return true;
    index.clearCache();
    auto& s=focus->summary;
    auto& display=focus->view.display;
    m->listened=true;--unread;--s.fresh;
    if(display.data.id==id)display.listened=true;
    if(cachedEligible){
      --s.eligible;cachedEligible=false;
      if(!advanceEligible(id))complete=false;
    }
    home->lightCount=home->unread();
    return true;
  }
private:
  bool advanceEligible(int heard){
    auto& s=focus->summary;
    auto& display=focus->view.display;
    if(!s.eligible){
      s.first=s.last=-1;
      auto latest=load(s.latest);
      if(!latest)return false;
      display.capture(*latest,false);
      return true;
    }
    const bool forward=display.data.id==heard;
    if(!forward && s.last!=heard)return true;
    auto e=book->get(home->selected.slot);
    if(!e)return false;
    int step=forward?1:-1;
    auto& r=index.work;
    for(int i=forward?s.first+1:s.latest;index.findReadableSlot(i,step,r);i+=step){
      if(r.message.contact!=home->selected.slot || !eligibleForPlayback(*e,r) ||
         index.heardReceipt(r.message.path) || index.deletedReceipt(r.message.path))continue;
      if(forward){s.first=i;display.capture(r,true);}
      else s.last=r.message.id;
      return true;
    }
    return false;
  }
};
