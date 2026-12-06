#pragma once
#include "FirstRun.h"
#include "ScreenStyle.h"
class FirstRunUI {
 ScreenStyle s;
public:
 explicit FirstRunUI(Adafruit_GFX& canvas):s(canvas){}
 void draw(const FirstRun::Frame& f,int top=0,int bottom=240){
  s.clipTop=top;s.clipBottom=bottom;s.start("WELCOME TO AM-1",f.online);
  if(f.phase==0){
   s.header("WHAT'S YOUR NAME?");s.text(f.name,16,65,2,ScreenStyle::white,24);
   s.text(f.key,16,127,3,ScreenStyle::yellow);s.text(f.bank,248,132,2,ScreenStyle::muted,4);
   s.footer("ADD",f.nextBank,"SAVE");
  }else if(f.phase==1){
   s.header("LET'S CONNECT");s.title(f.name);s.sub(f.online?"Registering this box":"Connect to Wi-Fi",108);
   s.choice("Wi-Fi setup",146,f.row==0);s.choice("Retry setup",178,f.row==1);s.footer("SEL","","");
  }else{s.title("Setup unavailable");s.sub("Check Serial Monitor");s.footer("","","");}
  s.notice(f.busy?"Registering...":f.notice);
 }
};
