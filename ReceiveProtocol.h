#pragma once
#include "AudioLimits.h"
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <strings.h>
namespace am1receive {
inline bool hex(const char* s,size_t n){if(strlen(s)!=n)return false;for(size_t i=0;i<n;i++)if(!strchr("0123456789abcdef",s[i]))return false;return true;}
inline void pathFor(const char* key,char* out,size_t n){snprintf(out,n,"/am1-net/in-%s.wav",key);}
inline bool validPath(const char* path){
  if(strlen(path)!=48 || strncmp(path,"/am1-net/in-",12) || strcmp(path+44,".wav"))return false;
  for(int i=12;i<44;i++)if(!strchr("0123456789abcdef",path[i]))return false;return true;
}
struct Header {int status=0,contact=-1;size_t length=0;uint32_t duration=0,crc=0;char key[33]={},sender[37]={};};
// Parse only the bounded, NUL-terminated header, never audio. Reject ambiguous
// framing and duplicate metadata; all audio is canonical 32 kHz mono PCM.
inline bool parse(char* text,Header& h){
  h=Header{};if(strncmp(text,"HTTP/1.1 ",9) && strncmp(text,"HTTP/1.0 ",9))return false;
  if(sscanf(text+9,"%d",&h.status)!=1)return false;
  char* line=strstr(text,"\r\n");if(!line)return false;line+=2;unsigned seen=0;
  while(*line && strncmp(line,"\r\n",2)){
    char* next=strstr(line,"\r\n");if(!next)return false;*next=0;
    char* colon=strchr(line,':');if(!colon)return false;*colon=0;char* value=colon+1;
    while(*value==' ' || *value=='\t')++value;
    unsigned flag=0;
    if(!strcasecmp(line,"Transfer-Encoding"))return false;
    if(!strcasecmp(line,"Content-Length"))flag=1;
    else if(!strcasecmp(line,"X-AM1-Message"))flag=2;
    else if(!strcasecmp(line,"X-AM1-Contact"))flag=4;
    else if(!strcasecmp(line,"X-AM1-Duration"))flag=8;
    else if(!strcasecmp(line,"X-AM1-CRC32"))flag=16;
    else if(!strcasecmp(line,"X-AM1-Sender"))flag=32;
    if(flag){
      if(seen&flag)return false;seen|=flag;
      if(flag==2){if(!hex(value,32))return false;strcpy(h.key,value);}
      else if(flag==32){if(strlen(value)!=36)return false;for(int i=0;i<36;i++){if(i==8 || i==13 || i==18 || i==23){if(value[i]!='-')return false;}else if(!strchr("0123456789abcdef",value[i]))return false;}strcpy(h.sender,value);}
      else if(flag==16){if(!hex(value,8))return false;unsigned c=0;if(sscanf(value,"%x",&c)!=1)return false;h.crc=c;}
      else{
        size_t v=0;if(!*value)return false;
        for(const char* p=value;*p;p++){if(*p<'0' || *p>'9')return false;v=v*10+size_t(*p-'0');if(v>am1audio::maxWavBytes)return false;}
        if(flag==1)h.length=v;else if(flag==4){if(v>0)return false;h.contact=int(v);}else h.duration=uint32_t(v);
      }
    }
    line=next+2;
  }
  if(h.status==204)return (seen==0 || seen==1) && h.length==0;
  if(!(seen&1))return false;
  if(h.status!=200)return false;
  // ACK bodies have no audio metadata. The caller validates the exact receipt.
  if(seen==1)return h.length<=96;
  return (seen==31 || seen==63) && h.length>=32044 && h.length<=am1audio::maxWavBytes && h.duration>=500 && h.duration<=am1audio::maxDurationMs;
}
}
