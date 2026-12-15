#pragma once
#include <Adafruit_GFX.h>
#include <cstring>
#include <cstdio>
#include <algorithm>
#include "MessageScreenColors.h"
#include "SmoothFont.h"
// Fixed-width typography and bounded wrapping keep every screen readable at 320x240.
class ScreenStyle {
 const MessageScreenColors colors;
public:
 Adafruit_GFX& c;
 int clipTop=0,clipBottom=240;
 static constexpr uint16_t bg=0,white=0xffff,muted=0xad55,yellow=0xff20,red=0xe986,blue=0x52df,green=0x4d69,panel=0x2104;
 explicit ScreenStyle(Adafruit_GFX& canvas,MessageScreenColors colors={}):colors(colors),c(canvas){}
 void text(const char* s,int x,int y,int size=2,uint16_t ink=white,int columns=24,int lines=1,uint16_t background=bg){
  const uint16_t surface=background==bg?colors.background:background;
  const char* p=s;
  for(int line=0;*p && line<lines;line++){
   char b[65];int n=std::min(int(strlen(p)),std::min(columns,64));
   if(int(strlen(p))>n && line+1<lines){int split=n;while(split>0 && p[split]!=' ')--split;if(split>0)n=split;}
   memcpy(b,p,n);b[n]=0;p+=n;while(*p==' ')++p;
   if(*p && line+1==lines && n>=3){b[n-3]='.';b[n-2]='.';b[n-1]='.';}
   SmoothFont::draw(c,b,x,y+line*size*9,size,colors.textColor(ink),surface,clipTop,clipBottom);
  }
 }
 void start(const char* title,bool connected=true){
  c.fillScreen(colors.background);text(title,16,12,2,muted,23);
  const uint16_t online=colors.invertText?0x0366:green;
  const uint16_t offline=colors.invertText?0x630c:muted;
  c.fillCircle(302,18,3,connected?online:offline);
 }
 void title(const char* s){text(s,16,52,3,white,16,2);}
 void sub(const char* s,int y=112,uint16_t color=muted){text(s,16,y,2,color,24,2);}
 void bar(int value,int y,uint16_t ink=green){c.fillRect(16,y,288,10,panel);c.fillRect(16,y,288*std::max(0,std::min(100,value))/100,10,ink);}
 void footer(const char* dial,const char* rec,const char* play){
  if(*dial){c.drawCircle(22,222,7,blue);c.drawCircle(22,222,6,blue);text(dial,35,215,2,white,6);}
  if(*rec){c.fillCircle(126,222,7,red);text(rec,139,215,2,white,6);}
  if(*play){c.fillTriangle(230,215,230,229,241,222,colors.textColor(white));text(play,247,215,2,white,5);}
 }
 void header(const char* label,uint16_t ink=muted){c.fillRect(0,0,294,48,colors.background);text(label,16,12,2,ink,23,2);}
 void notice(const char* label){
  if(!*label)return;
  c.fillRect(0,0,294,48,colors.background);
  // All current messages fit; cap future messages to one 20-character line.
  text(label,16,12,2,yellow,20,1);
 }
 void choice(const char* label,int y,bool active){text(active?">":" ",16,y,2,white,1);text(label,40,y,2,white,22);}
 static void duration(char* b,uint32_t ms){snprintf(b,12,"%lu:%02lu",(unsigned long)(ms/60000),(unsigned long)(ms/1000%60));}
};
