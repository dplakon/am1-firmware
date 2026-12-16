#pragma once
#include "ScreenStyle.h"
#include "WiFiModel.h"
class WiFiUI {
 ScreenStyle s;
 void ssid(const char* p,int y=112){char b[33];am1wifi::copy(b,p);for(char* c=b;*c;c++)if(uint8_t(*c)<32 || uint8_t(*c)>126)*c='?';s.sub(b,y);}
public:
 explicit WiFiUI(Adafruit_GFX& c):s(c){}
 void prompt(int top=0,int bottom=240){
  s.clipTop=top;s.clipBottom=bottom;
  s.start("WI-FI OFFLINE",false);
  s.title("Find network?");
  s.sub("Click dial for Wi-Fi.",102);
  s.sub("Turn dial to skip.",136);
  s.footer("FIND","","PLAY");
 }
 void draw(const am1wifi::Model& m,uint32_t now,int clipTop=0,int clipBottom=240){
  s.clipTop=clipTop;s.clipBottom=clipBottom;
  using namespace am1wifi;char b[96];s.start("SETTINGS > WI-FI",m.connected);
  if(m.page==Home){
   const char* actions[]={"Find network",m.connected || m.connecting?"Disconnect":"Reconnect","Forget network","Back"};for(int i=0;i<4;i++)s.choice(actions[i],60+i*30,m.homeRow==i);s.footer("SEL","BACK","");
  }else if(m.page==Networks){
   if(m.scanning){s.title("Searching...");s.sub("2.4 GHz networks");}
   else{int first=std::max(0,m.row-2);for(int i=0;i<3 && first+i<=m.count;i++){int index=first+i;s.choice(index==m.count?"Scan again":m.networks[index].ssid,60+i*28,index==m.row);}if(m.row<m.count)ssid(m.networks[m.row].ssid,154);}
   s.footer("SEL","BACK","");
  }else if(m.page==Password){
   // One large selected character replaces the tiny keyboard grid. All banks/actions remain available.
   s.text("Password",16,52,2);ssid(m.candidate.ssid,78);
   // Keep the most recently entered characters visible on the single line.
   size_t n=strlen(m.candidate.password);
   if(n>24){snprintf(b,sizeof(b),"...%s",m.candidate.password+n-21);s.text(b,16,120,2);}
   else s.text(m.candidate.password,16,120,2);
   int chars=m.characterCount();char glyph[2]={m.key<chars?m.characters()[m.key]:char(0),0};
   const char* label=m.key<chars?glyph:m.key==chars?"SPACE":m.key==chars+1?"DELETE":"BACK";
   s.text(label,16,148,3,ScreenStyle::yellow,16);s.text(m.bankName(),248,152,2,ScreenStyle::muted,4);
   s.footer("ADD",m.nextBankName(),"JOIN");
  }else if(m.page==Joining){s.title("Connecting...");ssid(m.candidate.ssid[0]?m.candidate.ssid:m.activeSSID);s.footer("","CANCEL","");}
  else if(m.page==JoinError){s.title("Cannot connect");s.sub("Check password and router signal.");s.footer(m.candidate.security==Open?"RETRY":"EDIT","BACK","RETRY");}
  else{s.title("Forget network?");s.choice("Keep network",116,m.confirmRow==0);s.choice("Forget network",148,m.confirmRow==1);s.footer("SEL","BACK","");}
  s.notice(m.notice);
 }
};
