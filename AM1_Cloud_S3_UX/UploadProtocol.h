#pragma once
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <strings.h>
namespace am1upload {
inline uint32_t crcUpdate(uint32_t crc,const uint8_t* data,size_t n){
  while(n--){crc^=*data++;for(int b=0;b<8;b++)crc=(crc>>1)^(0xedb88320u & (0u-(crc&1)));}return crc;
}
enum Reply { Incomplete, Accepted, Rejected, Malformed };
// A successful HTTP status alone is not a delivery receipt. Require the exact
// bounded receipt body matching this recording, with unambiguous HTTP framing.
inline Reply parseReply(const char* text,size_t size,const char* key,int& status){
  const char* end=strstr(text,"\r\n\r\n");if(!end)return Incomplete;
  if(strncmp(text,"HTTP/1.1 ",9) && strncmp(text,"HTTP/1.0 ",9))return Malformed;
  if(sscanf(text+9,"%d",&status)!=1)return Malformed;
  if(status!=200 && status!=201)return Rejected;
  const char* line=strstr(text,"\r\n");if(!line)return Malformed;line+=2;
  size_t length=0;bool hasLength=false;
  while(line<end){
    const char* next=strstr(line,"\r\n");if(!next || next>end)return Malformed;
    if(!strncasecmp(line,"Transfer-Encoding:",18))return Malformed;
    if(!strncasecmp(line,"Content-Length:",15)){
      if(hasLength)return Malformed;hasLength=true;const char* p=line+15;
      while(p<next && (*p==' ' || *p=='\t'))++p;
      if(p==next || *p<'0' || *p>'9')return Malformed;
      for(;p<next && *p>='0' && *p<='9';++p){length=length*10+size_t(*p-'0');if(length>96)return Malformed;}
      while(p<next && (*p==' ' || *p=='\t'))++p;
      if(p!=next)return Malformed;
    }
    line=next+2;
  }
  if(!hasLength)return Malformed;
  size_t header=size_t(end+4-text);
  if(size<header+length)return Incomplete;
  char receipt[96];int n=snprintf(receipt,sizeof(receipt),"AM1-RECEIVED %s\n",key);
  if(n<0 || size_t(n)!=length || size!=header+length || memcmp(text+header,receipt,length))return Malformed;
  return Accepted;
}
}
