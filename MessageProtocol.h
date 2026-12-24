#pragma once
#include "AppProtocol.h"
#include <strings.h>

namespace am1message {
// The main loop suspends polling throughout an upload, including retries.
// Keep one set of scratch buffers and leave more internal RAM for TLS.
struct TransferBuffers {
  uint8_t chunk[2048];
  char response[4096];
};
enum class Operation { Send, Poll, Ack };
constexpr const char* base="/api/device/box/messages";
constexpr uint32_t pollInterval=15000;

inline uint32_t crcUpdate(uint32_t crc,const uint8_t* bytes,size_t size) {
  while (size--) {
    crc^=*bytes++;
    for (int i=0;i<8;++i) crc=(crc>>1)^(0xedb88320u & (0u-(crc&1)));
  }
  return crc;
}
using Key=char[57];
inline bool makeKey(Key& key,const char* device,int recording,uint32_t crc) {
  if (!validUUID(device) || recording<0 || recording>2000000000) return false;
  snprintf(key,sizeof(key),"%s-%d-%08lx",device,recording,(unsigned long)crc);
  return true;
}
inline size_t buildRequest(char* out,size_t capacity,Operation op,const char* device,const char* secret,
                           const char* key="",const char* to="",int recording=0,size_t length=0,const char* membership="") {
  if (!validUUID(device) || !am1app::validSecret(secret)) return 0;
  char path[112],extra[320]{},localPath[64];
  if (op!=Operation::Poll && !am1receive::messagePath(key,localPath)) return 0;
  if (op==Operation::Send) {
    if (!am1app::validMessageUserId(to,strlen(to)) || length<32044 || length>am1audio::maxWavBytes
        || recording<0 || recording>2000000000) return 0;
    if (*membership) {
      if (!validUUID(to) || !validUUID(membership)) return 0;
      snprintf(extra,sizeof(extra),"Content-Type: application/octet-stream\r\nX-AM1-Groups: 1\r\n"
          "X-AM1-Group: %s\r\nX-AM1-Membership: %s\r\nX-AM1-Recording: %d\r\n"
          "Idempotency-Key: %s\r\n",to,membership,recording,key);
    } else snprintf(extra,sizeof(extra),"Content-Type: application/octet-stream\r\nX-AM1-To: %s\r\n"
        "X-AM1-Recording: %d\r\nIdempotency-Key: %s\r\n",to,recording,key);
  }
  if (op==Operation::Ack) snprintf(path,sizeof(path),"%s/%s/ack",base,key);
  else if (op==Operation::Send && *membership) strcpy(path,"/api/device/box/groups/send");
  else snprintf(path,sizeof(path),"%s%s",base,op==Operation::Poll ? "/next" : "");
  int n=snprintf(out,capacity,"%s %s HTTP/1.1\r\nHost: %s\r\nX-AM1-Device: %s\r\n"
      "Authorization: Bearer %s\r\n%sContent-Length: %lu\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
      op==Operation::Poll ? "GET" : "POST",path,am1app::host,device,secret,extra,(unsigned long)length);
  return n>0 && size_t(n)<capacity ? size_t(n) : 0;
}
inline uint32_t retryAfterMs(const char* value,time_t now) {
  uint64_t seconds=0;
  if (!am1app::unsignedInteger({value,value+strlen(value)},UINT32_MAX,seconds)) {
    char month[4],stamp[24]; int day,year,h,m,s,consumed=0;
    if (sscanf(value,"%*3s, %2d %3s %4d %2d:%2d:%2d GMT%n",&day,month,&year,&h,&m,&s,&consumed)!=6
        || !consumed || value[consumed]) return 0;
    const char* months="JanFebMarAprMayJunJulAugSepOctNovDec";
    const char* match=strstr(months,month);
    if (!match || (match-months)%3) return 0;
    snprintf(stamp,sizeof(stamp),"%04d-%02d-%02dT%02d:%02d:%02dZ",year,int(match-months)/3+1,day,h,m,s);
    int64_t until;
    if (!am1app::parseUtc(stamp,until) || until<=now) return 0;
    seconds=until-now;
  }
  return std::min<uint64_t>(seconds*1000,UINT32_MAX);
}
inline uint32_t errorDelay(unsigned attempt,uint32_t minimum,uint32_t retryAfter) {
  unsigned shift=std::min(attempt ? attempt-1 : 0u,8u);
  uint32_t delay=std::min<uint32_t>(300000u,minimum<<shift);
  return std::max(retryAfter,delay+esp_random()%(1+delay/4));
}

struct Response {
  int status=0;
  uint32_t length=0, duration=0, crc=0, retryAfter=0;
  bool hasLength=false,chunked=false;
  Key key{};
  char sender[am1app::maxUserIdBytes+1]{};
};
enum HeaderField : unsigned {
  Length=1, MessageKey=2, Contact=4, Duration=8, Checksum=16, Sender=32, ContentType=64, RetryAfter=128
};
struct ResponseHeaders {
  unsigned seen=0;
  bool unsupported=false,audio=false;

  bool readField(char* name,char* value,Response& reply) {
    struct Field { const char* name; HeaderField bit; };
    static constexpr Field fields[]={
      {"Content-Length",Length},{"X-AM1-Message",MessageKey},{"X-AM1-Contact",Contact},
      {"X-AM1-Duration",Duration},{"X-AM1-CRC32",Checksum},{"X-AM1-Sender",Sender},
      {"Content-Type",ContentType},{"Retry-After",RetryAfter}
    };
    if (!strcasecmp(name,"Transfer-Encoding")) {
      if (reply.chunked || strcasecmp(value,"chunked")) unsupported=true;
      reply.chunked=true;
    }
    if (!strcasecmp(name,"Content-Encoding") && strcasecmp(value,"identity")) unsupported=true;
    size_t size=strlen(value);
    for (const Field& field:fields) {
      if (strcasecmp(name,field.name)) continue;
      if (seen&field.bit) return false;
      seen|=field.bit;
      uint64_t number;
      switch (field.bit) {
        case Length:
          if (!am1app::unsignedInteger({value,value+size},UINT32_MAX,number)) return false;
          reply.hasLength=true; reply.length=number; break;
        case MessageKey: {
          char path[64];
          if (!am1receive::messagePath(value,path)) return false;
          strcpy(reply.key,value); break;
        }
        case Contact: return !strcmp(value,"0");
        case Duration:
          if (!am1app::unsignedInteger({value,value+size},am1audio::maxDurationMs,number)) return false;
          reply.duration=number; break;
        case Checksum:
          if (size!=8 || !am1receive::lowerHex(value,8)) return false;
          reply.crc=strtoul(value,nullptr,16); break;
        case Sender:
          if (!am1app::validMessageUserId(value,size)) return false;
          strcpy(reply.sender,value); break;
        case ContentType: audio=!strcasecmp(value,"audio/wav"); break;
        case RetryAfter: reply.retryAfter=retryAfterMs(value,time(nullptr)); break;
      }
      break;
    }
    return true;
  }

  bool validFor(Operation operation,const Response& reply) const {
    if (reply.status>=400) return true;
    if (unsupported || (reply.chunked && (reply.hasLength || operation==Operation::Poll))) return false;
    if (operation!=Operation::Poll)
      return reply.status==(operation==Operation::Send ? 201 : 200) && (!reply.hasLength || reply.length<=96);
    if (reply.status==204) return !reply.length;
    constexpr unsigned required=Length|MessageKey|Contact|Duration|Checksum|Sender|ContentType;
    return reply.status==200 && (seen&required)==required && audio && reply.length>=32044
        && reply.length<=am1audio::maxWavBytes && reply.duration>=500;
  }
};

// Mutates only a complete, bounded header buffer. Error bodies never enter the UI.
inline bool parseResponse(char* text,Operation operation,Response& reply) {
  reply={};
  char* line=strstr(text,"\r\n");
  if (!line || line-text<12 || (strncmp(text,"HTTP/1.1 ",9) && strncmp(text,"HTTP/1.0 ",9))
      || (line!=text+12 && text[12]!=' ')) return false;
  uint64_t status;
  if (!am1app::unsignedInteger({text+9,text+12},599,status) || status<100) return false;
  reply.status=int(status);
  ResponseHeaders headers;
  for (line+=2;*line!='\r';) {
    char* end=strstr(line,"\r\n");
    if (!end) return false;
    *end=0;
    char* value=strchr(line,':');
    if (!value) return false;
    *value++=0;
    while (*value==' ' || *value=='\t') ++value;
    char* tail=end;
    while (tail>value && (tail[-1]==' ' || tail[-1]=='\t')) *--tail=0;
    if (!headers.readField(line,value,reply)) return false;
    line=end+2;
  }
  return headers.validFor(operation,reply);
}
enum class Receipt { Incomplete, Matched, Invalid };

// Only short text receipts can be chunked. Compare each chunk directly with
// the expected receipt, with no allocation or unbounded chunk-size arithmetic.
inline Receipt chunkedReceipt(const char* wire,size_t size,const char* expected,size_t remaining) {
  static constexpr char crlf[]="\r\n";
  const char* end=wire+size;
  while (wire<end) {
    const char* line=std::search(wire,end,crlf,crlf+2);
    if (line==end) return Receipt::Incomplete;
    size_t length=0;
    const char* p=wire;
    for (;p!=line && *p!=';';++p) {
      unsigned char c=*p;
      unsigned digit=c>='0' && c<='9' ? c-'0' : (c|32)>='a' && (c|32)<='f' ? (c|32)-'a'+10 : 16;
      if (digit>=16) return Receipt::Invalid;
      length=length*16+digit;
      if (length>remaining) return Receipt::Invalid;
    }
    if (p==wire) return Receipt::Invalid;
    wire=line+2;
    if (!length) {
      if (remaining) return Receipt::Invalid;
      // Skip bounded trailers through the final blank line.
      for (;;) {
        line=std::search(wire,end,crlf,crlf+2);
        if (line==end) return Receipt::Incomplete;
        if (line==wire) return line+2==end ? Receipt::Matched : Receipt::Invalid;
        if (std::find(wire,line,':')==line) return Receipt::Invalid;
        wire=line+2;
      }
    }
    if (size_t(end-wire)<length+2) return Receipt::Incomplete;
    if (memcmp(wire,expected,length) || memcmp(wire+length,"\r\n",2)) return Receipt::Invalid;
    wire+=length+2; expected+=length; remaining-=length;
  }
  return Receipt::Incomplete;
}

inline Receipt parseReceipt(const Response& reply,Operation operation,const char* key,
                            const char* bytes,size_t size,bool endOfStream) {
  char expected[96];
  size_t length=snprintf(expected,sizeof(expected),"%s %s\n",operation==Operation::Send ? "AM1-RECEIVED" : "AM1-DELIVERED",key);
  if (reply.chunked) return chunkedReceipt(bytes,size,expected,length);
  if ((reply.hasLength && reply.length!=length) || size>length || memcmp(bytes,expected,size))
    return Receipt::Invalid;
  return size==length && (reply.hasLength || endOfStream) ? Receipt::Matched : Receipt::Incomplete;
}
}
