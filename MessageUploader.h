#pragma once
#include "DeviceTransport.h"
#include "MessageProtocol.h"

class MessageUploader {
  using Operation=am1message::Operation;
  enum Stage { Idle, Hash, Connect, Header, Body, Response, Backoff, Success, Failure };
  Stage stage=Idle;
  File file;
  DeviceTransport transport;
  uint8_t chunk[2048];
  char header[768]{},response[4096]{},recipient[65]{},membership[37]{};
  am1message::Key key{};
  am1message::Response reply;
  const char *secret="",*deviceId="";
  size_t headerSize=0,bodyStart=0,buffered=0,offset=0,replySize=0,total=0,sent=0;
  uint32_t crc=0,started=0,progress=0,waitStart=0,waitMs=0;
  unsigned attempt=0;
  int status=0;
  am1::Message message;
  const char* failure="";

  void closeSocket() { transport.close(); am1app::clearSensitiveBuffer(header); }
  void close() { closeSocket(); file.close(); secret=""; }
  void fail(const char* reason) { failure=reason; close(); stage=Failure; }
  void retry(uint32_t now) {
    closeSocket();
    waitStart=now; waitMs=am1message::errorDelay(attempt,1000,reply.retryAfter);
    if (attempt>=4) { fail("Send failed"); return; }
    stage=Backoff;
  }
  void connectSocket(uint32_t now) {
    ++attempt;
    sent=offset=buffered=replySize=bodyStart=0; reply={}; status=0;
    started=progress=now;
    if (!file.seek(0)) { fail("SD read failed"); return; }
    headerSize=am1message::buildRequest(header,sizeof(header),Operation::Send,deviceId,secret,key,recipient,message.id,total,membership);
    if (!headerSize) { fail("Send header error"); return; }
    if (!transport.begin(am1app::host,am1app::port)) { retry(now); return; }
    stage=Connect;
  }
  void readResponse(uint32_t now) {
    int n=transport.read(response+replySize,sizeof(response)-replySize-1);
    if (n<0) { if (!DeviceTransport::waiting()) retry(now); return; }
    if (n>0) { stage=Response; replySize+=n; response[replySize]=0; progress=now; }
    if (!bodyStart) {
      char* end=strstr(response,"\r\n\r\n");
      if (!end) {
        if (replySize==sizeof(response)-1) fail("Invalid send receipt");
        else if (!n) retry(now);
        return;
      }
      bodyStart=end+4-response;
      if (!am1message::parseResponse(response,Operation::Send,reply)) { fail("Invalid send receipt"); return; }
      status=reply.status;
      if (status==503) { retry(now); return; }
      if (status>=400) {
        waitStart=now;
        waitMs=status==404 ? am1message::errorDelay(attempt,am1app::kDisabledMs,reply.retryAfter) : reply.retryAfter;
        fail(status==404 ? "Messages unavailable" : status==401 ? "Check app link" : "Could not deliver");
        return;
      }
    }
    auto receipt=am1message::parseReceipt(reply,Operation::Send,key,response+bodyStart,replySize-bodyStart,!n);
    if (receipt==am1message::Receipt::Matched && sent==total) {
      waitMs=0; close(); stage=Success;
    } else if (receipt!=am1message::Receipt::Incomplete || replySize==sizeof(response)-1) {
      fail("Invalid send receipt");
    } else if (!n) retry(now);
  }
public:
  ~MessageUploader(){ close(); }
  bool busy() const { return stage>=Hash && stage<=Backoff; }
  bool waitingToRetry() const { return stage==Backoff; }
  bool finished() const { return stage==Success || stage==Failure; }
  bool delivered() const { return stage==Success; }
  bool unauthorized() const { return status==401; }
  const char* error() const { return failure; }
  int contact() const { return message.contact; }
  int id() const { return message.id; }
  int percent() const { return total ? int(sent*100/total) : 0; }
  const char* phase() const {
    if (stage==Backoff) return "Waiting to retry";
    if (stage==Hash) return "Checking audio";
    if (stage==Connect) return "Connecting securely";
    return stage==Response ? "Waiting for receipt" : "Uploading voice";
  }
  void reset(){ close(); stage=Idle; }
  void cancel(){ if (busy()) fail("Canceled; draft kept"); }
  bool begin(const am1::Message& draft,const char* device,const char* token,const char* to,uint32_t now) {
    reset(); status=0; membership[0]=0;
    if (now-waitStart<waitMs) { fail(failure[0] ? failure : "Try again later"); return false; }
    if (!validUUID(device) || !am1app::validSecret(token)) { fail("Check app link"); return false; }
    if (!am1app::validMessageUserId(to,strlen(to))) { fail("Could not deliver"); return false; }
    secret=token; deviceId=device; strcpy(recipient,to);
    message=draft; sent=buffered=0; attempt=0; crc=~uint32_t(0); failure=""; waitMs=0;
    file=SD.open(draft.path,FILE_READ);
    uint8_t wav[44]; am1wav::Info info;
    total=file ? file.size() : 0;
    if (!file || !am1wav::parse(wav,file.read(wav,44),total,info) || info.rate!=am1audio::sampleRate
        || info.frames<am1audio::minFrames || info.frames>am1audio::maxFrames || !file.seek(0)) {
      fail("Audio unavailable"); return false;
    }
    stage=Hash; return true;
  }
  bool beginGroup(const am1::Message& draft,const char* device,const char* token,const char* groupId,
                  const char* membershipId,uint32_t now) {
    if (!validUUID(groupId) || !validUUID(membershipId)) { fail("Check group"); return false; }
    if (!begin(draft,device,token,groupId,now)) return false;
    strcpy(membership,membershipId);
    return true;
  }
  void service(uint32_t now) {
    if (!busy()) return;
    if (stage==Hash) {
      size_t n=file.read(chunk,sizeof(chunk));
      if (n) { crc=am1message::crcUpdate(crc,chunk,n); buffered+=n; return; }
      if (buffered!=total) { fail("SD read failed"); return; }
      if (!am1message::makeKey(key,deviceId,message.id,~crc)) { fail("Invalid recording ID"); return; }
      connectSocket(now); return;
    }
    if (stage==Backoff) {
      if (now-waitStart>=waitMs) connectSocket(now);
      return;
    }
    if (now-started>am1audio::transferTimeoutMs || now-progress>20000) { retry(now); return; }
    if (stage==Connect) {
      int connected=transport.connect();
      if (connected<0) retry(now);
      if (connected>0) { stage=Header; progress=now; }
      return;
    }
    if (stage==Response) { readResponse(now); return; }
    if (stage==Header) {
      int n=transport.write(header+offset,headerSize-offset);
      if (n<0 && !DeviceTransport::waiting()) { retry(now); return; }
      if (n>0) { offset+=n; progress=now; }
      if (offset==headerSize) { am1app::clearSensitiveBuffer(header); offset=0; stage=Body; }
      return;
    }
    if (offset==buffered) {
      if (sent==total) { stage=Response; return; }
      // A disabled or rate-limited endpoint can reply before consuming the WAV.
      readResponse(now);
      if (stage!=Body) return;
      buffered=file.read(chunk,std::min(sizeof(chunk),total-sent)); offset=0;
      if (!buffered) { fail("SD read failed"); return; }
    }
    int n=transport.write(chunk+offset,buffered-offset);
    if (n<0 && !DeviceTransport::waiting()) {
      stage=Response; readResponse(now); return;
    }
    if (n>0) { offset+=n; sent+=n; progress=now; }
  }
};
