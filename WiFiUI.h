#pragma once
#include "ScreenStyle.h"
#include "WiFiModel.h"
class WiFiUI {
 ScreenStyle s;
 void ssid(const char* p,int y=112){char b[33];am1wifi::copy(b,p);for(char* c=b;*c;c++)if(uint8_t(*c)<32 || uint8_t(*c)>126)*c='?';s.sub(b,y);}
public:
 explicit WiFiUI(Adafruit_GFX& c):s(c){}
 void draw(const am1wifi::Model& m,uint32_t now){
  using namespace am1wifi;char b[96];s.start("SETTINGS > WI-FI",m.connected);
  if(m.page==Home){
   const char* actions[]={"Find network",m.connected || m.connecting?"Disconnect":"Reconnect","Forget network","Back"};s.title(actions[m.homeRow]);
   ssid(m.connected?m.activeSSID:m.hasSaved?m.savedSSID:"No saved network");s.text(m.connected?"CONNECTED":m.connecting?"CONNECTING":"WI-FI OFF",16,154,2,ScreenStyle::muted);s.footer("SELECT","BACK","");
  }else if(m.page==Networks){
   if(m.scanning){s.title("Searching...");s.sub("2.4 GHz networks");}
   else if(m.row==m.count){s.title("Scan again");s.sub(m.count?"Search for networks":"No networks found");}
   else{const auto& n=m.networks[m.row];s.title("Join network");ssid(n.ssid);snprintf(b,sizeof(b),"%d/%d  %s",m.row+1,m.count,n.security==Open?"OPEN":n.security==Personal?"PASSWORD":"UNSUPPORTED");s.text(b,16,154,2,ScreenStyle::muted);}
   s.footer("SELECT","BACK","");
  }else if(m.page==Password){
   // One large selected character replaces the tiny keyboard grid. All banks/actions remain available.
   s.text("Password",16,42,2);ssid(m.candidate.ssid,66);
   int n=strlen(m.candidate.password);snprintf(b,sizeof(b),"%d characters entered",n);s.text(b,16,108,2,ScreenStyle::muted);
   int chars=m.characterCount();char glyph[2]={m.key<chars?m.characters()[m.key]:char(0),0};
   const char* label=m.key<chars?glyph:m.key==chars?"SPACE":m.key==chars+1?"DELETE":"BACK";
   s.text(label,16,137,3,ScreenStyle::yellow,16);s.text(m.bankName(),248,145,2,ScreenStyle::muted,4);
   s.footer("ADD",m.nextBankName(),"JOIN");
  }else if(m.page==Joining){s.title("Connecting...");ssid(m.candidate.ssid[0]?m.candidate.ssid:m.activeSSID);s.footer("","CANCEL","");}
  else if(m.page==JoinError){s.title("Cannot connect");s.sub("Check password and router signal.");s.footer(m.candidate.security==Open?"RETRY":"EDIT","BACK","RETRY");}
  else{s.title("Forget network?");ssid(m.savedSSID);s.text(m.confirmRow?"> Forget":"> Keep network",16,155,2,m.confirmRow?ScreenStyle::red:ScreenStyle::yellow);s.footer("SELECT","BACK","");}
  s.notice(m.notice);
 }
};
