#pragma once
#include "GroupBook.h"
#include "Storage.h"
#include <memory>

// Independent of the 16 direct slots and the legacy card checkpoints. Each
// group owns a directory of consecutive immutable records. Publish the record
// last, after verifying and closing its WAV, cutoff and metadata. Orphaned WAVs
// are never indexed by scanning arbitrary filenames.
class GroupHistory : public am1::GroupInbox {
  GroupBook* book=nullptr;
  Storage* card=nullptr;
  am1::Experience* home=nullptr;
  uint32_t version=0;bool available=false;
  struct Record {
    am1::Message message;
    char membership[37]{},delivery[37]{},label[97]{};
  } cached;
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
#ifdef ARDUINO_ARCH_ESP32
  static_assert(sizeof(Preview)==148);
#endif
  struct Summary {
    int length=0,visible=0,received=0,fresh=0,eligible=0,last=-1;
  };
  struct Card {
    Summary summary;
    Metadata draft;
    char groupId[37]{},membership[37]{},name[65]{};
    bool active=false,canSend=false,muted=false;
    int firstIndex=-1;
    std::unique_ptr<Preview> latest,first;
  };
#ifdef ARDUINO_ARCH_ESP32
  static_assert(sizeof(Card)==192);
#endif
  // Stable slots never move. Allocate only configured groups and populated previews.
  std::unique_ptr<Card> cards[GroupBook::capacity];
  Card* focus=nullptr;
  int cachedRow=-1;
  bool cachedEligible=false;
  bool complete=false;
  bool reportedBadRecord=false;
  static constexpr int bytes=260;
  static void name(char (&out)[96],const char* group,int index) {
    snprintf(out,sizeof(out),"/am1-box/%s/%d.msg",group,index);
  }
  static void draftName(char (&out)[96],const GroupEntry& e,int copy) {
    snprintf(out,sizeof(out),"/am1-box/%s/%s.%d",e.groupId,e.membershipId,copy);
  }
  static bool read(const char* path, Record& out) {
    uint8_t data[bytes];
    File f=SD.open(path,FILE_READ);
    if(!f || f.size()!=bytes || f.read(data,bytes)!=bytes ||
       memcmp(data,"GM01",4) || am1wav::u32(data+256)!=am1store::crc(data,256))return false;
    auto& m=out.message;
    m={};m.id=am1wav::u32(data+4);m.duration=am1wav::u32(data+8);
    m.eventTime=am1wav::u32(data+12);m.outgoing=data[16];
    memcpy(out.membership,data+17,37);memcpy(out.delivery,data+54,37);memcpy(out.label,data+91,97);
    if(m.id<100 || m.id>=2000000000 || !m.duration || m.duration>am1audio::maxDurationMs ||
       data[16]>1 || out.membership[36] || out.delivery[36] || out.label[96] ||
       !validUUID(out.membership) || (!m.outgoing && !validUUID(out.delivery)))return false;
    if(m.outgoing)am1store::pathFor(m.id,m.path,sizeof(m.path));
    else snprintf(m.path,sizeof(m.path),"/am1-box/g-%s.wav",out.delivery);
    char heard[80];snprintf(heard,sizeof(heard),"%s.heard",m.path);
    m.listened=m.outgoing || SD.exists(heard);
    return true;
  }
  static bool publish(const char* path,const Record& record,bool replace=false) {
    uint8_t data[bytes]{},check[bytes];
    auto& m=record.message;
    memcpy(data,"GM01",4);am1wav::put32(data+4,m.id);am1wav::put32(data+8,m.duration);
    am1wav::put32(data+12,m.eventTime);data[16]=m.outgoing;
    memcpy(data+17,record.membership,37);memcpy(data+54,record.delivery,37);memcpy(data+91,record.label,97);
    am1wav::put32(data+256,am1store::crc(data,256));
    const char* temp="/am1-box/group.tmp";
    File f=SD.open(temp,FILE_WRITE);
    bool ok=f && f.write(data,bytes)==bytes;
    f.flush();f.close();f=SD.open(temp,FILE_READ);
    ok=ok && f && f.size()==bytes && f.read(check,bytes)==bytes && !memcmp(data,check,bytes);
    f.close();
    if(!ok)return false;
    const auto state=am1store::messagePathState(path);
    if(state==am1store::PathState::Unknown)return false;
    if(state==am1store::PathState::Present && (!replace || !SD.remove(path)))return false;
    return SD.rename(temp,path);
  }
  static bool deleted(const am1::Message& m) {
    char path[80];snprintf(path,sizeof(path),"%s.gone",m.path);return SD.exists(path);
  }
  static bool mark(const am1::Message& m,const char* suffix) {
    char path[80];snprintf(path,sizeof(path),"%s.%s",m.path,suffix);
    if(SD.exists(path))return true;
    File f=SD.open(path,FILE_WRITE);if(!f)return false;f.close();return SD.exists(path);
  }
  static bool eligibleForPlayback(const GroupEntry& e,const Record& r) {
    return e.active && !e.muted && !r.message.listened && !r.message.outgoing &&
      uint32_t(r.message.id)>e.cutoff && !strcmp(e.membershipId,r.membership);
  }
  bool directory(const GroupEntry& e) {
    char path[64];snprintf(path,sizeof(path),"/am1-box/%s",e.groupId);
    return SD.exists(path) || SD.mkdir(path);
  }
  bool readHistory(const char* path,int index,Record& record) {
    if(card->betweenCardRecords)card->betweenCardRecords();
    if(index%32==31)delay(1);
    if(read(path,record))return true;
    if(!reportedBadRecord){
      Serial.printf("[GROUP] Skipping unreadable record %s (first occurrence)\n",path);
      reportedBadRecord=true;
    }
    return false;
  }
  // After an interrupted publish the delivery WAV may already be in place.
  // Only reuse it if it matches the verified download, byte for byte.
  bool saveAudio(const char* staged,const char* destination) {
    const auto state=am1store::messagePathState(destination);
    if(state==am1store::PathState::Unknown)return false;
    if(state==am1store::PathState::Missing)return SD.rename(staged,destination);
    File existing=SD.open(destination,FILE_READ),incoming=SD.open(staged,FILE_READ);
    if(!existing || !incoming || existing.size()!=incoming.size())return false;
    uint8_t a[256],b[256];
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
  static bool reserve(std::unique_ptr<Preview>& preview){
    if(!preview)preview.reset(new(std::nothrow) Preview);
    return bool(preview);
  }
  // The newest arrival can also be the first eligible message. Keep a second
  // preview only when a later arrival would displace that message.
  static bool include(Card& item,const GroupEntry& e,const Record& r,int index){
    auto& s=item.summary;
    ++s.visible;
    if(r.message.outgoing)return true;
    if(!reserve(item.latest))return false;
    if(s.eligible==1 && item.latest->eligible){
      if(!reserve(item.first))return false;
      *item.first=*item.latest;
    }
    ++s.received;
    if(!r.message.listened)++s.fresh;
    const bool playable=eligibleForPlayback(e,r);
    item.latest->capture(r,playable);
    if(playable){
      if(!s.eligible)item.firstIndex=index;
      ++s.eligible;s.last=r.message.id;
    }
    return true;
  }
  static bool loadDraft(const GroupEntry& e,Metadata& draft){
    draft={};
    if(!e.active)return true;
    for(int copy=0;copy<2;++copy){
      char path[96];draftName(path,e,copy);
      const auto state=am1store::messagePathState(path);
      if(state==am1store::PathState::Unknown)return false;
      if(state==am1store::PathState::Missing)continue;
      Record r;
      if(!read(path,r) || !r.message.outgoing || strcmp(e.membershipId,r.membership))return false;
      // The alternate draft descriptor may precede the final WAV rename.
      const auto audio=am1store::messagePathState(r.message.path);
      if(audio==am1store::PathState::Unknown)return false;
      if(audio==am1store::PathState::Present && r.message.id>draft.id)draft=Metadata::from(r.message);
    }
    return true;
  }
  template<class Visit>
  bool walk(const GroupEntry& e,int& length,Visit visit,bool requireReadable=false){
    for(length=0;;++length){
      char path[96];name(path,e.groupId,length);
      const auto state=am1store::messagePathState(path);
      if(state==am1store::PathState::Unknown)return false;
      if(state==am1store::PathState::Missing)return true;
      // Count occupied filenames even when their metadata cannot be used.
      Record r;
      if(!readHistory(path,length,r)){
        if(requireReadable)return false;
        continue;
      }
      if(!visit(r,length))return false;
    }
  }
  bool rebuild(int index,const GroupEntry& e){
    auto& item=cards[index];
    if(!item)item.reset(new(std::nothrow) Card);
    if(!item || !loadDraft(e,item->draft))return false;
    auto& s=item->summary;
    s={};
    if(!walk(e,s.length,[&](const Record& r,int position){
      if(r.message.outgoing && r.message.id==item->draft.id)item->draft={};
      return deleted(r.message) || include(*item,e,r,position);
    }))return false;
    if(!s.received)item->latest.reset();
    if(!s.eligible || (s.eligible==1 && item->latest->eligible))item->first.reset();
    strcpy(item->groupId,e.groupId);strcpy(item->membership,e.membershipId);strcpy(item->name,e.name);
    item->active=e.active;item->canSend=e.canSend;item->muted=e.muted;
    return true;
  }
  void counts(){
    const auto& s=focus->summary;
    rows=s.visible;incoming=s.received;unread=s.fresh;cachedRow=-1;cached={};
  }
  void describe(Card& item){
    focus=&item;counts();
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
  am1::Message* lookup(int position,int id) {
    if(!focus || stale())return nullptr;
    if((position>=0 && position==cachedRow) || (id>0 && id==cached.message.id))return &cached.message;
    auto entry=book->get(home->selected.slot);if(!entry)return nullptr;
    int visible=0;
    for(int i=focus->summary.length-1;i>=0;--i){
      char path[96];name(path,entry->groupId,i);
      Record r;if(!readHistory(path,i,r))continue;
      if(deleted(r.message))continue;
      if(position==visible || id==r.message.id){
        cachedRow=visible;cached=r;cachedEligible=eligibleForPlayback(*entry,r);return &cached.message;
      }
      ++visible;
    }
    return nullptr;
  }
public:
  bool begin(GroupBook& groups,am1::Experience& device,Storage& storage){
    book=&groups;card=&storage;home=&device;device.groups=this;
    if(!refresh(true))return false;
    device.selectFirst();
    return true;
  }
  // Availability changes send permission without invalidating saved cards.
  bool stale()const{return !complete || version!=book->generation;}
  bool changed()const{return home && (stale() || available!=book->available);}
  bool matches(const GroupEntry& e)const{
    return focus && !changed() && !strcmp(focus->membership,e.membershipId) && !strcmp(home->groupId,e.groupId);
  }
  bool refresh(bool force=false){
    if(!home || (!force && !changed()))return true;
    if(!force && !stale()){
      available=book->available;
      updateCounts();
      return true;
    }
    complete=false;
    for(int i=0;i<book->count;++i){
      auto e=book->get(i);
      if(!e || !rebuild(i,*e)){home->notify("Group read failed",millis());return false;}
    }
    version=book->generation;available=book->available;complete=true;
    updateCounts();
    return true;
  }
private:
  void updateCounts(){
    total=active=archives=0;
    for(int i=0;i<book->count;++i){
      auto& item=*cards[i];
      if(item.active)++active;
      if(!canSend(i))++archives;
      const auto& s=item.summary;
      total+=s.visible;
      if(home->selected.group() && home->selected.slot==i)describe(item);
    }
    if(home->view==am1::Contacts && home->isContact() && !home->onDial(home->selected))home->selectFirst();
    home->settingsItem=std::min(home->settingsItem,home->lastSetting());
    home->lightCount=home->unread();
  }
public:
  int slots()const override{return book->ready && !stale()?book->count:0;}
  am1::ThreadInfo info(am1::ThreadRef ref)const override{
    if(ref.slot>=slots())return {ref,"",false,false,false};
    const auto& item=*cards[ref.slot];
    return {ref,item.name,item.active,item.active && book->available && item.canSend,item.muted};
  }
  am1::Notifications notifications(int index)const override{
    const auto& s=cards[index]->summary;
    return {s.eligible,s.last};
  }
  bool canSend(int index)const{
    return index>=0 && index<slots() && info({am1::ThreadKind::Group,uint8_t(index)}).canSend;
  }
  bool select(int index)override{
    if(index<0 || index>=slots())return false;
    home->stop();describe(*cards[index]);
    home->selected={am1::ThreadKind::Group,uint8_t(index)};home->historyRow=0;return true;
  }
  // Reserve the alternate descriptor before the recorder publishes its verified WAV.
  bool prepareDraft() {
    auto e=book->get(home->selected.slot);
    if(!e || !e->active || !matches(*e) || !directory(*e))return false;
    Record r;r.message=home->groupDraft.message;strcpy(r.membership,e->membershipId);
    char path[96];
    // Replace the older copy. A failed recording must retain the previous draft.
    for(int i=0;i<2;++i){
      draftName(path,*e,i);Record old;
      const auto state=am1store::messagePathState(path);
      if(state==am1store::PathState::Unknown)return false;
      if(state==am1store::PathState::Missing)break;
      if(!read(path,old))return false;
      if(old.message.id!=focus->draft.id)break;
      if(i==1)return false;
    }
    return publish(path,r,true);
  }
  void draftSaved(){
    focus->draft=Metadata::from(home->groupDraft.message);
  }
  bool saveDraft(){
    if(!prepareDraft())return false;
    draftSaved();
    return true;
  }
  bool sent(int id,uint32_t now) {
    auto e=book->get(home->selected.slot);auto& d=home->groupDraft;
    if(!e || !matches(*e) || id!=d.message.id || d.state!=am1::DraftReady)return false;
    Record r;r.message=d.message;strcpy(r.membership,e->membershipId);
    strcpy(r.label,"You");char path[96];name(path,e->groupId,focus->summary.length);
    if(!publish(path,r))return false;
    focus->draft={};d={};
    ++focus->summary.length;++focus->summary.visible;++total;counts();
    home->stop();home->notify("Queued for group",now);
    return true;
  }
  bool receive(int index,const char* deliveryId,const char* membershipId,const char* senderLabel,
               uint32_t durationMs,const char* stagedPath){
    auto entry=book->get(index);
    if(!entry || !entry->active || strcmp(entry->membershipId,membershipId) || !validUUID(deliveryId) ||
       !durationMs || durationMs>am1audio::maxDurationMs || strlen(senderLabel)>96)return false;
    GroupEntry e=*entry;
    if(strcmp(stagedPath,"/am1-box/group.part"))return false;
    int length;
    bool duplicate=false;
    if(!walk(e,length,[&](const Record& r,int){
      if(!strcmp(deliveryId,r.delivery))duplicate=true;
      return true;
    }))return false;
    if(duplicate){SD.remove(stagedPath);return refresh();}
    if(!directory(e) || !card->canFit(8192) || home->nextId>=2000000000)return false;
    Record r;auto& m=r.message;
    m.id=home->nextId++;m.duration=durationMs;m.eventTime=uint32_t(time(nullptr));
    strcpy(r.membership,membershipId);strcpy(r.delivery,deliveryId);strcpy(r.label,senderLabel);
    snprintf(m.path,sizeof(m.path),"/am1-box/g-%s.wav",deliveryId);
    if(!card->save(*home) || (e.muted && !book->suppress(index,m.id)))return false;
    if(!SD.exists(stagedPath))return false;
    if(!saveAudio(stagedPath,m.path))return false;
    char path[96];name(path,e.groupId,length);
    if(!publish(path,r))return false;
    if(home->onDial({am1::ThreadKind::Group,uint8_t(index)}) && eligibleForPlayback(e,r))home->lightStart=millis();
    if(home->view==am1::History && home->selected.group() && home->selected.slot==index && rows)++home->historyRow;
    if(changed() || cards[index]->summary.length!=length)return refresh(true);
    auto& item=*cards[index];
    if(!include(item,e,r,length)){complete=false;return false;}
    ++item.summary.length;
    updateCounts();
    return true;
  }
  bool erase(bool all,int id){
    if(!home)return true;
    bool ok=true;
    for(int i=0;i<book->count;i++)if(all || (home->selected.group() && i==home->selected.slot)){
      auto e=book->get(i);
      int length;
      if(!e || !walk(*e,length,[&](const Record& r,int){
        return (!all && r.message.id!=id) || mark(r.message,"gone");
      },true)){ok=false;break;}
    }
    home->stop();
    bool refreshed=refresh(true);home->historyRow=std::max(0,std::min(home->historyRow,rows-1));
    return refreshed && ok;
  }
  const char* sender()const override{return cached.label;}
  am1::Message* row(int n)override{return n>=0 && n<rows?lookup(n,-1):nullptr;}
  am1::Message* byId(int id)override{return lookup(-1,id);}
  am1::Message* latest(bool eligible)override{
    if(!focus || stale())return nullptr;
    if(eligible && !focus->summary.eligible)return nullptr;
    const auto& preview=eligible && focus->first?focus->first:focus->latest;
    if(!preview)return nullptr;
    cachedRow=-1;cachedEligible=preview->eligible;
    cached.message=preview->data.message();cached.message.listened=preview->listened;
    snprintf(cached.message.path,sizeof(cached.message.path),"/am1-box/g-%s.wav",preview->delivery);
    strcpy(cached.label,preview->label);
    return &cached.message;
  }
  bool markHeard(int id)override{
    auto m=byId(id);
    if(!m || stale() || !mark(*m,"heard"))return false;
    if(m->listened)return true;
    auto& s=focus->summary;
    m->listened=true;--unread;--s.fresh;
    if(focus->latest && focus->latest->data.id==id){
      focus->latest->listened=true;focus->latest->eligible=false;
    }
    if(cachedEligible){
      --s.eligible;cachedEligible=false;
      if(!s.eligible){focus->first.reset();s.last=-1;}
      else if(focus->first->data.id==id || s.last==id){
        if(!advanceEligible(id))complete=false;
      }
    }
    home->lightCount=home->unread();
    return true;
  }
private:
  // Advance only the affected end of the eligible range, never the card renderer.
  bool advanceEligible(int heard){
    auto e=book->get(home->selected.slot);
    if(!e)return false;
    auto& s=focus->summary;
    const bool forward=focus->first->data.id==heard;
    for(int i=forward?focus->firstIndex+1:s.length-1;i>=0 && i<s.length;i+=forward?1:-1){
      char path[96];name(path,e->groupId,i);
      Record r;
      if(!readHistory(path,i,r) || !eligibleForPlayback(*e,r) || deleted(r.message))continue;
      if(forward){
        focus->firstIndex=i;
        if(r.message.id==focus->latest->data.id)focus->first.reset();
        else focus->first->capture(r,true);
      }
      else s.last=r.message.id;
      return true;
    }
    return false;
  }
};
