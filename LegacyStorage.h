#pragma once
#include <SD.h>
#include "Manifest.h"
#include <time.h>
class LegacyStorage {
  int active=-1;
  uint32_t generation=0,lastPayloadCRC=0;
protected:
  // Legacy import and card checkpoints run sequentially on the main loop.
  // Share their scratch space, allowing for the 16-byte card header.
  uint8_t bytes[am1store::bufferSize+16],verify[am1store::bufferSize+16];
  am1::Experience recovered;
private:
  const char* slots[2]={"/am1-box/state0.bin","/am1-box/state1.bin"};
  bool readSlot(int slot,uint32_t& gen){
    File f=SD.open(slots[slot],FILE_READ);if(!f)return false;
    size_t n=f.size();if(n>am1store::bufferSize){f.close();return false;}
    size_t got=f.read(bytes,n);f.close();return got==n && am1store::decode(bytes,n,recovered,gen);
  }
public:
  // Main-task checkpoint between closed files in potentially long card walks.
  void (*betweenCardRecords)() = nullptr;
  bool ready=false;
  const char* error="";
  // Optional metadata lives beside each WAV. The existing index format stays unchanged.
  uint32_t readDate(const char* path){
    char name[80];snprintf(name,sizeof(name),"%s.date",path);uint8_t b[12];
    File f=SD.open(name,FILE_READ);bool ok=f && f.size()==12 && f.read(b,12)==12;f.close();
    if(!ok || memcmp(b,"DATE",4) || am1wav::u32(b+8)!=am1store::crc(b,8))return 0;
    uint32_t t=am1wav::u32(b+4);return t>=1704067200u?t:0;
  }
  bool stamp(am1::Message& m,uint32_t epoch){
    m.eventTime=readDate(m.path);if(m.eventTime)return true;
    if(epoch<1704067200u)return false; // Never fabricate a date before network time is available.
    char name[80],temp[88];snprintf(name,sizeof(name),"%s.date",m.path);snprintf(temp,sizeof(temp),"%s.tmp",name);
    uint8_t b[12];memcpy(b,"DATE",4);am1wav::put32(b+4,epoch);am1wav::put32(b+8,am1store::crc(b,8));
    File f=SD.open(temp,FILE_WRITE);if(!f)return false;bool ok=f.write(b,12)==12;f.flush();f.close();
    if(!ok){SD.remove(temp);return false;}
    // Only corrupt/absent optional metadata is replaced; audio and the index are untouched.
    if(SD.exists(name) && !SD.remove(name))return false;
    if(!SD.rename(temp,name))return false;
    m.eventTime=readDate(m.path);return m.eventTime==epoch;
  }
  bool begin(am1::Experience& d,bool saveEmpty=true){
    ready=false;
    if(!SD.exists("/am1-box") && !SD.mkdir("/am1-box")){error="SD folder error";return false;}
    uint32_t gens[2]={};bool valid[2]={};
    valid[0]=readSlot(0,gens[0]);valid[1]=readSlot(1,gens[1]);
    if(valid[0] || valid[1]){
      active=valid[1] && (!valid[0] || am1store::newer(gens[1],gens[0]))?1:0;
      if(!readSlot(active,generation)){error="Cannot read history";return false;}
      d=recovered;for(int i=0;i<d.count;i++)d.messages[i].eventTime=readDate(d.messages[i].path);lastPayloadCRC=am1wav::u32(bytes+16);ready=true;return true;
    }
    // Do not overwrite unreadable saved state with a blank database.
    if(SD.exists(slots[0]) || SD.exists(slots[1])){error="History damaged";return false;}
    d.reset(0,am1::Ready,millis());
    ready=true;if(saveEmpty && !save(d)){ready=false;return false;}return true;
  }
  bool save(const am1::Experience& d,bool force=false){
    if(!ready){error="SD state unavailable";return false;}
    size_t n=am1store::encode(d,generation+1,bytes);
    if(!n){error="Invalid saved state";return false;}
    uint32_t fingerprint=am1wav::u32(bytes+16);
    if(!force && active>=0 && fingerprint==lastPayloadCRC)return true;
    int target=active==0?1:0;File f=SD.open(slots[target],FILE_WRITE);
    if(!f){error="State write failed";return false;}
    bool ok=f.write(bytes,n)==n;f.flush();f.close();
    f=SD.open(slots[target],FILE_READ);
    if(!f){error="State verify failed";return false;}
    ok=ok && f.size()==n && f.read(verify,n)==n && memcmp(bytes,verify,n)==0;f.close();
    if(!ok){error="State verify failed";return false;}
    active=target;++generation;lastPayloadCRC=fingerprint;error="";return true;
  }
  // Small receipts outlive deleted incoming WAVs so a lost delivery ACK cannot
  // download the same deleted message again. Ignore intent markers while the
  // message is still in the durable index (e.g. a failed deletion commit).
  bool wasDeleted(const char* path){
    if(!am1receive::validPath(path))return false;
    char marker[80],text[12];snprintf(marker,sizeof(marker),"%s.deleted",path);
    File f=SD.open(marker,FILE_READ);bool ok=f && f.size()==12 && f.read(reinterpret_cast<uint8_t*>(text),12)==12 && !memcmp(text,"AM1-DELETED\n",12);f.close();return ok;
  }
  bool eraseHistory(am1::Experience& d,bool all,int id,uint32_t now){
    if(!ready || d.recording() || d.sending){error="Delete unavailable";return false;}
    // recovered is an existing member buffer, avoiding a large loop-stack copy.
    recovered=d;int kept=0,removed=0;
    for(int i=0;i<d.count;i++){
      const auto& m=d.messages[i];
      if(!all && m.id!=id){recovered.messages[kept++]=m;continue;}
      if(!am1store::validMessage(m)){error="Delete blocked";return false;}
      ++removed;
      if(!m.outgoing && !wasDeleted(m.path)){
        char marker[80];snprintf(marker,sizeof(marker),"%s.deleted",m.path);
        File f=SD.open(marker,FILE_WRITE);
        if(!f){error="Delete save failed";return false;}
        bool ok=f.write(reinterpret_cast<const uint8_t*>("AM1-DELETED\n"),12)==12;f.flush();f.close();
        if(!ok || !wasDeleted(m.path)){error="Delete save failed";return false;}
      }
    }
    if(!removed){error="Message not found";return false;}
    recovered.count=kept;recovered.stop();
    recovered.historyRow=std::max(0,std::min(d.historyRow,recovered.historyCount(d.selectedContact)-1));
    recovered.lightCount=recovered.unread();recovered.lightStart=now;
    if(!save(recovered))return false; // No WAV removed until durable index commit.
    // Mirror the deletion into both recovery slots before removing audio. If
    // the second write fails, retain WAVs so fallback cannot reference lost files.
    bool mirrored=save(recovered,true),clean=mirrored;
    if(mirrored){
      for(int i=0;i<d.count;i++){
        const auto& m=d.messages[i];if(!all && m.id!=id)continue;
        bool shared=false;
        for(int j=0;j<recovered.count;j++)if(!strcmp(m.path,recovered.messages[j].path))shared=true;
        for(const auto& draft:recovered.drafts)if(draft.state!=am1::None && !strcmp(m.path,draft.message.path))shared=true;
        if(!shared && SD.exists(m.path) && !SD.remove(m.path))clean=false;
      }
    }
    d=recovered;error=clean?"":"Some files kept";
    return true;
  }
  int unusedId(int start){
    for(int id=start;id<2000000000;id++){
      if(betweenCardRecords)betweenCardRecords();
      char path[64],temp[72];am1store::pathFor(id,path,sizeof(path));snprintf(temp,sizeof(temp),"%s.part",path);
      if(!SD.exists(path) && !SD.exists(temp))return id;
    }
    return -1;
  }
  bool writeRecording(int id,const int16_t* pcm,uint32_t frames,uint32_t rate,char* path,size_t pathSize){
    am1store::pathFor(id,path,pathSize);char temp[72];snprintf(temp,sizeof(temp),"%s.part",path);
    if(SD.exists(path) || SD.exists(temp)){error="Audio name in use";return false;}
    File f=SD.open(temp,FILE_WRITE);if(!f){error="Cannot create WAV";return false;}
    uint8_t h[44];am1wav::header(h,rate,frames);bool ok=f.write(h,44)==44;
    const uint8_t* p=reinterpret_cast<const uint8_t*>(pcm);size_t remaining=size_t(frames)*2;
    while(ok && remaining){size_t n=std::min(remaining,size_t(8192));ok=f.write(p,n)==n;p+=n;remaining-=n;delay(1);}
    f.flush();f.close();
    f=SD.open(temp,FILE_READ);am1wav::Info info;size_t got=f?f.read(h,44):0;
    ok=ok && f && am1wav::parse(h,got,f.size(),info) && info.frames==frames && info.rate==rate;f.close();
    if(!ok){error="Audio write failed";return false;}
    if(!SD.rename(temp,path)){error="WAV finalize failed";return false;}
    error="";return true;
  }
};
