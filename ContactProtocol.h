#pragma once
#include "ContactBook.h"
namespace am1contacts {
struct Request {char id[33]={},uuid[37]={},name[25]={};bool incoming=false;};
struct Snapshot {ContactBook::Contact contacts[16];Request requests[8];int count=0,pending=0;char self[37]={},name[25]={};};
inline bool name(const char* hex,char* out){
 const char* digits="0123456789abcdef";size_t n=strlen(hex);if(!n || n>48 || n%2)return false;
 for(size_t i=0;i<n;i+=2){auto a=strchr(digits,hex[i]),b=strchr(digits,hex[i+1]);if(!a || !b)return false;unsigned c=(a-digits)*16+(b-digits);if(c<32 || c>126)return false;out[i/2]=char(c);}out[n/2]=0;return true;
}
inline void hexName(const char* in,char* out){const char* digits="0123456789abcdef";while(*in){unsigned v=uint8_t(*in++);*out++=digits[v>>4];*out++=digits[v&15];}*out=0;}
inline bool parse(char* text,Snapshot& s){
 s={};char* save=nullptr;char* line=strtok_r(text,"\n",&save);if(!line || strcmp(line,"AM1-CONTACTS 1"))return false;
 bool self=false,end=false;while((line=strtok_r(nullptr,"\n",&save))){
  char id[37]={},label[49]={},extra;int active;char direction;
  if(!strcmp(line,"END")){end=true;break;}
  if(!strncmp(line,"SELF ",5)){
   if(self || sscanf(line,"SELF %36s %48s %c",id,label,&extra)!=2 || !validUUID(id) || !name(label,s.name))return false;strcpy(s.self,id);self=true;
  }else if(!strncmp(line,"CONTACT ",8)){
   if(s.count==16 || sscanf(line,"CONTACT %36s %d %48s %c",id,&active,label,&extra)!=3 || !validUUID(id) || (active!=0 && active!=1))return false;
   for(int i=0;i<s.count;i++)if(!strcmp(s.contacts[i].uuid,id))return false;
   auto& c=s.contacts[s.count++];strcpy(c.uuid,id);c.active=active;if(!name(label,c.name))return false;
  }else if(!strncmp(line,"REQUEST ",8)){
   if(s.pending==8)return false;auto& r=s.requests[s.pending++];
   if(sscanf(line,"REQUEST %32s %c %36s %48s %c",r.id,&direction,r.uuid,label,&extra)!=4 || !am1receive::hex(r.id,32) || !validUUID(r.uuid) || !name(label,r.name) || (direction!='I' && direction!='O'))return false;
   r.incoming=direction=='I';for(int i=0;i<s.pending-1;i++)if(!strcmp(s.requests[i].id,r.id))return false;
  }else return false;
 }
 return self && end && !strtok_r(nullptr,"\n",&save);
}
inline bool apply(const Snapshot& s,ContactBook& book){
 if(strcmp(s.self,book.selfUUID))return false;
 ContactBook next=book;bool seen[16]={};snprintf(next.selfName,25,"%s",s.name);
 for(int i=0;i<s.count;i++){
  auto& remote=s.contacts[i];int slot=next.find(remote.uuid);
  if(slot<0){if(next.count==16 || !strcmp(remote.uuid,s.self))return false;slot=next.count++;snprintf(next.items[slot].uuid,37,"%s",remote.uuid);}
  seen[slot]=true;auto& c=next.items[slot];snprintf(c.name,25,"%s",remote.name);c.active=remote.active && !c.removePending;
 }
 for(int i=0;i<next.count;i++)if(!seen[i])next.items[i].active=false;
 bool changed=next.count!=book.count || strcmp(next.selfName,book.selfName);
 for(int i=0;i<next.count;i++)changed|=strcmp(next.items[i].uuid,book.items[i].uuid) || strcmp(next.items[i].name,book.items[i].name) || next.items[i].active!=book.items[i].active;
 if(changed){if(!next.save()){book.ready=false;book.error=next.error;return false;}book=next;}
 return true;
}
}
