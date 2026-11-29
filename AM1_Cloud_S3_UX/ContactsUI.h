#pragma once
#include "ScreenStyle.h"
#include "Experience.h"
class ContactsUI {
 ScreenStyle s;
public:
 explicit ContactsUI(Adafruit_GFX& c):s(c){}
 void draw(am1::Experience& d,uint32_t now,bool encoderOK,bool cardOK,const char* network="",const char* cardStatus="Check SD",const char* cardDetail=""){
  using namespace am1;char b[96],a[12],z[12];auto draft=d.draft();auto m=d.current();
  bool connected=strstr(network,"connected") && !strstr(network,"disconnected");
  s.start(!d.awake?"AM-1":d.confirmingDeletion()?"CONFIRM":d.view==History?"HISTORY":d.view==Contacts?"CONTACTS":"SETTINGS",connected);
  if(!d.awake){
   if(d.unread()==0 || now%1600<1100){snprintf(b,sizeof(b),"%d",d.unread());s.text(b,16,52,5);}
   s.sub(d.unread()==1?"New message":"New messages");if(!connected)s.text("WI-FI OFF",224,14,1,ScreenStyle::muted,12);
   s.footer("WAKE","","");return;
  }
  if(d.confirmingDeletion()){
   s.title(d.view==ClearConfirm?"Clear history?":"Delete message?");
   s.sub(d.confirmChoice?" > Delete":" > Cancel",116,d.confirmChoice?ScreenStyle::red:ScreenStyle::yellow);
   s.text("Unsent drafts are kept",16,146,2,ScreenStyle::muted);
   s.footer("SELECT","BACK","");
  }else if(d.view==SettingsMenu){
   const char* names[]={"Volume","Wi-Fi","Disk","Back"};s.title(names[d.settingsItem]);
   if(d.settingsItem==0){snprintf(b,sizeof(b),"%d%%",d.volumePercent);s.sub(b);}
   if(d.settingsItem==1)s.sub(network);
   if(d.settingsItem==2){snprintf(b,sizeof(b),"%d / %d messages",d.count,d.capacity);s.sub(b);s.text("Click to clear history",16,148,2,ScreenStyle::muted);}
   s.footer("OPEN","BACK","");
  }else if(d.view==VolumeEdit){
   s.c.fillRect(16,14,280,8,ScreenStyle::bg);s.text("SETTINGS > VOLUME",16,14,1,ScreenStyle::muted);snprintf(b,sizeof(b),"%d%%",d.volumePercent);s.text(b,16,56,5);s.bar(d.volumePercent,123);s.sub("Turn to adjust",148);s.footer("DONE","BACK","");
  }else if(d.view==History){
   int total=d.historyCount(d.selectedContact);auto item=d.historyAt(d.selectedContact,d.historyRow);
   s.title(item?(item->outgoing?"Sent message":"Received"):"No messages");
   if(item){snprintf(b,sizeof(b),"%d of %d  /  %s",d.historyRow+1,total,item->outgoing?"SENT":item->listened?"HEARD":"NEW");s.sub(b,110,item->listened?ScreenStyle::muted:ScreenStyle::yellow);ScreenStyle::duration(a,d.position);ScreenStyle::duration(z,item->duration);snprintf(b,sizeof(b),"%s / %s",a,z);s.sub(b,140);}
   s.footer(item?"DELETE":"BACK","BACK",d.playback==Playing?"PAUSE":"PLAY");
  }else if(!d.isContact()){
   s.title("Settings");s.sub("Device preferences");s.footer("OPEN","","");
  }else{
   bool recording=draft && draft->state==Recording,ready=draft && draft->state==DraftReady;
   s.c.fillRect(16,14,280,8,ScreenStyle::bg);s.text(recording?"RECORDING":ready?(d.sending?"SENDING":"DRAFT"):"CONTACTS",16,14,1,ScreenStyle::muted);
   s.title(d.names[d.selectedContact]);
   if(recording){ScreenStyle::duration(a,d.recordedMs);snprintf(b,sizeof(b),"%s / 0:20",a);s.sub(b);s.bar(d.micLevel,144,d.micClipped?ScreenStyle::red:ScreenStyle::green);s.text(d.micClipped?"CLIPPING":"MIC LEVEL",16,159,1,ScreenStyle::muted);s.footer("","","");s.c.fillCircle(22,222,7,ScreenStyle::red);s.text(d.saving?"SAVING":"RELEASE TO FINISH",38,215,2,ScreenStyle::white,22);}
   else if(ready){ScreenStyle::duration(a,d.playback==Idle?0:d.position);ScreenStyle::duration(z,draft->message.duration);snprintf(b,sizeof(b),"%s / %s",a,z);s.sub(b);if(d.sending){s.bar(d.sendPercent,146);s.footer("","CANCEL","");}else{s.text(d.playback==Playing?"PREVIEWING":"Ready to send",16,148,2,ScreenStyle::muted);s.footer("SEND","RETRY",d.playback==Playing?"PAUSE":"PLAY");}}
   else{int unread=0,heard=0;for(int i=0;i<d.count;i++){auto &v=d.messages[i];if(v.contact==d.selectedContact && !v.outgoing)(v.listened?heard:unread)++;}
    snprintf(b,sizeof(b),"%d new",unread);s.c.fillRect(16,110,84,22,ScreenStyle::yellow);s.text(b,20,113,2,ScreenStyle::bg,6);snprintf(b,sizeof(b),"%d heard",heard);s.text(b,104,113,2,ScreenStyle::muted,16);
    if(m && d.playback!=Idle){ScreenStyle::duration(a,d.position);ScreenStyle::duration(z,m->duration);snprintf(b,sizeof(b),"%s / %s",a,z);s.sub(b,146);}
    s.footer("SELECT","REC",d.playback==Playing?"PAUSE":"PLAY");
   }
  }
  if(!cardOK)s.notice(cardDetail[0]?cardDetail:cardStatus);else if(!encoderOK)s.notice("Check dial connection");else s.notice(d.notice);
 }
};
