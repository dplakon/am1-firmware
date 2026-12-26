#pragma once
#include "GroupBook.h"
#include "Storage.h"

// Independent of the 16 direct slots and the legacy card checkpoints. Each
// group owns a directory of consecutive immutable records. Publish the record
// last, after verifying and closing its WAV, cutoff and metadata. Orphaned WAVs
// are never indexed by scanning arbitrary filenames.
class GroupHistory : public am1::GroupInbox {
  GroupBook* book=nullptr;
  Storage* card=nullptr;
  am1::Experience* home=nullptr;
  uint32_t version=0;bool available=false;
  static constexpr int slot=am1::Experience::contactCapacity;
  struct Record {
    am1::Message message;
    char membership[37]{},delivery[37]{},label[97]{};
  } cached;
  struct Summary {
    int length=0,visible=0,received=0,fresh=0,eligible=0,last=-1,latestId=-1;
  } focus;
  int cachedRow=-1;
  char period[37]{};
  int previousDraftId=0;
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
    m.eventTime=am1wav::u32(data+12);m.contact=slot;m.outgoing=data[16];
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
  bool scan(const GroupEntry& e,Summary& s,const char* delivery=nullptr,bool* duplicate=nullptr,
            int erase=-1) {
    s={};
    for(;;++s.length){
      char path[96];name(path,e.groupId,s.length);
      const auto state=am1store::messagePathState(path);
      if(state==am1store::PathState::Unknown)return false;
      if(state==am1store::PathState::Missing)return true;
      // Count occupied filenames even when their metadata cannot be used.
      Record r;
      if(!readHistory(path,s.length,r)){
        if(erase>=0)return false;
        continue;
      }
      const auto& m=r.message;
      if(delivery && duplicate && !strcmp(delivery,r.delivery))*duplicate=true;
      if(deleted(m))continue;
      if(erase==0 || erase==m.id){
        if(!mark(m,"gone") || (SD.exists(m.path) && !SD.remove(m.path)))return false;
        continue;
      }
      ++s.visible;
      if(!m.outgoing){
        ++s.received;s.latestId=m.id;
        if(!m.listened)++s.fresh;
        if(eligibleForPlayback(e,r)){++s.eligible;s.last=m.id;}
      }
    }
  }
  void counts(const Summary& s){
    focus=s;rows=s.visible;incoming=s.received;unread=s.fresh;cachedRow=-1;
  }
  bool loadDraft(const GroupEntry& e) {
    auto& draft=home->groupDraft;
    draft={};previousDraftId=0;strcpy(period,e.membershipId);
    if(!e.active)return true;
    for(int copy=0;copy<2;++copy){
      char path[96];draftName(path,e,copy);if(!SD.exists(path))continue;
      Record r;
      if(!read(path,r) || !r.message.outgoing || strcmp(period,r.membership))return false;
      if(r.message.id>draft.message.id)draft.message=r.message;
    }
    if(draft.message.id){
      for(int i=focus.length-1;i>=0;i--){
        char path[96];name(path,e.groupId,i);
        Record r;if(!readHistory(path,i,r))continue;
        if(r.message.id==draft.message.id)return true;
      }
      draft.state=am1::DraftReady;
      previousDraftId=draft.message.id;
    }
    return true;
  }
  am1::Message* lookup(int position,int id) {
    if(cachedRow>=0 && (position==cachedRow || id==cached.message.id))return &cached.message;
    auto entry=book->get(home->groupIndex);if(!entry)return nullptr;
    int visible=0;
    for(int i=focus.length-1;i>=0;--i){
      char path[96];name(path,entry->groupId,i);
      Record r;if(!readHistory(path,i,r))continue;
      if(deleted(r.message))continue;
      if(position==visible || id==r.message.id){
        cachedRow=visible;cached=r;return &cached.message;
      }
      ++visible;
    }
    return nullptr;
  }
public:
  bool begin(GroupBook& groups,am1::Experience& device,Storage& storage){
    book=&groups;card=&storage;home=&device;device.groups=this;
    return refresh(true);
  }
  bool changed()const{return home && (version!=book->generation || available!=book->available);}
  bool matches(const GroupEntry& e)const{return !strcmp(period,e.membershipId) && !strcmp(home->groupId,e.groupId);}
  bool refresh(bool force=false){
    if(!home || (!force && !changed()))return true;
    ambient=total=active=archives=0;newest=-1;
    for(int i=0;i<book->count;++i){
      auto e=book->get(i);Summary s;
      if(!e || !scan(*e,s)){home->notify("Group read failed",millis());return false;}
      if(e->active)++active;
      if(!e->canSend || !e->active || !book->available)++archives;
      total+=s.visible;ambient+=s.eligible;newest=std::max(newest,s.last);
      if(home->groupIndex==i){
        counts(s);describe(*e);
        if(!e->active)home->groupDraft={};
        else if(strcmp(period,e->membershipId) && !loadDraft(*e)){
          home->selectFirst();return false;
        }
      }
    }
    version=book->generation;available=book->available;
    home->settingsItem=std::min(home->settingsItem,home->lastSetting());
    home->lightCount=home->unread();
    return true;
  }
  void describe(const GroupEntry& e){
    strcpy(home->groupName,e.name);strcpy(home->groupId,e.groupId);home->muted=e.muted;
    home->names[slot]=home->groupName;
    home->groupSend=home->contactActive[slot]=e.active && e.canSend && book->available;
  }
  bool select(int index) {
    auto e=book->get(index);Summary s;
    if(!e || !scan(*e,s))return false;
    home->stop();counts(s);
    if(!loadDraft(*e)){home->selectFirst();return false;}
    home->groupIndex=index;home->selectedContact=slot;home->historyRow=0;describe(*e);return true;
  }
  bool saveDraft() {
    auto e=book->get(home->groupIndex);
    if(!e || !e->active || strcmp(period,e->membershipId) || !directory(*e))return false;
    Record r;r.message=home->groupDraft.message;strcpy(r.membership,period);
    char path[96];
    // Replace the older copy. A failed recording must retain the previous draft.
    for(int i=0;i<2;++i){
      draftName(path,*e,i);Record old;
      if(!SD.exists(path))break;
      if(!read(path,old))return false;
      if(old.message.id!=previousDraftId)break;
      if(i==1)return false;
    }
    if(!publish(path,r,true))return false;
    previousDraftId=r.message.id;return true;
  }
  bool sent(int id,uint32_t now) {
    auto e=book->get(home->groupIndex);auto& d=home->groupDraft;
    if(!e || strcmp(period,e->membershipId) || id!=d.message.id || d.state!=am1::DraftReady)return false;
    Record r;r.message=d.message;strcpy(r.membership,period);
    strcpy(r.label,"You");char path[96];name(path,e->groupId,focus.length);
    if(!publish(path,r))return false;
    d={};home->stop();home->notify("Queued for group",now);
    return refresh(true);
  }
  bool receive(int index,const char* deliveryId,const char* membershipId,const char* senderLabel,
               uint32_t durationMs,const char* stagedPath){
    auto entry=book->get(index);
    if(!entry || !entry->active || strcmp(entry->membershipId,membershipId) || !validUUID(deliveryId) ||
       !durationMs || durationMs>am1audio::maxDurationMs || strlen(senderLabel)>96)return false;
    GroupEntry e=*entry;
    Summary s;bool duplicate=false;
    if(!scan(e,s,deliveryId,&duplicate))return false;
    if(duplicate){SD.remove(stagedPath);return true;}
    if(!directory(e) || !card->canFit(8192) || home->nextId>=2000000000)return false;
    Record r;auto& m=r.message;
    m.id=home->nextId++;m.duration=durationMs;m.eventTime=uint32_t(time(nullptr));m.contact=slot;
    strcpy(r.membership,membershipId);strcpy(r.delivery,deliveryId);strcpy(r.label,senderLabel);
    snprintf(m.path,sizeof(m.path),"/am1-box/g-%s.wav",deliveryId);
    if(!card->save(*home) || (e.muted && !book->suppress(index,m.id)))return false;
    if(!SD.exists(stagedPath))return false;
    if(!saveAudio(stagedPath,m.path))return false;
    char path[96];name(path,e.groupId,s.length);
    if(!publish(path,r))return false;
    if(eligibleForPlayback(e,r))home->lightStart=millis();
    if(home->view==am1::History && home->groupIndex==index && s.visible)++home->historyRow;
    return refresh(true);
  }
  bool erase(bool all,int id){
    if(!home)return true;
    bool ok=true;
    for(int i=0;i<book->count;i++)if(all || i==home->groupIndex){
      Summary s;auto e=book->get(i);if(!e || !scan(*e,s,nullptr,nullptr,all?0:id)){ok=false;break;}
    }
    home->stop();
    bool refreshed=refresh(true);home->historyRow=std::max(0,std::min(home->historyRow,rows-1));
    return refreshed && ok;
  }
  const char* sender()const override{return cached.label;}
  am1::Message* row(int n)override{return n>=0 && n<rows?lookup(n,-1):nullptr;}
  am1::Message* byId(int id)override{return lookup(-1,id);}
  am1::Message* latest(bool eligible)override{
    if(!eligible)return incoming?byId(focus.latestId):nullptr;
    if(!focus.eligible)return nullptr;
    const auto entry=book->get(home->groupIndex);
    if(!entry)return nullptr;
    // Records are oldest first on card, but visible history rows are newest first.
    int row=rows-1;
    for(int i=0;i<focus.length;++i){
      char path[96];name(path,entry->groupId,i);
      Record r;if(!readHistory(path,i,r))continue;
      if(deleted(r.message))continue;
      if(eligibleForPlayback(*entry,r)){
        cached=r;cachedRow=row;return &cached.message;
      }
      --row;
    }
    return nullptr;
  }
  bool markHeard(int id)override{
    auto m=byId(id);
    if(!m || !mark(*m,"heard"))return false;
    if(m->listened)return true;
    const auto& record=cached;
    // A muted or previously suppressed row cannot affect any global counter.
    // Avoid rescanning the archive while the WAV is playing.
    auto entry=book->get(home->groupIndex);
    if(!entry)return false;
    if(eligibleForPlayback(*entry,record)){
      --ambient;--focus.eligible;
    }
    m->listened=true;--unread;--focus.fresh;home->lightCount=home->unread();
    return true;
  }
};
