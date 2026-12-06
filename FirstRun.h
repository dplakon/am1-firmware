#pragma once
#include "DeviceIdentity.h"
#include "ContactHTTP.h"
#include "WiFiModel.h"
// Reuse the contact transport and editor; they never run concurrently with setup.
class FirstRun {
 DeviceIdentity& id;ContactHTTP& http;am1wifi::Model& editor;
 bool attempted=false;uint32_t lastAttempt=0;const char* notice="";
public:
 int row=0;bool openWiFi=false;
 struct Frame {int phase=0,row=0;bool online=false,busy=false;char name[25]={},key[16]={},bank[5]={},nextBank[5]={},notice[21]={};};
 FirstRun(DeviceIdentity& i,ContactHTTP& h,am1wifi::Model& e):id(i),http(h),editor(e){}
 bool active()const{return !id.ready || !id.registered;}
 bool busy()const{return http.busy() || http.finished();}
 void begin(){editor.page=am1wifi::Password;editor.bank=editor.key=0;editor.candidate.password[0]=0;}
 void input(char key,int delta){
  if(id.needsName){
   if(key=='b')editor.browse(delta);
   else if(key=='c')editor.record();
   else if(key=='k'){
    if(editor.key==editor.characterCount()+2)return;
    if(strlen(editor.candidate.password)>=24 && editor.key<=editor.characterCount()){notice="Name: 24 chars max";return;}
    editor.click();notice="";
   }else if(key=='p'){
    if(!editor.candidate.password[0] || strspn(editor.candidate.password," ")==strlen(editor.candidate.password)){notice="Enter your name";return;}
    if(!id.create(editor.candidate.password)){notice=id.error;return;}notice="Name saved";
   }return;
  }
  if(!id.ready)return;
  if(key=='b')row=std::max(0,std::min(1,row+delta));
  if(key=='k'){
   if(row==0){http.cancel();openWiFi=true;}
   else{http.cancel();attempted=false;notice="";}
  }
 }
 void service(const char* host,uint32_t now,bool online,bool allowed){
  if(!active() || !id.ready)return;
  if(!online || !allowed){if(busy())http.cancel();return;}
  if(http.finished()){
   if(http.ok() && !strcmp(http.response(),"OK\n")){
    if(!id.confirm())notice=id.error;
   }else notice=http.status==429?"Setup busy; retry":http.status==409?"Identity conflict":"Setup failed; retry";
   http.cancel();lastAttempt=now;return;
  }
  if(http.busy()){http.service(now);return;}
  if(attempted && now-lastAttempt<60000)return;
  char text[60],hex[49];const char* digits="0123456789abcdef";size_t n=strlen(id.name);
  for(size_t i=0;i<n;i++){hex[i*2]=digits[uint8_t(id.name[i])>>4];hex[i*2+1]=digits[uint8_t(id.name[i])&15];}hex[n*2]=0;
  snprintf(text,sizeof(text),"REGISTER %s",hex);attempted=true;lastAttempt=now;notice="";
  http.begin(host,id.token,id.uuid,text,now,"/api/register");
 }
 Frame frame(bool online)const{
  Frame f;f.phase=id.needsName?0:!id.ready?2:1;f.online=online;f.busy=busy();f.row=row;
  snprintf(f.name,sizeof(f.name),"%s",id.needsName?editor.candidate.password:id.name);
  int n=editor.characterCount();if(editor.key<n){f.key[0]=editor.characters()[editor.key];f.key[1]=0;}else snprintf(f.key,sizeof(f.key),"%s",editor.key==n?"SPACE":editor.key==n+1?"DELETE":"BACK");
  snprintf(f.bank,sizeof(f.bank),"%s",editor.bankName());snprintf(f.nextBank,sizeof(f.nextBank),"%s",editor.nextBankName());
  snprintf(f.notice,sizeof(f.notice),"%s",!id.ready && !id.needsName?id.error:notice);return f;
 }
};
