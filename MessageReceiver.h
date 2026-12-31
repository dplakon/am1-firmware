#pragma once
#include "ContactBook.h"
#include "LinkScheduler.h"
#include "MessageProtocol.h"

class MessageReceiver {
  using Operation=am1message::Operation;
  enum Stage { Idle,Connect,Request,Header,Body,Verify };
  Stage stage=Idle;
  Operation operation=Operation::Poll;
  LinkScheduler::Polls& polls;
  DeviceTransport& transport;
  File file;
  char (&header)[4096];
  char request[512]{},path[64]{},temp[72]{};
  am1message::Key ackKey{};
  uint8_t (&chunk)[2048];
  uint8_t wav[44];
  size_t requestSize=0,sent=0,headerSize=0,received=0;
  uint32_t started=0,progress=0,lastPoll=0,delayMs=0,crc=0;
  unsigned failures=0;
  bool ownsTemp=false,checkCredential=false;
  int contact=-1;
  am1message::Response metadata;
  const char* failure="";

  void closeSocket() { transport.close(); am1app::clearSensitiveBuffer(request); }
  void close() {
    closeSocket(); file.close();
    if (ownsTemp) { SD.remove(temp); ownsTemp=false; }
    stage=Idle;
  }
  void fail(const char* reason,uint32_t now,uint32_t minimum=am1message::pollInterval) {
    failure=reason;
    if (failures<16) ++failures;
    // Start at the normal polling interval even on the first outage.
    delayMs=am1message::errorDelay(failures,minimum,metadata.retryAfter);
    lastPoll=now; close();
  }
  void finish(uint32_t now) {
    close(); failure=""; failures=0; lastPoll=now; delayMs=am1message::pollInterval;
  }
  void responseFailure(const char* errorId,const char* reason,uint32_t now) {
    transport.memory.failed(errorId);
    fail(reason,now);
  }
  void linkFailure(uint32_t now,const char* step,const char* reason) {
    transport.logFailure(Serial,"INBOX",step);
    fail(reason,now);
  }
  void start(uint32_t now,const char* device,const char* secret) {
    close(); metadata={};
    operation=*ackKey ? Operation::Ack : Operation::Poll;
    requestSize=am1message::buildRequest(request,sizeof(request),operation,device,secret,ackKey);
    sent=headerSize=received=0; header[0]=0; started=progress=now;
    if (!requestSize) { fail("Inbox request error",now); return; }
    if (!transport.begin(am1app::host,am1app::port,operation==Operation::Ack ? "message_ack" : "message_next")) { linkFailure(now,"setup","Receive link failed"); return; }
    stage=Connect;
  }
  void queueAck(uint32_t now) {
    strcpy(ackKey,metadata.key);
    finish(now); delayMs=0;
  }
  bool verifyFile(const char* filename,uint32_t now) {
    file=SD.open(filename,FILE_READ);
    if (!file || file.size()!=metadata.length) { fail("Audio size mismatch",now); return false; }
    received=0; crc=~uint32_t(0); stage=Verify; return true;
  }
  bool validAudio() const {
    am1wav::Info info;
    return received==metadata.length && ~crc==metadata.crc && am1wav::parse(wav,44,received,info)
        && info.rate==am1audio::sampleRate && uint64_t(info.frames)*1000/info.rate==metadata.duration;
  }
  void checkBytes(const uint8_t* data,size_t size) {
    if (received<44) memcpy(wav+received,data,std::min(size,44-received));
    crc=am1message::crcUpdate(crc,data,size); received+=size;
  }
  bool prepareBody(Storage& storage,const ContactBook& book,uint32_t now) {
    if (!am1message::parseResponse(header,operation,metadata)) { responseFailure("bad_headers","Invalid server reply",now); return false; }
    transport.memory.responseStatus(metadata.status);
    if (metadata.status==401) {
      checkCredential=true;
      fail("Check app link",now); return false;
    }
    if (metadata.status==404 && operation==Operation::Ack) { ackKey[0]=0; finish(now); return false; }
    if (metadata.status>=400) {
      if (metadata.status==404) fail("Messages unavailable",now,am1app::kDisabledMs);
      else fail("Receive unavailable",now);
      return false;
    }
    if (metadata.status==204) {
      polls.direct=false;
      finish(now);
      if (!polls.legacy) delayMs=0;
      return false;
    }
    if (operation==Operation::Ack) { stage=Body; return true; }
    am1receive::messagePath(metadata.key,path);
    if (strtoul(metadata.key+strlen(metadata.key)-8,nullptr,16)!=metadata.crc) {
      responseFailure("invalid_audio","Audio check failed",now); return false;
    }
    if (storage.wasDeleted(path)) { queueAck(now); return false; }
    contact=book.find(metadata.sender);
    if (contact<0 || !book.ready) { responseFailure("missing_contact","Waiting for contacts",now); return false; }
    const auto state=am1store::messagePathState(path);
    if (state==am1store::PathState::Unknown) { responseFailure("file_error","Receive file error",now); return false; }
    if (state==am1store::PathState::Present) {
      // Replay or reset after rename. Check the committed bytes in place,
      // even when there is no longer enough space for a second copy.
      closeSocket(); verifyFile(path,now); return false;
    }
    if (!book.items[contact].active) { responseFailure("missing_contact","Waiting for contacts",now); return false; }
    if (!storage.canFit(uint64_t(metadata.length)+8192)) { responseFailure("storage_full","SD full",now); return false; }
    snprintf(temp,sizeof(temp),"%s.part",path);
    if (SD.exists(temp) && !SD.remove(temp)) { responseFailure("file_error","Receive file error",now); return false; }
    file=SD.open(temp,FILE_WRITE); ownsTemp=bool(file);
    if (!file) { responseFailure("save_failed","Receive save failed",now); return false; }
    crc=~uint32_t(0); stage=Body; return true;
  }
  void checkAck(uint32_t now,bool endOfStream) {
    auto receipt=am1message::parseReceipt(metadata,operation,ackKey,header,received,endOfStream);
    if (receipt==am1message::Receipt::Matched) {
      ackKey[0]=0; finish(now);
      if (!polls.legacy) { polls.direct=true; delayMs=0; }
    }
    else if (receipt==am1message::Receipt::Invalid || endOfStream) responseFailure("invalid_receipt","Invalid receipt",now);
  }
  void body(const uint8_t* bytes,size_t size,uint32_t now) {
    if (operation==Operation::Ack) {
      // Header parsing is complete. Reuse its buffer for the bounded wire receipt.
      if (size>sizeof(header)-received) { responseFailure("invalid_receipt","Invalid receipt",now); return; }
      memcpy(header+received,bytes,size); received+=size;
      checkAck(now,false); return;
    }
    if (size>metadata.length-received) { responseFailure("oversize","Receive write failed",now); return; }
    if (file.write(bytes,size)!=size) { responseFailure("short_write","Receive write failed",now); return; }
    checkBytes(bytes,size);
    if (received<metadata.length) return;
    if (!validAudio()) { responseFailure("invalid_audio","Audio check failed",now); return; }
    file.flush(); file.close(); closeSocket();
    verifyFile(temp,now);
  }
  void commit(am1::Experience& device,Storage& storage,uint32_t now) {
    file.close();
    networkMemory::Operation recording;
    recording.start("message_next");
    recording.record("sd_commit","before");
    if (!validAudio()) { recording.record("sd_commit","after","readback_failed"); fail("SD check failed",now); return; }
    auto existing=storage.byPath(path);
    if (!storage.ready || (existing && (existing->contact!=contact || existing->duration!=metadata.duration))) {
      recording.record("sd_commit","after","index_error");
      fail("Message index error",now); return;
    }
    if (ownsTemp) {
      if (am1store::messagePathState(path)!=am1store::PathState::Missing || !SD.rename(temp,path)) {
        recording.record("sd_commit","after","rename_failed");
        fail("Receive save failed",now); return;
      }
      ownsTemp=false;
      storage.space(device); // Include the WAV before the index admission check.
    }
    if (!existing) {
      int id=storage.unusedId(device.nextId);
      if (id<0 || id>=2000000000) {
        recording.record("sd_commit","after","id_unavailable");
        fail(storage.idsExhausted()?"Message IDs full":"Checking audio IDs",now); return;
      }
      am1::Message message={id,contact,metadata.duration,false,true,contact,false};
      strcpy(message.path,path); storage.stamp(message,uint32_t(time(nullptr)));
      device.nextId=id+1;
      if (!device.append(message) || !storage.save(device)) {
        recording.record("sd_commit","after","index_save_failed");
        fail("Receive index error",now); return;
      }
      storage.space(device); device.wake(now); device.notify("New message",now);
      device.lightCount=device.unread(); device.lightStart=now;
    }
    recording.record("sd_commit","after");
    queueAck(now);
  }
public:
  explicit MessageReceiver(LinkScheduler& link):polls(link.polls),transport(link.transport),header(link.buffers.response),chunk(link.buffers.chunk){}
  ~MessageReceiver() { if (busy()) close(); }
  bool due(uint32_t now) const { return busy() || ((*ackKey || polls.legacy || polls.direct) && now-lastPoll>=delayMs); }
  bool savingMessage() const { return ownsTemp || stage==Verify; }
  bool busy() const { return stage!=Idle; }
  const char* error() const { return failure; }
  bool takeCredentialCheck() { bool needed=checkCredential; checkCredential=false; return needed; }
  void clearAssignment(uint32_t now) { ackKey[0]=0; finish(now); }
  void suspend(uint32_t now) {
    if (busy()) { close(); lastPoll=now; delayMs=am1message::pollInterval; }
  }
  void service(uint32_t now,am1::Experience& device,Storage& storage,const ContactBook& book,
               bool allowed,const char* uuid,const char* secret) {
    if (!allowed || !storage.ready || !*secret) { suspend(now); return; }
    if (stage==Idle) { if (due(now)) start(now,uuid,secret); return; }
    if (now-started>am1audio::transferTimeoutMs || now-progress>20000) { transport.memory.timedOut(); linkFailure(now,"timeout","Receive timed out"); return; }
    if (stage==Connect) {
      int ready=transport.connect();
      if (ready<0) linkFailure(now,"connect","Secure link failed");
      if (ready>0) { stage=Request; progress=now; }
      return;
    }
    if (stage==Request) {
      int n=transport.write(request+sent,requestSize-sent);
      if (n<0 && !DeviceTransport::waiting()) { linkFailure(now,"write","Receive link lost"); return; }
      if (n>0) { sent+=n; progress=now; }
      if (sent==requestSize) { transport.memory.requestSent(); am1app::clearSensitiveBuffer(request); stage=Header; }
      return;
    }
    if (stage==Verify) {
      size_t n=file.read(chunk,sizeof(chunk));
      if (n) { checkBytes(chunk,n); progress=now; }
      else commit(device,storage,now);
      return;
    }
    int n=transport.read(chunk,sizeof(chunk));
    if (!n && stage==Body && operation==Operation::Ack && !metadata.hasLength) { checkAck(now,true); return; }
    if (!n) transport.memory.failed("early_eof");
    if (n<=0) { if (!n || !DeviceTransport::waiting()) linkFailure(now,"read","Incomplete response"); return; }
    progress=now; size_t pos=0;
    while (stage==Header && pos<size_t(n)) {
      if (!chunk[pos] || headerSize==sizeof(header)-1) { responseFailure("bad_headers","Invalid server reply",now); return; }
      header[headerSize++]=char(chunk[pos++]); header[headerSize]=0;
      if (headerSize>=4 && !memcmp(header+headerSize-4,"\r\n\r\n",4) && !prepareBody(storage,book,now)) return;
    }
    if (stage==Body) body(chunk+pos,size_t(n)-pos,now);
  }
};
