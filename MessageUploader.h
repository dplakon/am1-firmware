#pragma once
#include "LinkScheduler.h"
#include "MessageProtocol.h"
#if defined(ARDUINO_ARCH_ESP32)
#include <esp_heap_caps.h>
#endif

class MessageUploader {
  using Operation=am1message::Operation;
  enum Stage { Idle, Hash, Connect, Header, Body, Response, Backoff, Success, Failure };
  Stage stage=Idle;
  File file;
  DeviceTransport& transport;
  uint8_t (&chunk)[2048];
  char (&response)[4096];
  char header[768]{},recipient[65]{},membership[37]{};
  am1message::Key key{};
  am1message::Response reply;
  const char *secret="",*deviceId="";
  size_t headerSize=0,bodyStart=0,buffered=0,offset=0,replySize=0,total=0,sent=0;
  uint32_t crc=0,started=0,progress=0,waitStart=0,waitMs=0;
  // Keep each TLS write below the S3 TCP segment size, even with record
  // overhead. Leave time for Wi-Fi to drain the queue between writes.
  static constexpr size_t writeLimit=1024;
  uint32_t lastWrite=0,writeDelay=0,writeWaits=0;
  unsigned attempt=0;
  int status=0;
  am1::Message message;
  const char* failure="";

  void closeSocket() { transport.close(); am1app::clearSensitiveBuffer(header); }
  void close() { closeSocket(); file.close(); secret=""; }
  void fail(const char* reason,const char* errorId="") {
    if (*errorId) transport.memory.failed(errorId);
    failure=reason; close(); stage=Failure;
  }
  void retry(uint32_t now,const char* reason) {
    int tlsCode=0;
    const int espCode=transport.takeError(tlsCode);
    unsigned freeRam=0,largest=0;
#if defined(ARDUINO_ARCH_ESP32)
    constexpr uint32_t caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    freeRam=heap_caps_get_free_size(caps);
    largest=heap_caps_get_largest_free_block(caps);
#endif
    const char* step=stage==Connect?"connect":stage==Header?"header":stage==Body?"body":stage==Response?"receipt":"setup";
    Serial.printf("[SEND] attempt=%u reason=%s status=%d sent=%u/%u elapsed=%u esp=0x%x tls=%d free=%u largest=%u stage=%s io=%d waits=%u idle=%u\n",
      attempt,reason,status,unsigned(sent),unsigned(total),unsigned(now-started),unsigned(espCode),tlsCode,freeRam,largest,
      step,transport.lastResult(),unsigned(writeWaits),unsigned(now-progress));
    file.close();
    closeSocket();
    waitStart=now; waitMs=am1message::errorDelay(attempt,1000,reply.retryAfter);
    if (attempt>=4) { fail(reason); return; }
    stage=Backoff;
  }
  void connectSocket(uint32_t now) {
    ++attempt;
    sent=offset=buffered=replySize=bodyStart=0; reply={}; status=0;
    started=progress=now;
    writeDelay=writeWaits=0;
    // Release the buffered SD reader during the peak TLS handshake allocation.
    file.close();
    response[0]=0;
    headerSize=am1message::buildRequest(header,sizeof(header),Operation::Send,deviceId,secret,key,recipient,message.id,total,membership);
    if (!headerSize) { fail("Send header error"); return; }
    if (!transport.begin(am1app::host,am1app::port,*membership ? "group_send" : "message_send")) { retry(now,"Link setup failed"); return; }
    stage=Connect;
  }
  void readResponse(uint32_t now) {
    int n=transport.read(response+replySize,sizeof(response)-replySize-1);
    if (n<0) { if (!DeviceTransport::waiting()) retry(now,"Send link lost"); return; }
    if (!n) transport.memory.failed("early_eof");
    if (n>0) { stage=Response; replySize+=n; response[replySize]=0; progress=now; }
    if (!bodyStart) {
      char* end=strstr(response,"\r\n\r\n");
      if (!end) {
        if (replySize==sizeof(response)-1) fail("Invalid send receipt","invalid_receipt");
        else if (!n) retry(now,sent<total?"Upload interrupted":"No send receipt");
        return;
      }
      bodyStart=end+4-response;
      if (!am1message::parseResponse(response,Operation::Send,reply)) { fail("Invalid send receipt","invalid_receipt"); return; }
      status=reply.status;
      transport.memory.responseStatus(status);
      if (status==503) { retry(now,"Server unavailable"); return; }
      if (status>=400) {
        waitStart=now;
        waitMs=status==404 ? am1message::errorDelay(attempt,am1app::kDisabledMs,reply.retryAfter) : reply.retryAfter;
        fail(status==404 ? "Messages unavailable" : status==401 ? "Check app link" : "Could not deliver");
        return;
      }
    }
    auto receipt=am1message::parseReceipt(reply,Operation::Send,key,response+bodyStart,replySize-bodyStart,!n);
    if (receipt==am1message::Receipt::Matched && sent==total) {
      Serial.printf("[SEND] queued bytes=%u elapsed=%u waits=%u\n",unsigned(sent),unsigned(now-started),unsigned(writeWaits));
      waitMs=0; close(); stage=Success;
    } else if (receipt!=am1message::Receipt::Incomplete || replySize==sizeof(response)-1) {
      fail("Invalid send receipt","invalid_receipt");
    } else if (!n) retry(now,"No send receipt");
  }
public:
  explicit MessageUploader(LinkScheduler& link):transport(link.transport),chunk(link.buffers.chunk),response(link.buffers.response){}
  ~MessageUploader() { if (busy()) close(); }
  bool busy() const { return stage>=Hash && stage<=Backoff; }
  bool waitingToRetry() const { return stage==Backoff; }
  bool finished() const { return stage==Success || stage==Failure; }
  bool delivered() const { return stage==Success; }
  bool unauthorized() const { return status==401; }
  const char* error() const { return failure; }
  void notifyFailure(am1::Experience& device,uint32_t now) const { device.notify(error(),now); }
  bool groupUpload() const { return membership[0]!=0; }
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
      if (buffered!=total) { fail("SD read failed","sd_read_failed"); return; }
      if (!am1message::makeKey(key,deviceId,message.id,~crc)) { fail("Invalid recording ID"); return; }
      connectSocket(now); return;
    }
    if (stage==Backoff) {
      if (now-waitStart>=waitMs) connectSocket(now);
      return;
    }
    if (now-started>am1audio::transferTimeoutMs || now-progress>20000) { transport.memory.timedOut(); retry(now,"Send timed out"); return; }
    if (stage==Connect) {
      int connected=transport.connect();
      if (connected<0) retry(now,"Secure link failed");
      if (connected>0) {
        file=SD.open(message.path,FILE_READ);
        if (!file || file.size()!=total) { fail("SD read failed","sd_read_failed"); return; }
        crc=~uint32_t(0);
        stage=Header; progress=now;
      }
      return;
    }
    if (stage==Response) { readResponse(now); return; }
    if (stage==Header) {
      int n=transport.write(header+offset,headerSize-offset);
      if (n<0 && !DeviceTransport::waiting()) { retry(now,"Send header failed"); return; }
      if (n>0) { offset+=n; progress=now; }
      if (offset==headerSize) { am1app::clearSensitiveBuffer(header); offset=0; stage=Body; }
      return;
    }
    if (now-lastWrite<writeDelay) return;
    if (offset==buffered) {
      if (sent==total) { transport.memory.requestSent(); file.close(); stage=Response; return; }
      // A disabled or rate-limited endpoint can reply before consuming the WAV.
      readResponse(now);
      if (stage!=Body) return;
      buffered=file.read(chunk,std::min(sizeof(chunk),total-sent)); offset=0;
      if (!buffered) { fail("SD read failed","sd_read_failed"); return; }
      // Never finish sending a replacement file under the original draft's key.
      crc=am1message::crcUpdate(crc,chunk,buffered);
      if (sent+buffered==total) {
        am1message::Key check;
        if (!am1message::makeKey(check,deviceId,message.id,~crc) || strcmp(check,key)) {
          fail("Recording changed","recording_changed"); return;
        }
      }
    }
    int n=transport.write(chunk+offset,std::min(writeLimit,buffered-offset));
    lastWrite=now;
    if (n<0 && !DeviceTransport::waiting()) { retry(now,"Upload interrupted"); return; }
    if (n<=0) {
      // Retry the identical pointer and length on WANT_READ/WANT_WRITE.
      // Never advance the SD cursor or enter receipt mode on backpressure.
      ++writeWaits; writeDelay=10; return;
    }
    offset+=n; sent+=n; progress=now; writeDelay=5;
  }
};
