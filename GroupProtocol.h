#pragma once
#include "GroupBook.h"
#include "MessageProtocol.h"

namespace am1group {
using namespace am1app;
inline bool boolean(Slice field,bool& value) {
  value=field.equals("true");
  return value || field.equals("false");
}
inline bool number(Slice field,uint32_t& value) {
  uint64_t n;
  if (!unsignedInteger(field,UINT32_MAX,n)) return false;
  value=uint32_t(n); return true;
}
inline bool parseEntry(Slice json,GroupEntry& entry) {
  Field fields[]={{"groupId"},{"membershipId"},{"name"},{"memberCount"},{"canSend"},{"muted"},{"muteRevision"}};
  uint8_t length=0;
  return JsonReader(json).fields(fields)
      && JsonReader::ascii(fields[0].value,entry.groupId,37) && validUUID(entry.groupId)
      && JsonReader::ascii(fields[1].value,entry.membershipId,37) && validUUID(entry.membershipId)
      && JsonReader::utf8(fields[2].value,entry.name,sizeof(entry.name),length)==JsonReader::TextResult::Ok
      && length && length==strlen(entry.name)
      && number(fields[3].value,entry.memberCount) && entry.memberCount
      && boolean(fields[4].value,entry.canSend) && (!entry.canSend || entry.memberCount>=2)
      && boolean(fields[5].value,entry.muted) && number(fields[6].value,entry.muteRevision);
}

struct Snapshot {
  uint64_t revision=0;
  uint32_t offset=0;
  bool more=false;
  bool parse(Slice json,GroupBook& book,am1::Experience& device,uint32_t now) {
    Field fields[]={{"revision"},{"offset"},{"more"},{"groups"}};
    uint64_t version;
    uint32_t start;
    if (!JsonReader(json).fields(fields) || !unsignedInteger(fields[0].value,kMaxVersion,version)
        || !number(fields[1].value,start) || start!=offset || !boolean(fields[2].value,more)
        || (offset && version!=revision) || version<book.revision) return false;
    revision=version;
    const bool unchanged=book.generation && revision==book.revision;
    if (!unchanged && !offset && !book.startSnapshot(version)) return false;
    JsonReader entries(fields[3].value);
    if (!entries.forEachArrayElement([&](Slice element) {
      GroupEntry entry;
      if (++offset>GroupBook::capacity) { book.full=true; return false; }
      return offset<=start+8 && parseEntry(element,entry)
          && (unchanged || book.stage(entry,device.nextId-1));
    }) || (more && offset==start)) return false;
    if (unchanged) { more=false; book.sync=GroupSync::Synced; return true; }
    return more || book.finishSnapshot(device,now);
  }
};

// RFC 4648 base64url without padding. Reject overlong encodings and invalid UTF-8.
inline bool decodeLabel(const char* value,char (&label)[97]) {
  const char* alphabet="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
  unsigned carry=0,bits=0;
  size_t n=0;
  for (;*value;++value) {
    const char* digit=strchr(alphabet,*value);
    if (!digit) return false;
    carry=(carry<<6)|unsigned(digit-alphabet);
    bits+=6;
    if (bits>=8) {
      bits-=8;
      if (n>=96) return false;
      label[n++]=char(carry>>bits);
      carry&=(1u<<bits)-1;
    }
  }
  if (!n || carry || bits>=6) return false;
  label[n]=0;
  // Use the protocol JSON reader's scalar validator with escaped punctuation.
  char quoted[194];
  char* p=quoted; *p++='"';
  for (size_t i=0;i<n;++i) {
    if (label[i]=='"' || label[i]=='\\') *p++='\\';
    *p++=label[i];
  }
  *p++='"';
  uint8_t length;
  return JsonReader::utf8({quoted,p},label,sizeof(label),length)==JsonReader::TextResult::Ok && length==n;
}

struct Delivery {
  char group[37]{},membership[37]{},id[37]{},recording[37]{},label[97]{};
  uint32_t length=0,duration=0,crc=0;
};

inline bool headers(char* text,bool expectAudio,int& status,Delivery& item,uint32_t& length) {
  char* line=strstr(text,"\r\n");
  uint64_t code;
  if (!line || line-text<12 || (strncmp(text,"HTTP/1.1 ",9) && strncmp(text,"HTTP/1.0 ",9))
      || (line!=text+12 && text[12]!=' ') || !unsignedInteger({text+9,text+12},599,code) || code<100) return false;
  status=int(code);
  if (status>=400) return true;
  am1message::Response reply;
  reply.status=status;
  am1message::ResponseHeaders headers;
  unsigned seen=0;
  for (line+=2;*line!='\r';) {
    char* end=strstr(line,"\r\n");
    if (!end) return false;
    char* next=end+2;
    *end=0;
    char* value=strchr(line,':');
    if (!value) return false;
    *value++=0;
    while (*value==' ' || *value=='\t') ++value;
    while (end>value && (end[-1]==' ' || end[-1]=='\t')) *--end=0;
    char* field=nullptr;
    if (!strcasecmp(line,"X-AM1-Group")) field=item.group;
    else if (!strcasecmp(line,"X-AM1-Membership")) field=item.membership;
    else if (!strcasecmp(line,"X-AM1-Message")) field=item.id;
    else if (!strcasecmp(line,"X-AM1-Recording")) field=item.recording;
    if (field) {
      if (!expectAudio || *field || !validUUID(value)) return false;
      strcpy(field,value);
      ++seen;
    } else if (!strcasecmp(line,"X-AM1-Label")) {
      if (!expectAudio || *item.label || !decodeLabel(value,item.label)) return false;
      ++seen;
    } else if (!headers.readField(line,value,reply)) return false;
    line=next;
  }
  if (headers.unsupported || reply.chunked) return false;
  length=reply.length;
  if (status==204) return !length;
  if (!expectAudio) return status==200 && reply.hasLength && length<=kSnapshotBytes;
  headers.seen|=am1message::MessageKey;
  if (seen!=5 || !headers.validFor(am1message::Operation::Poll,reply)) return false;
  item.duration=reply.duration; item.crc=reply.crc; item.length=reply.length;
  return true;
}
}
