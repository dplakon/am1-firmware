#pragma once
#include <SD.h>
#include "RelayTransport.h"
#include "DeviceIdentity.h"
#include "Experience.h"
#include "Wav.h"
#include "UploadProtocol.h"

// Main-loop, nonblocking HTTPS uploader. SD reads and display SPI access stay on
// the same thread. It holds no recording-sized RAM buffer and never runs I2S.
class MessageUploader {
  enum Stage { Idle, Hash, Connect, Header, Body, Response, Success, Failure };
  Stage stage=Idle;
  File file;
  RelayTransport transport;
  uint8_t chunk[2048];size_t buffered=0,offset=0;
  char header[1024]={},response[4096]={},key[64]={},deviceId[37]={},peerId[37]={},auth[65]={},hostIP[128]={};
  size_t headerSize=0,replySize=0,total=0,sent=0;
  uint32_t crc=~uint32_t(0),started=0,lastProgress=0,connectStarted=0;
  uint16_t port=0;
  am1::Message message;
  const char* failure="";
  static bool waiting(){return errno==EAGAIN || errno==EWOULDBLOCK || errno==EINPROGRESS;}
  void close(){transport.close();file.close();memset(auth,0,sizeof(auth));memset(header,0,sizeof(header));}
  void fail(const char* text){failure=text;close();stage=Failure;}
  void connectSocket(uint32_t now){
    if(!transport.begin(hostIP,port)){fail("Check clock/relay setup; draft kept");return;}
    stage=Connect;connectStarted=lastProgress=now;offset=0;
  }
  int write(const uint8_t* data,size_t size){return transport.write(data,size);}

public:
  ~MessageUploader(){close();}
  bool busy() const{return stage>=Hash && stage<=Response;}
  bool finished() const{return stage==Success || stage==Failure;}
  bool delivered() const{return stage==Success;}
  const char* error() const{return failure;}
  int contact() const{return message.contact;}
  int id() const{return message.id;}
  const char* receipt() const{return key;}
  int percent() const{return total?int(sent*100/total):0;}
  const char* phase() const{return stage==Hash?"Checking audio":stage==Connect?"Connecting securely":stage==Response?"Waiting for receipt":"Uploading voice";}
  void reset(){close();stage=Idle;}
  void cancel(){if(busy())fail("Send canceled; draft kept");}
  bool begin(const am1::Message& draft,const char* host,uint16_t targetPort,const char* token,const char* device,const char* peer,uint32_t now){
    reset();failure="";message=draft;started=lastProgress=now;sent=offset=buffered=replySize=0;crc=~uint32_t(0);response[0]=0;
    if(strlen(token)!=64 || !validUUID(device) || !validUUID(peer) || strlen(host)>=sizeof(hostIP) || targetPort!=443){fail("Configure relay first; see README");return false;}
    for(const char* p=token;*p;p++)if(!strchr("0123456789abcdef",*p)){fail("Receiver token invalid");return false;}
    strcpy(auth,token);strcpy(deviceId,device);strcpy(peerId,peer);strcpy(hostIP,host);port=targetPort;
    file=SD.open(draft.path,FILE_READ);uint8_t h[44];am1wav::Info info;size_t got=file?file.read(h,44):0;total=file?file.size():0;
    if(!file || !am1wav::parse(h,got,total,info) || info.rate!=32000 || info.frames<16000 || info.frames>640000 || !file.seek(0)){
      fail("WAV unavailable; draft kept");return false;
    }
    stage=Hash;return true;
  }
  void service(uint32_t now){
    if(!busy())return;
    if(now-started>90000 || now-lastProgress>20000){fail("Send timed out; retry draft");return;}
    if(stage==Hash){
      size_t n=file.read(chunk,sizeof(chunk));
      if(n){crc=am1upload::crcUpdate(crc,chunk,n);buffered+=n;lastProgress=now;return;}
      if(buffered!=total || !file.seek(0)){fail("SD read failed; draft kept");return;}
      snprintf(key,sizeof(key),"%s-%d-%08lx",deviceId,message.id,(unsigned long)(~crc));
      int length=snprintf(header,sizeof(header),
        "POST /api/messages HTTP/1.1\r\nHost: %s:%u\r\nAuthorization: Bearer %s\r\nContent-Type: application/octet-stream\r\nContent-Length: %lu\r\nX-AM1-Device: %s\r\nX-AM1-Recording: %d\r\nX-AM1-To: %s\r\nIdempotency-Key: %s\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
        hostIP,port,auth,(unsigned long)total,deviceId,message.id,peerId,key);
      memset(auth,0,sizeof(auth));
      if(length<0 || size_t(length)>=sizeof(header)){fail("Upload header too large");return;}
      headerSize=length;buffered=offset=0;connectSocket(now);return;
    }
    if(stage==Connect){
      if(now-connectStarted>15000){fail("Relay connect timed out; draft kept");return;}
      int ready=transport.connect();
      if(ready<0){fail("Relay TLS failed; check Wi-Fi/time");return;}
      if(!ready)return;
      stage=Header;lastProgress=now;
    }
    if(stage==Header){
      int n=write(reinterpret_cast<const uint8_t*>(header)+offset,headerSize-offset);
      if(n<0 && !waiting()){fail("Connection lost; retry draft");return;}
      if(n>0){offset+=size_t(n);lastProgress=now;}
      if(offset==headerSize){memset(header,0,sizeof(header));offset=buffered=0;stage=Body;}
      return;
    }
    if(stage==Body){
      if(offset==buffered){
        if(sent==total){file.close();stage=Response;return;}
        buffered=file.read(chunk,std::min(sizeof(chunk),total-sent));offset=0;
        if(!buffered){fail("SD read failed; draft kept");return;}
      }
      int n=write(chunk+offset,buffered-offset);
      if(n<0 && !waiting()){fail("Connection lost; retry draft");return;}
      if(n>0){offset+=size_t(n);sent+=size_t(n);lastProgress=now;}
      return;
    }
    if(stage==Response){
      int n=transport.read(response+replySize,sizeof(response)-replySize-1);
      if(n>0){replySize+=size_t(n);response[replySize]=0;lastProgress=now;}
      else if(n==0 || !waiting()){fail("No receipt; retry same draft");return;}
      int status=0;auto reply=am1upload::parseReply(response,replySize,key,status);
      if(reply==am1upload::Accepted){close();stage=Success;}
      else if(reply==am1upload::Rejected){fail(status==401?"Pairing rejected; draft kept":status==403?"Boxes not paired; draft kept":status==429?"Daily send limit; draft kept":status==507?"Peer queue full; draft kept":status==503?"Relay unavailable; draft kept":"Relay rejected audio; draft kept");}
      else if(reply==am1upload::Malformed || replySize==sizeof(response)-1)fail("Invalid receipt; draft kept");
    }
  }
};
