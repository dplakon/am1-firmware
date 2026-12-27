#pragma once
#include "DeviceTransport.h"
#include "GroupProtocol.h"
#include <memory>
#include <new>

// One non-blocking exchange at a time. A snapshot must finish before polling.
// No group data enters the direct receiver, including on a downgraded server.
class GroupService {
  enum Action { Config, Mute, Poll, Confirm, Ack };
  enum Phase { Idle, Start, Connect, Write, Header, Body, Verify };
  static constexpr const char* temporary="/am1-box/group.part";
  DeviceTransport socket;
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
  enum class Startup : uint8_t { Waiting, Settling, FirstHandshake, Running };
  Startup startup=Startup::Waiting;

  const char* failure="";
  // Reuse the same bounded workspace for request, headers, JSON and SD verification.
  std::unique_ptr<char[]> buffer;
  uint8_t wav[44]{},bytes[768]{};
  size_t filled=0,sent=0;

  // Reuse the transfer timestamp until the first request owns the socket.
  bool initialWindowReady(uint32_t now,bool allowed) {
    if (startup==Startup::Running || startup==Startup::FirstHandshake) return allowed;
    if (!allowed) { startup=Startup::Waiting; return false; }
    if (startup==Startup::Waiting) {
      started=now;
      startup=Startup::Settling;
      Serial.printf("[GROUP] config deferred: clock ready, waiting for 1s idle after TLS handoff\n");
    }
    if (now-started<1000) return false;
    startup=Startup::FirstHandshake;
    return true;
  }
  void close() {
    socket.close(); file.close();
    if (buffer && (phase==Write || phase==Connect || phase==Start)) {
      volatile char* p=buffer.get();
      for (size_t i=0;i<1024;++i) p[i]=0;
    }
  }
  void schedule(Action next) {
    close(); action=next; phase=Start;
  }
  void finish(uint32_t now,const char* reason="",uint32_t minimum=am1message::pollInterval) {
    suspend(); failure=reason; last=now;
    if (*reason) {
      if (failures<16) ++failures;
      delayMs=am1message::errorDelay(failures,minimum,0);
    } else { failures=0; delayMs=minimum; }
  }
  void linkFailure(uint32_t now,const char* step,const char* reason) {
    socket.logFailure(Serial,"GROUP",step);
    finish(now,reason);
  }
  void handshakeFailure(uint32_t now,const char* step) {
    linkFailure(now,step,"Group link failed");
    if (startup==Startup::FirstHandshake) {
      startup=Startup::Running;
      // Keep the real failure and backoff in diagnostics. Notify on recurrence.
      failure="";
      Serial.printf("[GROUP] first handshake failed, retry in %u ms\n",unsigned(delayMs));
    }
  }
  void start(GroupBook& groups,uint32_t now,const char* uuid,const char* secret) {
    if (!buffer) buffer.reset(new(std::nothrow) char[8193]);
    if (!buffer) { linkFailure(now,"buffer","Group memory full"); return; }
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
    int n=snprintf(buffer.get(),1024,"%s /api/device/box/groups/%s HTTP/1.1\r\nHost: %s\r\n"
        "X-AM1-Device: %s\r\nAuthorization: Bearer %s\r\nX-AM1-Groups: 1\r\n%s"
        "Content-Length: 0\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
        action==Poll || action==Config ? "GET" : "POST",names[action],am1app::host,uuid,secret,fields);
    filled=0; sent=received=0; started=progress=now;
    if (n<=0 || n>=1024) { finish(now,"Group request error"); return; }
    if (!socket.begin(am1app::host,am1app::port)) { handshakeFailure(now,"setup"); return; }
    filled=n; phase=Connect;
  }
  void afterConfig(GroupBook& groups,uint32_t now) {
    generation=groups.generation;
    if (snapshot.more) { schedule(Config); return; }
    for (int i=0;i<groups.count;++i) {
      auto entry=groups.get(i);
      if (!entry) { finish(now,"Group card error"); return; }
      if (entry->active && entry->pending) { slot=i; schedule(Mute); return; }
    }
    if (!groups.count) finish(now);
    else schedule(Poll);
  }
  void afterHeader(GroupBook& groups,uint32_t now) {
    if (!am1group::headers(buffer.get(),action==Poll,status,delivery,length)) {
      finish(now,"Invalid group reply"); return;
    }
    if (action==Ack && (status==204 || status==404)) {
      ackPending=false; finish(now,"",1000); return;
    }
    if (action==Config && status==404) {
      groups.sync=GroupBook::Sync::Unavailable; finish(now,"",am1app::kDisabledMs); return;
    }
    if (action==Mute && (status==200 || status==409 || status==404)) {
      // Fetch the authoritative revision, including any edit made after the reply.
      finish(now,"",status==200 ? 100 : 1000); return;
    }
    if (status>=400) {
      finish(now,status==401 ? "Check app link" : status==409 ? "Group changed" : "Groups unavailable");
      return;
    }
    if (action==Confirm || action==Ack) { finish(now,"Invalid group reply"); return; }
    if (action==Poll) {
      if (status==204) { finish(now); return; }
      slot=groups.find(delivery.group);
      const GroupEntry* entry=groups.get(slot);
      if (!entry || !entry->active || strcmp(entry->membershipId,delivery.membership)) {
        finish(now,"Group changed"); return;
      }
      if (SD.totalBytes()<SD.usedBytes()+length+8192+Storage::reserveBytes) { finish(now,"Group card full"); return; }
      file=SD.open(temporary,FILE_WRITE);
      if (!file) { finish(now,"Group save failed"); return; }
      staged=true;
    }
    if (!length) { finish(now,"Invalid group reply"); return; }
    phase=Body;
  }
  void body(GroupBook& groups,am1::Experience& device,const uint8_t* bytes,size_t n,uint32_t now) {
    if (n>length-received) { finish(now,"Invalid group size"); return; }
    if (action==Config) {
      memcpy(buffer.get()+received,bytes,n);
      received+=n;
      if (received==length) {
        socket.close();
        if (!snapshot.parse({buffer.get(),buffer.get()+received},groups,device,now)) {
          groups.discard(); finish(now,groups.full ? "Group list full" : "Group sync failed"); return;
        }
        afterConfig(groups,now);
      }
      return;
    }
    if (file.write(bytes,n)!=n) { finish(now,"Group write failed"); return; }
    received+=n;
    if (received<length) return;
    file.flush(); close();
    file=SD.open(temporary,FILE_READ);
    if (!file || file.size()!=length) { finish(now,"Group size mismatch"); return; }
    received=0; crc=~uint32_t(0); phase=Verify;
  }
  void verify(uint32_t now) {
    auto bytes=reinterpret_cast<uint8_t*>(buffer.get());
    size_t n=file.read(bytes,2048);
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
  bool busy() const { return phase!=Idle; }
  const char* error() const { return failure; }
  void suspend() {
    close(); phase=Idle; snapshot={}; buffer.reset();
    if (staged) { SD.remove(temporary); staged=false; }
  }
  void clearAssignment() {
    suspend(); ackPending=false; delivery={}; last=delayMs=failures=0; failure="";
    startup=Startup::Waiting;
  }
  template<class History>
  void service(uint32_t now,GroupBook& groups,am1::Experience& device,History& history,
               bool allowed,const char* uuid,const char* secret) {
    if (!initialWindowReady(now,allowed && groups.ready && validUUID(uuid) && am1app::validSecret(secret))) {
      if (busy()) { groups.discard(); suspend(); }
      return;
    }
    if (phase==Idle) {
      if (now-last<delayMs && generation==groups.generation) return;
      generation=groups.generation;
      schedule(ackPending ? Ack : Config);
    }
    if (groups.generation!=generation && action!=Ack) {
      groups.discard(); finish(now,"",0); return;
    }
    if (phase==Start) { start(groups,now,uuid,secret); return; }
    if (now-started>am1audio::transferTimeoutMs || now-progress>20000) { linkFailure(now,"timeout","Group timeout"); return; }
    if (phase==Connect) {
      int result=socket.connect();
      if (result<0) handshakeFailure(now,"connect");
      if (result>0) { startup=Startup::Running; phase=Write; progress=now; }
      return;
    }
    if (phase==Write) {
      int n=socket.write(buffer.get()+sent,filled-sent);
      if (n<0 && !DeviceTransport::waiting()) { linkFailure(now,"write","Group link lost"); return; }
      if (n>0) { sent+=n; progress=now; }
      if (sent==filled) { memset(buffer.get(),0,filled); filled=0; phase=Header; }
      return;
    }
    if (phase==Verify) { verify(now); return; }
    int n=socket.read(bytes,sizeof(bytes));
    if (n<=0) { if (!n || !DeviceTransport::waiting()) linkFailure(now,"read","Group link lost"); return; }
    progress=now;
    size_t pos=0;
    while (phase==Header && pos<size_t(n)) {
      if (!bytes[pos] || filled>=4096) { finish(now,"Group header error"); return; }
      char* data=buffer.get();
      data[filled++]=char(bytes[pos++]); data[filled]=0;
      if (filled<4 || memcmp(data+filled-4,"\r\n\r\n",4)) continue;
      if (action==Confirm && am1group::headers(data,false,status,delivery,length)) {
        if (status!=204 || pos!=size_t(n)) { finish(now,"Group changed"); return; }
        socket.close();
        if (!history.receive(slot,delivery.id,delivery.membership,delivery.label,delivery.duration,temporary)) {
          finish(now,"Group save failed"); return;
        }
        ackPending=true; schedule(Ack); return;
      }
      if (action==Confirm) { finish(now,"Group check failed"); return; }
      afterHeader(groups,now);
    }
    if (phase==Body && pos<size_t(n)) body(groups,device,bytes+pos,n-pos,now);
  }
};
