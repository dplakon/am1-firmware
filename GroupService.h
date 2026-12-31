#pragma once
#include "LinkScheduler.h"
#include "GroupProtocol.h"

// One non-blocking exchange at a time. Poll against the last synced revision.
// No group data enters the direct receiver, including on a downgraded server.
class GroupService {
  enum Action { Config, Mute, Poll, Confirm, Ack };
  enum Phase { Idle, Start, Connect, Write, Header, Body, Verify };
  static constexpr const char* temporary="/am1-box/group.part";
  LinkScheduler::Polls& polls;
  bool refresh=false, checkMutes=true;
  DeviceTransport& socket;
  File file;
  Phase phase=Idle;
  Action action=Config;
  am1group::Snapshot snapshot;
  am1group::Delivery delivery;
  int slot=-1,status=0;
  uint32_t started=0,progress=0,last=0,delayMs=0,generation=0;
  uint32_t length=0,crc=0,received=0;
  unsigned failures=0;
  bool ackPending=false,staged=false;
  const char* failure="";
  // Reuse the same bounded workspace for request, headers, JSON and SD verification.
  char (&buffer)[4096];
  uint8_t (&bytes)[2048];
  char (&largePage)[am1app::kSnapshotBytes+1];
  uint8_t wav[44]{};
  size_t filled=0,sent=0;

  void close() {
    if (inExchange()) socket.close();
    file.close();
    if (phase==Write || phase==Connect) am1app::clearSensitiveBuffer(buffer);
  }
  void schedule(Action next) {
    close(); action=next; phase=Start;
  }
  void finish(uint32_t now,const char* reason="",uint32_t minimum=am1message::pollInterval,const char* step="reply") {
    if (*reason) {
      socket.logFailure(Serial,"GROUP",step);
      Serial.printf("[GROUP] reason=%s\n",reason);
    }
    suspend(); failure=reason; last=now;
    if (*reason) {
      if (failures<16) ++failures;
      delayMs=am1message::errorDelay(failures,minimum,0);
    } else { failures=0; delayMs=minimum; }
  }
  void responseFailure(uint32_t now,const char* errorId,const char* reason) {
    socket.memory.failed(errorId);
    finish(now,reason);
  }
  void linkFailure(uint32_t now,const char* step,const char* reason) {
    finish(now,reason,am1message::pollInterval,step);
  }
  void start(GroupBook& groups,uint32_t now,const char* uuid,const char* secret) {
    const char* names[]={"config","mute","next","confirm","ack"};
    char fields[320]{};
    if (action==Config && snapshot.offset) {
      snprintf(fields,sizeof(fields),"X-AM1-Offset: %u\r\nX-AM1-Revision: %" PRIu64 "\r\n",
               unsigned(snapshot.offset),snapshot.revision);
    } else if (action==Mute) {
      const GroupEntry* item=groups.get(slot);
      if (!item || !item->pending) { finish(now,"Group changed"); return; }
      snprintf(fields,sizeof(fields),"X-AM1-Membership: %s\r\nX-AM1-Muted: %d\r\n"
               "X-AM1-Revision: %u\r\nIdempotency-Key: %s\r\n",item->membershipId,item->muted,
               unsigned(item->muteRevision),item->key);
    } else if (action==Poll) {
      delivery={};
      snprintf(fields,sizeof(fields),"X-AM1-Revision: %" PRIu64 "\r\n",groups.revision);
    } else if (action==Ack || action==Confirm) {
      snprintf(fields,sizeof(fields),"X-AM1-Delivery: %s\r\nX-AM1-Membership: %s\r\n"
               "X-AM1-Revision: %" PRIu64 "\r\n",delivery.id,delivery.membership,groups.revision);
    }
    phase=Connect; // Wipe even a partial request if formatting or TLS setup fails.
    int n=snprintf(buffer,1024,"%s /api/device/box/groups/%s HTTP/1.1\r\nHost: %s\r\n"
        "X-AM1-Device: %s\r\nAuthorization: Bearer %s\r\nX-AM1-Groups: 1\r\n%s"
        "Content-Length: 0\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
        action==Poll || action==Config ? "GET" : "POST",names[action],am1app::host,uuid,secret,fields);
    filled=0; sent=received=0; started=progress=now;
    if (n<=0 || n>=1024) { finish(now,"Group request error"); return; }
    static constexpr const char* routes[]={"group_config","group_mute","group_next","group_confirm","group_ack"};
    if (!socket.begin(am1app::host,am1app::port,routes[action])) { linkFailure(now,"setup","Group link failed"); return; }
    filled=n;
  }
  void afterConfig(GroupBook& groups,uint32_t now) {
    generation=groups.generation;
    if (snapshot.more) { schedule(Config); return; }
    failure="";
    refresh=false;
    polls.compareGroups=false;
    checkMutes=true;
    continueCycle(groups,now);
  }
  void continueCycle(GroupBook& groups,uint32_t now) {
    if (checkMutes) {
      for (int i=0;i<groups.count;++i) {
        auto entry=groups.get(i);
        if (!entry) { finish(now,"Group card error"); return; }
        if (entry->active && entry->pending) { slot=i; schedule(Mute); return; }
      }
      checkMutes=false;
    }
    if (groups.count && (polls.legacy || polls.group)) schedule(Poll);
    else {
      polls.group=false;
      finish(now,"",polls.legacy ? am1message::pollInterval : 0);
    }
  }
  void afterHeader(GroupBook& groups,uint32_t now) {
    if (!am1group::headers(buffer,action==Poll,status,delivery,length)) {
      responseFailure(now,"invalid_reply","Invalid group reply"); return;
    }
    socket.memory.responseStatus(status);
    if (action==Ack && (status==204 || status==404)) {
      ackPending=false;
      polls.group=true;
      finish(now,"",polls.legacy ? 1000 : 0);
      return;
    }
    if (action==Config && status==404) {
      groups.sync=GroupSync::Unsupported; finish(now,"",am1app::kDisabledMs); return;
    }
    if (action==Mute && (status==200 || status==409 || status==404)) {
      refresh=true;
      // Fetch the authoritative revision, including any edit made after the reply.
      finish(now,"",status==200 ? 100 : 1000); return;
    }
    if (action==Poll && status==409) refresh=true;
    if (status>=400) {
      finish(now,status==401 ? "Check app link" : status==409 ? "Group changed" : "Groups unavailable");
      return;
    }
    if (action==Confirm || action==Ack) { responseFailure(now,"invalid_reply","Invalid group reply"); return; }
    if (action==Poll) {
      if (status==204) { polls.group=false; finish(now,"",polls.legacy ? am1message::pollInterval : 0); return; }
      slot=groups.find(delivery.group);
      const GroupEntry* entry=groups.get(slot);
      if (!entry || !entry->active || strcmp(entry->membershipId,delivery.membership)) {
        finish(now,"Group changed"); return;
      }
      if (SD.totalBytes()<SD.usedBytes()+length+8192+Storage::reserveBytes) { responseFailure(now,"storage_full","Group card full"); return; }
      file=SD.open(temporary,FILE_WRITE);
      if (!file) { responseFailure(now,"save_failed","Group save failed"); return; }
      staged=true;
    }
    if (!length) { responseFailure(now,"invalid_reply","Invalid group reply"); return; }
    phase=Body;
  }
  void body(GroupBook& groups,am1::Experience& device,const uint8_t* bytes,size_t n,uint32_t now) {
    if (n>length-received) { responseFailure(now,"invalid_body","Invalid group size"); return; }
    if (action==Config) {
      char* page=length<=sizeof(buffer) ? buffer : largePage;
      memcpy(page+received,bytes,n);
      received+=n;
      if (received==length) {
        socket.close();
        if (!snapshot.parse({page,page+received},groups,device,now)) {
          groups.discard(); finish(now,groups.full ? "Group list full" : "Group sync failed"); return;
        }
        afterConfig(groups,now);
      }
      return;
    }
    if (file.write(bytes,n)!=n) { responseFailure(now,"short_write","Group write failed"); return; }
    received+=n;
    if (received<length) return;
    file.flush(); close();
    file=SD.open(temporary,FILE_READ);
    if (!file || file.size()!=length) { finish(now,"Group size mismatch"); return; }
    received=0; crc=~uint32_t(0); phase=Verify;
  }
  void verify(uint32_t now) {
    size_t n=file.read(bytes,sizeof(bytes));
    if (n) {
      if (received<44) memcpy(wav+received,bytes,std::min<size_t>(n,44-received));
      crc=am1message::crcUpdate(crc,bytes,n);
      received+=n; progress=now; return;
    }
    am1wav::Info info;
    if (received!=length || ~crc!=delivery.crc || !am1wav::parse(wav,44,length,info)
        || info.rate!=am1audio::sampleRate || uint64_t(info.frames)*1000/info.rate!=delivery.duration) {
      finish(now,"Group audio error"); return;
    }
    schedule(Confirm);
  }
public:
  explicit GroupService(LinkScheduler& link)
    :polls(link.polls),socket(link.transport),buffer(link.buffers.response),bytes(link.buffers.chunk),largePage(link.snapshot) {}
  bool inExchange() const { return busy() && phase!=Start; }
  bool busy() const { return phase!=Idle; }
  bool savingMessage() const { return staged; }
  const char* error() const { return failure; }
  void suspend() {
    close(); phase=Idle; snapshot={};
    if (staged) { SD.remove(temporary); staged=false; }
  }
  void clearAssignment() { suspend(); refresh=false; checkMutes=true; ackPending=false; delivery={}; last=delayMs=failures=0; failure=""; }
  template<class History>
  void service(uint32_t now,GroupBook& groups,am1::Experience& device,History& history,
               bool allowed,const char* uuid,const char* secret) {
    if (!allowed || !groups.ready || !validUUID(uuid) || !am1app::validSecret(secret)) {
      if (busy()) { groups.discard(); suspend(); }
      return;
    }
    if (phase==Idle) {
      if (now-last<delayMs && generation==groups.generation) return;
      if (generation!=groups.generation) checkMutes=true;
      generation=groups.generation;
      if (ackPending) schedule(Ack);
      else if (polls.legacy || refresh || (polls.compareGroups &&
               (!groups.available() || polls.groupVersion!=groups.revision))) schedule(Config);
      else {
        polls.compareGroups=false;
        if (!groups.available() || (!checkMutes && !polls.group)) return;
        continueCycle(groups,now);
        if (phase==Idle) return;
      }
    }
    if (groups.generation!=generation && action!=Ack) {
      groups.discard(); finish(now,"",0); return;
    }
    if (phase==Start) { start(groups,now,uuid,secret); return; }
    if (now-started>am1audio::transferTimeoutMs || now-progress>20000) { socket.memory.timedOut(); linkFailure(now,"timeout","Group timeout"); return; }
    if (phase==Connect) {
      int result=socket.connect();
      if (result<0) linkFailure(now,"connect","Group link failed");
      if (result>0) { phase=Write; progress=now; }
      return;
    }
    if (phase==Write) {
      int n=socket.write(buffer+sent,filled-sent);
      if (n<0 && !DeviceTransport::waiting()) { linkFailure(now,"write","Group link lost"); return; }
      if (n>0) { sent+=n; progress=now; }
      if (sent==filled) { socket.memory.requestSent(); am1app::clearSensitiveBuffer(buffer); filled=0; phase=Header; }
      return;
    }
    if (phase==Verify) { verify(now); return; }
    int n=socket.read(bytes,sizeof(bytes));
    if (!n) socket.memory.failed("early_eof");
    if (n<=0) { if (!n || !DeviceTransport::waiting()) linkFailure(now,"read","Group link lost"); return; }
    progress=now;
    size_t pos=0;
    while (phase==Header && pos<size_t(n)) {
      if (!bytes[pos] || filled>=sizeof(buffer)) { responseFailure(now,"bad_headers","Group header error"); return; }
      char* data=buffer;
      data[filled++]=char(bytes[pos++]);
      if (filled<4 || memcmp(data+filled-4,"\r\n\r\n",4)) continue;
      // Keep the final CR sentinel for headers(), replacing only the final LF.
      data[filled-1]=0;
      if (action==Confirm && am1group::headers(data,false,status,delivery,length)) {
        socket.memory.responseStatus(status);
        if (status!=204 || pos!=size_t(n)) { finish(now,"Group changed"); return; }
        socket.close();
        socket.memory.record("sd_commit","before");
        const bool saved=history.receive(slot,delivery.id,delivery.membership,delivery.label,delivery.duration,temporary);
        socket.memory.record("sd_commit","after",saved ? "" : "save_failed");
        if (!saved) {
          responseFailure(now,"save_failed","Group save failed"); return;
        }
        staged=false; // History consumed the staged file. Ack only needs delivery metadata.
        ackPending=true; schedule(Ack); return;
      }
      if (action==Confirm) { responseFailure(now,"invalid_confirmation","Group check failed"); return; }
      afterHeader(groups,now);
    }
    if (phase==Body && pos<size_t(n)) body(groups,device,bytes+pos,n-pos,now);
  }
};
