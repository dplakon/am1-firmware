#pragma once
#include "ContactBook.h"
#include "ScreenStyle.h"

class ContactSettingsUI {
  ScreenStyle screen;
public:
  explicit ContactSettingsUI(Adafruit_GFX& canvas,MessageScreenColors colors={}):screen(canvas,colors){}
  void draw(int row,const ContactBook& book,int top,int bottom,bool online) {
    screen.clipTop=top; screen.clipBottom=bottom;
    screen.start("SETTINGS > CONTACTS",online);
    screen.header("CONVERSATIONS");
    int first=std::max(0,row-2);
    for (int i=first;i<=book.count && i<first+3;++i) {
      char label[32]="Back";
      if (i<book.count) snprintf(label,sizeof(label),"%s%s",book.items[i].active ? "" : "~ ",book.items[i].name);
      screen.choice(label,60+(i-first)*34,i==row);
    }
    screen.sub("Managed in AM-1 app",170);
    screen.footer("OPEN","BACK","");
  }
};
