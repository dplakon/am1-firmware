#pragma once
#include <SD.h>
#include "Manifest.h"
#include "DeviceIdentity.h"
// Local slots are permanent conversation IDs, not positions in the visible list.
// Removed entries stay archived and can be reactivated only by a relay approval.
class ContactBook {
 static constexpr int recordSize=88,headerSize=75,maxBytes=headerSize+16*recordSize+4;
 // Contact persistence runs synchronously on the Arduino task. Share one I/O
 // workspace across books rather than nesting large arrays on its 8 KiB stack.
 // This is deliberately not a member: snapshots/candidate books are copied.
 static uint8_t* ioBuffer(){static uint8_t data[maxBytes];return data;}
 uint32_t generation=0;
 // Keep the candidate frame out of the later SD save call chain.
 __attribute__((noinline)) bool loadLatest(){
  ContactBook candidate;bool found=false;
  for(int slot=0;slot<2;slot++)if(read(slot,candidate) && (!found || am1store::newer(candidate.generation,generation))){*this=candidate;found=true;}
  return found;
 }
 bool read(int slot,ContactBook& out){
  char path[40];snprintf(path,sizeof(path),"/am1-net/contacts%d.bin",slot);File f=SD.open(path,FILE_READ);uint8_t* data=ioBuffer();size_t n=f?f.size():0;
  bool ok=n>=headerSize+4 && n<=maxBytes && f.read(data,n)==n;f.close();
  if(!ok || memcmp(data,"AM1CT001",8) || am1wav::u32(data+n-4)!=am1store::crc(data,n-4))return false;
  out.generation=am1wav::u32(data+8);out.count=data[12];if(out.count>16 || n!=size_t(headerSize+out.count*recordSize+4))return false;
  memcpy(out.selfUUID,data+13,37);memcpy(out.selfName,data+50,25);
  if(!memchr(out.selfUUID,0,37) || !validUUID(out.selfUUID) || !memchr(out.selfName,0,25))return false;
  for(int i=0;i<out.count;i++){
   const uint8_t* p=data+headerSize+i*recordSize;auto& c=out.items[i];memcpy(c.uuid,p,37);memcpy(c.name,p+37,25);memcpy(c.alias,p+62,25);
   if(!memchr(c.uuid,0,37) || !validUUID(c.uuid) || !memchr(c.name,0,25) || !memchr(c.alias,0,25) || p[87]>3)return false;
   c.active=p[87]&1;c.removePending=p[87]&2;if(c.active && c.removePending)return false;
   for(int j=0;j<i;j++)if(!strcmp(out.items[j].uuid,c.uuid))return false;
  }return true;
 }
public:
 struct Contact {char uuid[37]={},name[25]={},alias[25]={};bool active=false,removePending=false;};
 Contact items[16];int count=0;char selfUUID[37]={},selfName[25]="AM-1";bool ready=false;
 const char* error="";
 int find(const char* uuid)const{for(int i=0;i<count;i++)if(!strcmp(items[i].uuid,uuid))return i;return -1;}
 const char* label(int i)const{return i>=0 && i<count?(items[i].alias[0]?items[i].alias:items[i].name):"Contact";}
 bool save(){
  uint8_t* data=ioBuffer();uint8_t check[64];memset(data,0,maxBytes);memcpy(data,"AM1CT001",8);am1wav::put32(data+8,generation+1);data[12]=count;memcpy(data+13,selfUUID,37);memcpy(data+50,selfName,25);
  for(int i=0;i<count;i++){auto& c=items[i];auto p=data+headerSize+i*recordSize;memcpy(p,c.uuid,37);memcpy(p+37,c.name,25);memcpy(p+62,c.alias,25);p[87]=(c.active?1:0)|(c.removePending?2:0);}
  size_t n=headerSize+count*recordSize+4;am1wav::put32(data+n-4,am1store::crc(data,n-4));
  for(int slot=0;slot<2;slot++){
   char path[40];snprintf(path,sizeof(path),"/am1-net/contacts%d.bin",slot);File f=SD.open(path,FILE_WRITE);bool ok=f && f.write(data,n)==n;f.flush();f.close();
   f=SD.open(path,FILE_READ);ok=ok && f && f.size()==n;
   for(size_t offset=0;ok && offset<n;){size_t chunk=std::min(sizeof(check),n-offset);ok=f.read(check,chunk)==chunk && !memcmp(data+offset,check,chunk);offset+=chunk;}f.close();
   if(!ok){ready=false;error="Contacts save failed";return false;}
  }
  ++generation;ready=true;error="";return true;
 }
 bool begin(const char* own,const char* legacy,const char* name){
  ready=false;if(!validUUID(own)){error="Device ID missing";return false;}
  bool found=loadLatest();
  if(found){if(strcmp(selfUUID,own)){error="Wrong box SD card";return false;}return save();}
  if(SD.exists("/am1-net/contacts0.bin") || SD.exists("/am1-net/contacts1.bin") || SD.exists("/am1-net/contacts.ready")){error="Contacts damaged";return false;}
  snprintf(selfUUID,sizeof(selfUUID),"%s",own);
  if(validUUID(legacy) && strcmp(own,legacy)){count=1;snprintf(items[0].uuid,37,"%s",legacy);snprintf(items[0].name,25,"%s",name);items[0].active=true;}
  if(!save())return false;File f=SD.open("/am1-net/contacts.ready",FILE_WRITE);uint8_t marker=1;bool ok=f && f.write(&marker,1)==1;f.flush();f.close();if(!ok){ready=false;error="Contacts save failed";}return ok;
 }
 bool beginIndependent(const char* own,const char* previous,const char* name){
  bool found=loadLatest();
  if(found && strcmp(selfUUID,own)){
   if(!validUUID(previous) || strcmp(selfUUID,previous)){ready=false;error="Wrong box SD card";return false;}
   // Explicit transition from the old baked-in identity. Keep conversation
   // slots/audio, but never inherit its authority to send to approved peers.
   snprintf(selfUUID,sizeof(selfUUID),"%s",own);snprintf(selfName,sizeof(selfName),"%s",name);
   for(auto& c:items){c.active=false;c.removePending=false;}return save();
  }
  if(!begin(own,"",""))return false;
  if(!found){snprintf(selfName,sizeof(selfName),"%s",name);return save();}return true;
 }
 void attach(am1::Experience& d){
  int previous=d.selectedContact;bool settingsFocused=previous==d.contactCount;d.contactCount=count;if(settingsFocused)d.selectedContact=count;for(int i=0;i<d.contactCapacity;i++){d.contactActive[i]=i<count && items[i].active;d.names[i]=i<count?label(i):"Contact";}
  if(d.selectedContact>count || (d.view==am1::Contacts && d.selectedContact<count && !items[d.selectedContact].active))d.selectFirst();
  if(previous!=d.selectedContact)d.stop();
 }
 bool remove(int slot){if(!ready || slot<0 || slot>=count)return false;items[slot].active=false;items[slot].removePending=true;return save();}
 int pendingRemoval()const{for(int i=0;i<count;i++)if(items[i].removePending)return i;return -1;}
};
