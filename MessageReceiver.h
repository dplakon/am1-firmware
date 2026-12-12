#pragma once
#include "MessageUploader.h" // Platform socket includes and incremental CRC.
#include "ReceiveProtocol.h"
#include "Storage.h"
#include "AppAllowlistEnforcement.h"

// Single-threaded pull receiver. At most one 2 KB SD/socket chunk per loop;
// user audio input cancels the transfer and leaves the server queue intact.
class MessageReceiver {
  enum Stage {Idle,Connect,Request,Header,Body,Verify,VerifyExisting};
  Stage stage=Idle;ContactBook* contacts=nullptr;RelayTransport transport;File file;
  const char *host="",*token="",*identity="";uint16_t port=0;
  char request[768]={},header[4096]={},path[64]={},temp[72]={},ackKey[33]={},ackBody[97]={};
  uint8_t chunk[2048],wavHeader[44];
  size_t requestSize=0,requestSent=0,headerSize=0,received=0,checked=0;
  uint32_t started=0,progress=0,lastPoll=0,crc=~uint32_t(0),verifyCRC=~uint32_t(0);
  bool ack=false,polled=false,ownsTemp=false;
  void (*reportDiscard)(const char*);
  am1receive::Header metadata;
  const char* failure="";
  static bool waiting(){return errno==EAGAIN || errno==EWOULDBLOCK || errno==EINPROGRESS;}
  void closeSocket(){transport.close();memset(request,0,sizeof(request));}
  void close(){closeSocket();file.close();if(ownsTemp){SD.remove(temp);ownsTemp=false;}stage=Idle;}
  void fail(const char* reason,uint32_t now){failure=reason;close();lastPoll=now;polled=true;}
  bool start(bool acknowledge,uint32_t now){
    close();ack=acknowledge;metadata={};received=headerSize=requestSent=0;header[0]=0;ackBody[0]=0;
    started=progress=lastPoll=now;polled=true;crc=~uint32_t(0);
    if(!am1receive::hex(token,64) || !validUUID(identity) || port!=443){fail("Set up relay first",now);return false;}
    char route[80];if(ack)snprintf(route,sizeof(route),"/api/device/ack/%s",ackKey);else strcpy(route,"/api/device/next");
    int n=snprintf(request,sizeof(request),"%s %s HTTP/1.1\r\nHost: %s:%u\r\nAuthorization: Bearer %s\r\nX-AM1-Device: %s\r\nContent-Length: 0\r\nX-AM1-Protocol: %d\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",ack?"POST":"GET",route,host,port,token,identity,contacts?2:1);
    if(n<0 || size_t(n)>=sizeof(request)){fail("Receive header error",now);return false;}requestSize=size_t(n);
    if(!transport.begin(host,port)){fail("Waiting for clock",now);return false;}
    stage=Connect;return true;
  }

  bool prepareBody(Storage& storage,uint32_t now,const am1app::Allowlist* policy){
    if(!am1receive::parse(header,metadata)){fail("Invalid relay reply",now);return false;}
    if(metadata.status==204 && !ack){failure="";close();return false;}
    if(metadata.status!=200 || (ack && metadata.key[0]) || (!ack && !metadata.key[0])){fail("Relay rejected fetch",now);return false;}
    if(!ack){
      am1receive::pathFor(metadata.key,path,sizeof(path));
      if(am1app::shouldDiscardIncomingRelayAudio(policy,metadata.sender)){
        if(reportDiscard)reportDiscard(metadata.sender);
        // A verified receipt lets the queue advance even if this ACK is lost.
        // A redelivery of already committed audio must preserve its history.
        if(!storage.rememberDiscardedDelivery(path)){fail("Discard save failed",now);return false;}
        strcpy(ackKey,metadata.key);start(true,now);return false;
      }
      if(contacts){int slot=contacts->find(metadata.sender);if(!contacts->ready || !validUUID(metadata.sender) || slot<0 || !contacts->items[slot].active){fail("Sync contacts first",now);return false;}metadata.contact=slot;}
      snprintf(temp,sizeof(temp),"%s.part",path);
      bool known=SD.exists(path) && storage.byPath(path)!=nullptr;
      if(!storage.ready){fail(storage.error,now);return false;}
      if(!known && storage.wasDeleted(path)){
        strcpy(ackKey,metadata.key);start(true,now);return false;
      }
      if(!storage.canFit(uint64_t(metadata.length)+8192)){fail("SD full",now);return false;}
      // Only this receipt's abandoned temporary download may be removed.
      if(SD.exists(temp) && !SD.remove(temp)){fail("Receive file error",now);return false;}
      file=SD.open(temp,FILE_WRITE);ownsTemp=bool(file);
      if(!file){fail("Receive save failed",now);return false;}
    }
    stage=Body;return true;
  }
  void body(const uint8_t* bytes,size_t n,uint32_t now){
    if(n>metadata.length-received){fail("Receive size error",now);return;}
    if(ack){memcpy(ackBody+received,bytes,n);}
    else{
      if(received<44)memcpy(wavHeader+received,bytes,std::min(n,size_t(44-received)));
      if(file.write(bytes,n)!=n){fail("Receive write failed",now);return;}
      crc=am1upload::crcUpdate(crc,bytes,n);
    }
    received+=n;
    if(received!=metadata.length)return;
    if(ack){
      ackBody[received]=0;char expected[80];snprintf(expected,sizeof(expected),"AM1-DELIVERED %s\n",ackKey);
      if(strcmp(expected,ackBody)){fail("Invalid receipt",now);return;}
      ackKey[0]=0;failure="";close();lastPoll=now;return;
    }
    am1wav::Info info;
    if(~crc!=metadata.crc || !am1wav::parse(wavHeader,44,received,info) || info.rate!=32000 ||
       uint64_t(info.frames)*1000/info.rate!=metadata.duration){fail("Audio check failed",now);return;}
    file.flush();file.close();closeSocket();
    file=SD.open(temp,FILE_READ);
    if(!file || file.size()!=metadata.length){fail("Audio check failed",now);return;}
    checked=0;verifyCRC=~uint32_t(0);stage=Verify;
  }
  void commit(am1::Experience& d,Storage& storage,uint32_t now){
    file.close();
    if(stage==VerifyExisting){SD.remove(temp);ownsTemp=false;}
    else if(!SD.rename(temp,path)){fail("Receive save failed",now);return;}
    else ownsTemp=false;
    auto existing=storage.byPath(path);
    if(existing && (existing->contact!=metadata.contact || existing->duration!=metadata.duration)){fail("Message conflict",now);return;}
    if(!existing){
      int id=storage.unusedId(d.nextId);
      if(id<0 || id>=2000000000){fail("Message IDs full",now);return;}
      am1::Message m={id,metadata.contact,metadata.duration,false,true,metadata.contact,false};strcpy(m.path,path);
      storage.stamp(m,uint32_t(time(nullptr)));d.nextId=id+1;
      if(!d.append(m)){fail(storage.error,now);return;}
      if(!storage.save(d)){fail("Receive index error",now);return;}
      storage.space(d);d.wake(now);d.notify("New message",now);d.lightCount=d.unread();d.lightStart=now;
    }
    // The path is the durable deduplication key, kept in the existing SD index.
    strcpy(ackKey,metadata.key);start(true,now);
  }
public:
  explicit MessageReceiver(void (*onDiscard)(const char*)=nullptr):reportDiscard(onDiscard){}
  ~MessageReceiver(){close();}
  void contactBook(ContactBook& book){contacts=&book;}
  bool busy() const{return stage!=Idle;}
  const char* error() const{return failure;}
  void configure(const char* ip,uint16_t p,const char* auth,const char* device){host=ip;port=p;token=auth;identity=device;}
  void suspend(uint32_t now){close();lastPoll=now;polled=true;}
  void service(uint32_t now,am1::Experience& d,Storage& storage,bool allowed,const am1app::Allowlist* policy=nullptr){
    if(!allowed || !storage.ready){if(busy())suspend(now);return;}
    if(stage==Idle){if(!polled || now-lastPoll>=(failure[0]?30000u:15000u))start(ackKey[0],now);return;}
    if(now-started>am1audio::transferTimeoutMs || now-progress>20000){fail("Receive timed out",now);return;}
    if(stage==Connect){
      if(now-started>15000){fail("Relay timed out",now);return;}
      int ready=transport.connect();
      if(ready<0){fail("Secure link failed",now);return;}
      if(!ready)return;
      stage=Request;progress=now;
    }
    if(stage==Request){
      int n=transport.write(request+requestSent,requestSize-requestSent);
      if(n<0 && !waiting()){fail("Receive link lost",now);return;}
      if(n>0){requestSent+=size_t(n);progress=now;}
      if(requestSent==requestSize){memset(request,0,sizeof(request));stage=Header;}return;
    }
    if(stage==Header || stage==Body){
      int n=transport.read(chunk,sizeof(chunk));
      if(n<=0){if(n==0 || !waiting())fail("Incomplete audio",now);return;}progress=now;size_t pos=0;
      while(stage==Header && pos<size_t(n)){
        if(headerSize>=sizeof(header)-1){fail("Receive header error",now);return;}
        if(!chunk[pos]){fail("Invalid audio header",now);return;}
        header[headerSize++]=char(chunk[pos++]);header[headerSize]=0;
        if(headerSize>=4 && !memcmp(header+headerSize-4,"\r\n\r\n",4)){
          if(!prepareBody(storage,now,policy))return;
        }
      }
      if(stage==Body)body(chunk+pos,size_t(n)-pos,now);return;
    }
    if(stage==Verify || stage==VerifyExisting){
      size_t n=file.read(chunk,sizeof(chunk));
      if(n){checked+=n;verifyCRC=am1upload::crcUpdate(verifyCRC,chunk,n);progress=now;return;}
      if(checked!=metadata.length || ~verifyCRC!=metadata.crc){fail("SD check failed",now);return;}
      file.close();
      if(stage==Verify && SD.exists(path)){
        file=SD.open(path,FILE_READ);
        if(!file || file.size()!=metadata.length){fail("Audio file conflict",now);return;}
        checked=0;verifyCRC=~uint32_t(0);stage=VerifyExisting;return;
      }
      commit(d,storage,now);
    }
  }
};
