#pragma once
#include "RelayTransport.h"
#include <cstdio>
#include <cstdlib>
#include <strings.h>
// Small incremental HTTPS exchange. Contact traffic shares the single TLS slot
// with audio transfers and is suspended before recording or USB export.
class ContactHTTP {
 enum Stage{Idle,Connect,Write,Read,Done,Failed};Stage stage=Idle;RelayTransport transport;
 char request[1024]={},header[2048]={},body[4096]={};size_t requestSize=0,sent=0,headerSize=0,length=0,received=0;
 bool inBody=false;uint32_t started=0,progress=0;
 bool waiting(){return errno==EAGAIN || errno==EWOULDBLOCK || errno==EINPROGRESS;}
 void fail(){transport.close();stage=Failed;memset(request,0,sizeof(request));}
 bool parse(){
  if(strncmp(header,"HTTP/1.1 ",9) && strncmp(header,"HTTP/1.0 ",9))return false;
  if(sscanf(header+9,"%d",&status)!=1)return false;
  bool found=false;char* p=strstr(header,"\r\n");if(!p)return false;p+=2;
  while(*p && strncmp(p,"\r\n",2)){
   char* end=strstr(p,"\r\n");if(!end)return false;*end=0;
   if(!strncasecmp(p,"Transfer-Encoding:",18))return false;
   if(!strncasecmp(p,"Content-Length:",15)){if(found)return false;found=true;char* v=p+15;while(*v==' ')v++;if(!*v)return false;length=0;while(*v){if(*v<'0' || *v>'9')return false;length=length*10+(*v++-'0');if(length>=sizeof(body))return false;}}
   p=end+2;
  }return found;
 }
public:
 int status=0;
 bool busy()const{return stage==Connect || stage==Write || stage==Read;}
 bool finished()const{return stage==Done || stage==Failed;}
 bool ok()const{return stage==Done && status==200;}
 char* response(){return body;}
 void cancel(){transport.close();stage=Idle;memset(request,0,sizeof(request));}
 bool begin(const char* host,const char* token,const char* uuid,const char* command,uint32_t now,const char* path="/api/contacts"){
  cancel();inBody=false;headerSize=received=sent=length=0;status=0;body[0]=header[0]=0;started=progress=now;
  int n=snprintf(request,sizeof(request),"%s %s HTTP/1.1\r\nHost: %s\r\nAuthorization: Bearer %s\r\nX-AM1-Device: %s\r\nContent-Type: text/plain\r\nContent-Length: %u\r\nConnection: close\r\nAccept-Encoding: identity\r\n\r\n%s",command[0]?"POST":"GET",path,host,token,uuid,unsigned(strlen(command)),command);
  if(n<0 || size_t(n)>=sizeof(request) || !transport.begin(host,443)){fail();return false;}requestSize=n;stage=Connect;return true;
 }
 void service(uint32_t now){
  if(!busy())return;if(now-started>30000 || now-progress>15000){fail();return;}
  if(stage==Connect){int r=transport.connect();if(r<0){fail();return;}if(!r)return;stage=Write;progress=now;}
  if(stage==Write){int n=transport.write(request+sent,requestSize-sent);if(n<0 && !waiting()){fail();return;}if(n>0){sent+=n;progress=now;}if(sent==requestSize){stage=Read;memset(request,0,sizeof(request));}return;}
  char chunk[512];int n=transport.read(chunk,sizeof(chunk));if(n<=0){if(!n || !waiting())fail();return;}progress=now;
  for(int i=0;i<n;i++){
   if(!inBody){if(!chunk[i] || headerSize>=sizeof(header)-1){fail();return;}header[headerSize++]=chunk[i];header[headerSize]=0;
    if(headerSize>=4 && !memcmp(header+headerSize-4,"\r\n\r\n",4)){if(!parse()){fail();return;}inBody=true;if(!length){transport.close();stage=Done;return;}}}
   else{if(!chunk[i] || received>=length){fail();return;}body[received++]=chunk[i];body[received]=0;}
  }
  if(inBody && received==length){transport.close();stage=Done;}
 }
};
