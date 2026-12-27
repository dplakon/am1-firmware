#pragma once
#include "Experience.h"
#include "ScreenStyle.h"

// Snapshot only the three visible rows for the entire banded display frame.
class ContactSettingsUI {
  ScreenStyle screen;
  char labels[3][32]{};
  int selected=0,count=0;
  bool groups=false;
public:
  explicit ContactSettingsUI(Adafruit_GFX& canvas):screen(canvas){}
  static void label(char (&out)[32],am1::ThreadInfo item){
    const char* status=item.muted?"Muted ":"";
    const char* mark=item.onDial?"":"~ ";
    snprintf(out,sizeof(out),"%s%s%s",mark,status,item.name);
  }
  void capture(const am1::Experience& device){
    groups=device.view==am1::GroupSettings;
    const int end=device.listCount();
    const int row=std::min(device.listRow,end);
    const int first=std::max(0,row-2);
    selected=row-first;
    count=std::min(3,end-first+1);
    for(int i=0;i<count;++i){
      if(first+i==end)strcpy(labels[i],"Back");
      else label(labels[i],device.listItem(first+i));
    }
  }
  void draw(int top,int bottom,bool online) {
    screen.clipTop=top; screen.clipBottom=bottom;
    screen.start(groups?"SETTINGS > GROUPS":"SETTINGS > CONTACTS",online);
    if(!groups)screen.header("CONVERSATIONS");
    for(int i=0;i<count;++i)screen.choice(labels[i],60+i*34,i==selected);
    screen.sub(groups?"~ Read only":"Managed in AM-1 app",170);
    screen.footer("OPEN","BACK","");
  }
};
