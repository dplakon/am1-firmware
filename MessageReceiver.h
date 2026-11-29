#pragma once
#include "MessageUploader.h" // Platform socket includes and incremental CRC.
#include "ReceiveProtocol.h"
#include "Storage.h"

// Single-threaded pull receiver. At most one 2 KB SD/socket chunk per loop;
// user audio input cancels the transfer and leaves the server queue intact.
class MessageReceiver {
  enum Stage {Idle,Connect,Request,Header,Body,Verify,VerifyExisting};
  Stage stage=Idle;RelayTransport transport;File file;
  const char *host="",*token="",*identity="";uint16_t port=0;
  char request[768]={},header[4096]={},path[64]={},temp[72]={},ackKey[33]={},ackBody[97]={};
  uint8_t chunk[2048],wavHeader[44];
  size_t requestSize=0,requestSent=0,headerSize=0,received=0,checked=0;
  uint32_t started=0,progress=0,lastPoll=0,crc=~uint32_t(0),verifyCRC=~uint32_t(0);
  bool ack=false,polled=false,ownsTemp=false;
  am1receive::Header metadata;
  const char* failure="";
  static bool waiting(){return errno==EAGAIN || errno==EWOULDBLOCK || errno==EINPROGRESS;}
  void closeSocket(){transport.close();memset(request,0,sizeof(request));}
  void close(){closeSocket();file.close();if(ownsTemp){SD.remove(temp);ownsTemp=false;}stage=Idle;}
  void fail(const char* reason,uint32_t now){failure=reason;close();lastPoll=now;polled=true;}
  bool start(bool acknowledge,uint32_t now){
    close();ack=acknowledge;metadata={};received=headerSize=requestSent=0;header[0]=0;ackBody[0]=0;
    started=progress=lastPoll=now;polled=true;crc=~uint32_t(0);
    if(!am1receive::hex(token,64) || !validUUID(identity) || port!=443){fail("Configure relay first",now);return false;}
    char route[80];if(ack)snprintf(route,sizeof(route),"/api/device/ack/%s",ackKey);else strcpy(route,"/api/device/next");
    int n=snprintf(request,sizeof(request),"%s %s HTTP/1.1\r\nHost: %s:%u\r\nAuthorization: Bearer %s\r\nX-AM1-Device: %s\r\nContent-Length: 0\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",ack?"POST":"GET",route,host,port,token,identity);
    if(n<0 || size_t(n)>=sizeof(request)){fail("Receive request too large",now);return false;}requestSize=size_t(n);
    if(!transport.begin(host,port)){fail("Waiting for clock/relay setup",now);return false;}
    stage=Connect;return true;
  }

  bool prepareBody(am1::Experience& d,Storage& storage,uint32_t now){
    if(!am1receive::parse(header,metadata)){fail("Receive response invalid",now);return false;}
    if(metadata.status==204 && !ack){failure="";close();return false;}
    if(metadata.status!=200 || (ack && metadata.key[0]) || (!ack && !metadata.key[0])){fail("Receive response rejected",now);return false;}
    if(!ack){
      am1receive::pathFor(metadata.key,path,sizeof(path));snprintf(temp,sizeof(temp),"%s.part",path);
      bool known=false;for(int i=0;i<d.count;i++)if(!strcmp(d.messages[i].path,path))known=true;
      if(!known && storage.wasDeleted(path)){
        strcpy(ackKey,metadata.key);start(true,now);return false;
      }
      if(!known && d.count>=d.capacity){fail("History full; message kept on relay",now);return false;}
      uint64_t total=SD.totalBytes(),used=SD.usedBytes();
      if(total<=used || total-used<metadata.length+65536){fail("SD full; message kept on relay",now);return false;}
      // Only this receipt's abandoned temporary download may be removed.
      if(SD.exists(temp) && !SD.remove(temp)){fail("Receive temp unavailable",now);return false;}
      file=SD.open(temp,FILE_WRITE);ownsTemp=bool(file);
      if(!file){fail("Cannot save incoming WAV",now);return false;}
    }
    stage=Body;return true;
  }
  void body(const uint8_t* bytes,size_t n,uint32_t now){
    if(n>metadata.length-received){fail("Receive length mismatch",now);return;}
    if(ack){memcpy(ackBody+received,bytes,n);}
    else{
      if(received<44)memcpy(wavHeader+received,bytes,std::min(n,size_t(44-received)));
      if(file.write(bytes,n)!=n){fail("Incoming SD write failed",now);return;}
      crc=am1upload::crcUpdate(crc,bytes,n);
    }
    received+=n;
    if(received!=metadata.length)return;
    if(ack){
      ackBody[received]=0;char expected[80];snprintf(expected,sizeof(expected),"AM1-DELIVERED %s\n",ackKey);
      if(strcmp(expected,ackBody)){fail("Receive receipt invalid",now);return;}
      ackKey[0]=0;failure="";close();lastPoll=now;return;
    }
    am1wav::Info info;
    if(~crc!=metadata.crc || !am1wav::parse(wavHeader,44,received,info) || info.rate!=32000 ||
       uint64_t(info.frames)*1000/info.rate!=metadata.duration){fail("Incoming audio checksum failed",now);return;}
    file.flush();file.close();closeSocket();
    file=SD.open(temp,FILE_READ);
    if(!file || file.size()!=metadata.length){fail("Incoming WAV verification failed",now);return;}
    checked=0;verifyCRC=~uint32_t(0);stage=Verify;
  }
  void commit(am1::Experience& d,Storage& storage,uint32_t now){
    file.close();
    if(stage==VerifyExisting){SD.remove(temp);ownsTemp=false;}
    else if(!SD.rename(temp,path)){fail("Incoming WAV finalize failed",now);return;}
    else ownsTemp=false;
    bool known=false;
    for(int i=0;i<d.count;i++)if(!strcmp(d.messages[i].path,path)){
      if(d.messages[i].contact!=metadata.contact || d.messages[i].duration!=metadata.duration){fail("Incoming metadata conflict",now);return;}
      known=true;
    }
    if(!known){
      int id=storage.unusedId(d.nextId);
      if(id<0 || id>=2000000000){fail("Incoming IDs exhausted",now);return;}
      int nextBefore=d.nextId,rowBefore=d.historyRow,countBefore=d.count;
      am1::Message m={id,metadata.contact,metadata.duration,false,true,metadata.contact,false};strcpy(m.path,path);
      if(!d.append(m)){fail("History full; message kept on relay",now);return;}
      d.nextId=id+1;
      if(!storage.save(d)){
        for(int i=0;i<countBefore;i++)d.messages[i]=d.messages[i+1];d.count=countBefore;d.nextId=nextBefore;d.historyRow=rowBefore;
        fail("Incoming index failed; relay keeps message",now);return;
      }
      storage.stamp(d.messages[0],uint32_t(time(nullptr)));
      d.wake(now);d.notify("New message from other box",now);d.lightCount=d.unread();d.lightStart=now;
    }
    // The path is the durable deduplication key, kept in the existing SD index.
    strcpy(ackKey,metadata.key);start(true,now);
  }
public:
  ~MessageReceiver(){close();}
  bool busy() const{return stage!=Idle;}
  const char* error() const{return failure;}
  void configure(const char* ip,uint16_t p,const char* auth,const char* device){host=ip;port=p;token=auth;identity=device;}
  void suspend(uint32_t now){close();lastPoll=now;polled=true;}
  void service(uint32_t now,am1::Experience& d,Storage& storage,bool allowed){
    if(!allowed || !storage.ready){if(busy())suspend(now);return;}
    if(stage==Idle){if(!polled || now-lastPoll>=(failure[0]?30000u:15000u))start(ackKey[0],now);return;}
    if(now-started>90000 || now-progress>20000){fail("Receive timed out; will retry",now);return;}
    if(stage==Connect){
      if(now-started>15000){fail("Relay connect timed out",now);return;}
      int ready=transport.connect();
      if(ready<0){fail("Relay TLS failed; check Wi-Fi/time",now);return;}
      if(!ready)return;
      stage=Request;progress=now;
    }
    if(stage==Request){
      int n=transport.write(request+requestSent,requestSize-requestSent);
      if(n<0 && !waiting()){fail("Receive connection lost",now);return;}
      if(n>0){requestSent+=size_t(n);progress=now;}
      if(requestSent==requestSize){memset(request,0,sizeof(request));stage=Header;}return;
    }
    if(stage==Header || stage==Body){
      int n=transport.read(chunk,sizeof(chunk));
      if(n<=0){if(n==0 || !waiting())fail("Incoming audio incomplete",now);return;}progress=now;size_t pos=0;
      while(stage==Header && pos<size_t(n)){
        if(headerSize>=sizeof(header)-1){fail("Receive header too large",now);return;}
        if(!chunk[pos]){fail("Receive header invalid",now);return;}
        header[headerSize++]=char(chunk[pos++]);header[headerSize]=0;
        if(headerSize>=4 && !memcmp(header+headerSize-4,"\r\n\r\n",4)){
          if(!prepareBody(d,storage,now))return;
        }
      }
      if(stage==Body)body(chunk+pos,size_t(n)-pos,now);return;
    }
    if(stage==Verify || stage==VerifyExisting){
      size_t n=file.read(chunk,sizeof(chunk));
      if(n){checked+=n;verifyCRC=am1upload::crcUpdate(verifyCRC,chunk,n);progress=now;return;}
      if(checked!=metadata.length || ~verifyCRC!=metadata.crc){fail("Incoming SD verification failed",now);return;}
      file.close();
      if(stage==Verify && SD.exists(path)){
        file=SD.open(path,FILE_READ);
        if(!file || file.size()!=metadata.length){fail("Incoming file conflict",now);return;}
        checked=0;verifyCRC=~uint32_t(0);stage=VerifyExisting;return;
      }
      commit(d,storage,now);
    }
  }
};
