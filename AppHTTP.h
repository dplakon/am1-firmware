#pragma once
#include "AppProtocol.h"
#include "LinkScheduler.h"
#include <strings.h>

namespace am1app {
inline size_t buildRequest(char* out,size_t capacity,Route route,const char* uuid,const char* secret,
                           const char* requestId,const char* body,const char* key) {
  bool sendBearer=!enrollment(route);
  if (!validUUID(uuid) || (sendBearer && !validSecret(secret)) || !validUUID(requestId) || (keyed(route) && !validUUID(key))) return 0;
  bool post=route!=Route::Snapshot;
  int n=snprintf(out,capacity,
    "%s %s HTTP/1.1\r\nHost: %s\r\nX-AM1-Device: %s\r\n%s%s%s"
    "X-Request-Id: %s\r\n%s%s%s%sAccept-Encoding: identity\r\nConnection: close\r\nContent-Length: %u\r\n\r\n%s",
    post?"POST":"GET",path(route),host,uuid,
    sendBearer?"Authorization: Bearer ":"",sendBearer?secret:"",sendBearer?"\r\n":"",
    requestId,post?"Content-Type: application/json\r\n":"",
    keyed(route)?"Idempotency-Key: ":"",keyed(route)?key:"",keyed(route)?"\r\n":"",unsigned(strlen(body)),body);
  return n>0 && size_t(n)<capacity ? size_t(n) : 0;
}

struct Reply {
  int status=0;
  bool html=false;
  bool transportFailed=false;
  char echoedId[65]{};
  uint32_t retryAfterSeconds=0;
  const char* failure="";
};

class AppHTTP {
  DeviceTransport& tls;
  enum class Stage { Idle, Connect, Write, Headers, Body, Finished } stage=Stage::Idle;
  Route route=Route::Code;
  char request[1024]{}, headers[2048]{};
  char (&body)[kSnapshotBytes+1];
  size_t sent=0, requestSize=0, usedHeaders=0, received=0;
  uint64_t length=0;
  bool hasLength=false;
  uint32_t started=0, progress=0;
  void finish(const char* error="") {
    tls.memory.failed(error);
    tls.close(); clearSensitiveBuffer(request); clearSensitiveBuffer(headers);
    reply.failure=error; stage=Stage::Finished;
  }
  void failTransport(const char* error) {
    reply.transportFailed=true;
    finish(error);
  }
  bool parseStatusLine() {
    const size_t lineLength = usedHeaders - 2; // Exclude CRLF.
    if (lineLength<12 || (strncmp(headers,"HTTP/1.1 ",9) && strncmp(headers,"HTTP/1.0 ",9))) return false;
    uint64_t status;
    if (!unsignedInteger({headers+9,headers+12},999,status) || status<100 || (lineLength!=12 && headers[12]!=' ')) return false;
    reply.status=int(status);
    tls.memory.responseStatus(reply.status);
    return true;
  }
  bool parseHeaders() {
    char* line=strstr(headers,"\r\n")+2; // Status line was already validated.
    bool encoded=false,unsupported=false;
    while (*line!='\r') {
      char* end=strstr(line,"\r\n");
      if (!end) return false;
      *end=0;
      char* value=strchr(line,':');
      if (!value) return false;
      *value++=0;
      while (*value==' ' || *value=='\t') ++value;
      char* tail=end;
      while (tail>value && (tail[-1]==' ' || tail[-1]=='\t')) *--tail=0;
      if (!strcasecmp(line,"Content-Length")) {
        if (hasLength || !unsignedInteger({value,tail},UINT64_MAX,length)) return false;
        hasLength=true;
      } else if (!strcasecmp(line,"Transfer-Encoding")) {
        unsupported=true;
      } else if (!strcasecmp(line,"Content-Encoding")) {
        encoded=strcasecmp(value,"identity")!=0;
      } else if (!strcasecmp(line,"Content-Type")) {
        reply.html=!strncasecmp(value,"text/html",9) || !strncasecmp(value,"application/xhtml",17);
      } else if (!strcasecmp(line,"X-Request-Id")) {
        if (validRequestId(value) && !validSecret(value)) strcpy(reply.echoedId,value);
      } else if (!strcasecmp(line,"Retry-After")) {
        uint64_t seconds;
        if (unsignedInteger({value,tail},UINT32_MAX,seconds)) reply.retryAfterSeconds=uint32_t(seconds);
      }
      line=end+2;
    }
    // Old deployments can serve a generic HTML or chunked 404 page.
    if (route==Route::CheckIn && reply.status==404) finish();
    else if ((reply.status>=300 && reply.status<400) || reply.html) finish("app_unreachable_protected");
    else if (unsupported) finish("unsupported_transfer_encoding");
    else if (encoded) finish("unsupported_content_encoding");
    else if (length>kSnapshotBytes) finish(oversize());
    else if (reply.status==204 && length) return false;
    else stage=Stage::Body;
    return true;
  }
  const char* oversize() const {
    return route==Route::Snapshot && reply.status==200 ? "snapshot_too_large" : "response_too_large";
  }
  static bool wouldBlock() { return errno==EAGAIN || errno==EWOULDBLOCK || errno==EINPROGRESS; }
  void consume(char* bytes,int n) {
    for (int i=0;i<n;i++) {
      if (stage==Stage::Headers) {
        if (!bytes[i] || usedHeaders==sizeof(headers)-1) { finish("invalid_headers"); return; }
        headers[usedHeaders++]=bytes[i]; headers[usedHeaders]=0;
        if (!reply.status && usedHeaders>=2 && !memcmp(headers+usedHeaders-2,"\r\n",2) && !parseStatusLine()) {
          finish("invalid_headers"); return;
        }
        if (usedHeaders>=4 && !memcmp(headers+usedHeaders-4,"\r\n\r\n",4)) {
          if (!parseHeaders()) { finish("invalid_headers"); return; }
          if (finished()) return;
        }
      } else {
        if (received==kSnapshotBytes) { finish(oversize()); return; }
        if (!bytes[i] || (hasLength && received>=length) || reply.status==204) { finish("invalid_body"); return; }
        body[received++]=bytes[i];
      }
    }
    if (stage==Stage::Body && (reply.status==204 || (hasLength && received==length))) finish();
  }
public:
  explicit AppHTTP(LinkScheduler& link):tls(link.transport),body(link.snapshot) {}
  AppHTTP(const AppHTTP&)=delete;
  AppHTTP& operator=(const AppHTTP&)=delete;
  Reply reply;
  bool busy() const { return stage!=Stage::Idle && !finished(); }
  bool finished() const { return stage==Stage::Finished; }
  Slice json() const { return {body,body+received}; }
  char* idleScratch() { return body; }
  void clear() {
    tls.close();
    clearSensitiveBuffer(request); clearSensitiveBuffer(headers); clearSensitiveBuffer(body);
    stage=Stage::Idle; reply={}; sent=usedHeaders=received=length=0; hasLength=false;
  }
  void begin(Route r,const char* uuid,const char* secret,const char* requestId,const char* data,const char* key,uint32_t now) {
    clear(); route=r; started=progress=now;
    requestSize=buildRequest(request,sizeof(request),route,uuid,secret,requestId,data,key);
    static constexpr const char* routes[]={"code","pickup","snapshot","config_ack","health","check_in"};
    if (!requestSize || !tls.begin(host,port,routes[unsigned(route)])) { finish("connect_failed"); return; }
    stage=Stage::Connect;
  }
  void service(uint32_t now) {
    if (!busy()) return;
    if (now-progress>=15000 || now-started>=30000) { tls.memory.timedOut(); failTransport("app_timeout"); return; }
    if (stage==Stage::Connect) {
      int r=tls.connect();
      if (r<0) failTransport("connect_failed");
      if (r>0) { stage=Stage::Write; progress=now; }
      return;
    }
    if (stage==Stage::Write) {
      int n=tls.write(request+sent,requestSize-sent);
      if (n<0 && !wouldBlock()) { failTransport("write_failed"); return; }
      if (n>0) { sent+=n; progress=now; }
      if (sent==requestSize) { tls.memory.requestSent(); clearSensitiveBuffer(request); stage=Stage::Headers; }
      return;
    }
    char chunk[512];
    int n=tls.read(chunk,sizeof(chunk));
    if (n==0 && !usedHeaders) failTransport("early_eof");
    else if (n==0) finish(stage==Stage::Body && !hasLength ? "" : "early_eof");
    else if (n<0 && !wouldBlock()) failTransport("read_failed");
    else if (n>0) { progress=now; consume(chunk,n); clearSensitiveBuffer(chunk); }
  }
};
}
