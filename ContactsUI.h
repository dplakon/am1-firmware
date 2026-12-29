#pragma once
#include "ScreenStyle.h"
#include "Experience.h"
#include "AudioLimits.h"
#include "IdleShapes.h"
#include <time.h>
#include <ctype.h>
class ContactsUI {
 ScreenStyle s;
 uint32_t dialNoticeStart = 0;
 bool dialNoticeShown = false, dialNoticeVisible = false;

 public:
 explicit ContactsUI(Adafruit_GFX& c):s(c){}
 bool dismissDialNotice() {
  const bool visible = dialNoticeVisible;
  dialNoticeVisible = false;
  return visible;
 }

 // Capture once per frame. Sticky fallback keeps the notice pending until the dial is idle.
 void captureDialNotice(am1::Experience& d, uint32_t now, bool slow, bool encoderOK, bool cardOK, bool busy) {
  constexpr uint32_t duration = 2200;
  if (!slow) return;
  if (d.view == am1::SettingsMenu && d.settingsItem == 2 && !d.notice[0]) d.notice = "Dial may be slower";
  const bool idle = encoderOK && cardOK && !busy && d.awake && d.view == am1::Contacts &&
                    d.playback == am1::Idle && !d.recording() && !d.saving && !d.sending &&
                    !d.sendRequested && !d.deleteRequested && !d.notice[0] &&
                    (!d.draft() || d.draft()->state == am1::None);
  if (!idle || (dialNoticeVisible && now - dialNoticeStart >= duration))
   dismissDialNotice();
  else if (!dialNoticeShown && now - d.lastInteraction < 60000 - duration) {
   dialNoticeStart = now;
   dialNoticeShown = dialNoticeVisible = true;
  }
 }

 void draw(am1::Experience& d,uint32_t now,bool encoderOK,bool cardOK,const char* network="",const char* cardStatus="Check SD",const char* cardDetail="",int clipTop=0,int clipBottom=240){
  s.clipTop=clipTop;s.clipBottom=clipBottom;
  if (dialNoticeVisible) {
   s.c.fillScreen(ScreenStyle::bg);
   s.text("The dial may", 52, 88, 3, ScreenStyle::yellow);
   s.text("be slower", 79, 125, 3, ScreenStyle::yellow);
   return;
  }
  using namespace am1;char b[96],a[12],z[12];auto draft=d.draft();auto m=d.current();
  bool connected=strstr(network,"connected") && !strstr(network,"disconnected");
  s.start(!d.awake?"AM-1":d.confirmingDeletion()?"CONFIRM":d.view==History?"HISTORY":d.view==Contacts && d.isContact()?"CONTACTS":"SETTINGS",connected);
  if(!d.awake){
   if(d.unread()==0){IdleShapes::draw(s.c,now,clipTop,clipBottom);s.text("No new messages",70,180,2,ScreenStyle::muted,15);}
   else{if(now%1600<1100){snprintf(b,sizeof(b),"%d",d.unread());s.text(b,16,52,5);}s.sub(d.unread()==1?"New message":"New messages");}
   if(!connected)s.text("WI-FI OFF",184,14,2,ScreenStyle::muted,9);
   s.footer("WAKE","","");return;
  }
  if(d.view==USBExport){
   s.header("DISK > USB");s.title("Read-only USB");s.sub("Copy WAVs from am1-box",112);
   s.sub("Eject on computer before Done",154);s.footer("DONE","","");return;
  }
  if(d.view==DiskMenu){
   s.header("SETTINGS > DISK");s.choice("Mount USB",64,d.diskItem==0);s.choice("Clear history",100,d.diskItem==1);s.choice("Erase & set up again",136,d.diskItem==2);s.choice("Back",172,d.diskItem==3);s.footer("SEL","BACK","");
  }else if(d.confirmingDeletion()){
   s.title(d.view==ClearConfirm?"Clear history?":"Delete message?");
   s.choice("Cancel",110,d.confirmChoice==0);s.choice(d.view==ClearConfirm?"Clear history":"Delete message",138,d.confirmChoice==1);
   s.text("Unsent drafts are kept",16,176,2,ScreenStyle::muted);
   s.footer("SEL","BACK","");
  }else if(d.view==SettingsMenu){
   s.title(d.settings[d.settingsItem].label);
   if(d.settingsItem==0){snprintf(b,sizeof(b),"%d%%",d.volumePercent);s.sub(b);}
   if(d.settingsItem==1)s.sub(network);
   if(d.settingsItem==3)s.sub("Managed in AM-1 app");
   if(d.settingsItem==2){snprintf(b,sizeof(b),"%d messages",d.count+(d.groups?d.groups->total:0));s.sub(b);snprintf(b,sizeof(b),"%llu MB free",(unsigned long long)(d.diskFree/1048576));s.text(b,16,148,2,ScreenStyle::muted);}
   s.footer("OPEN","BACK","");
  }else if(d.view==VolumeEdit){
   s.header("SETTINGS > VOLUME");snprintf(b,sizeof(b),"%d%%",d.volumePercent);s.text(b,16,56,5);s.bar(d.volumePercent,123);s.sub("Turn to adjust",148);s.footer("DONE","BACK","");
  }else if(d.view==History && d.onMuteRow()){
   s.header("HISTORY");
   s.title(d.muteLabel());
   s.sub(d.selectedName(),100);
   s.text(d.groupId,16,146,1,ScreenStyle::muted,38);
   snprintf(b,sizeof(b),"%d messages",d.selectedCount());s.text(b,16,168,2,ScreenStyle::muted);
   s.footer("TOGGLE","BACK","");
  }else if(d.view==History){
   int total=d.selectedCount();auto item=d.selectedRow(d.historyRow);
   const char* name=d.selectedName();char contact[12]={};
   size_t length=strlen(name),shown=std::min(length,size_t(8));
   for(size_t i=0;i<shown;i++)contact[i]=char(toupper(static_cast<unsigned char>(name[i])));
   if(length>8)memcpy(contact+shown,"...",4);
   snprintf(b,sizeof(b),"HISTORY > %s",contact);s.header(b);
   if(item && item->eventTime){time_t epoch=item->eventTime;struct tm local;localtime_r(&epoch,&local);strftime(b,sizeof(b),"%b %d, %Y",&local);s.title(b);strftime(b,sizeof(b),"%I:%M %p",&local);s.text(b,16,86,2,ScreenStyle::muted);}
   else s.title(item?"Date unavailable":"No messages");
   if(item){snprintf(b,sizeof(b),"%d of %d  /  %s",d.historyRow+1,total,item->outgoing?"SENT":item->listened?"HEARD":"NEW");s.sub(b,110,item->listened?ScreenStyle::muted:ScreenStyle::yellow);ScreenStyle::duration(a,d.position);ScreenStyle::duration(z,item->duration);snprintf(b,sizeof(b),"%s / %s",a,z);s.sub(b,140);}
   if(d.selected.group()){
    snprintf(b,sizeof(b),"GROUP %.8s / %.6s",contact,d.groupId);s.header(b);
    if(item)s.text(item->outgoing?"You":d.groupSender,16,165,2,ScreenStyle::white,24,2);
   }
   s.footer(item?"DELETE":"BACK","BACK",d.playback==Playing?"PAUSE":"PLAY");
  }else if(!d.isContact()){
   s.title("Settings");s.sub("Device preferences");s.footer("OPEN","","");
  }else{
   bool recording=draft && draft->state==Recording,ready=draft && draft->state==DraftReady;
   s.header(recording?"RECORDING":ready?(d.sending?"SENDING":"DRAFT"):"CONTACTS");
   s.title(d.selectedName());
   if(d.selected.group()){
    snprintf(b,sizeof(b),"%s %.6s%s",recording?"REC GROUP":ready?"TO GROUP":"GROUP",d.groupId,d.muted?" MUTED":"");
    s.header(b);s.text(d.groupId,16,102,1,ScreenStyle::muted,38);
   }
   if(recording){ScreenStyle::duration(a,d.recordedMs);ScreenStyle::duration(z,am1audio::maxDurationMs);snprintf(b,sizeof(b),"%s / %s",a,z);s.sub(b);s.bar(d.micLevel,144,d.micClipped?ScreenStyle::red:ScreenStyle::green);s.text(d.micClipped?"CLIPPING":"MIC LEVEL",16,159,1,ScreenStyle::muted);s.footer("","","");s.c.fillCircle(22,222,7,ScreenStyle::red);s.text(d.saving?"SAVING":"RELEASE TO FINISH",38,215,2,ScreenStyle::white,22);}
   else if(ready){ScreenStyle::duration(a,d.playback==Idle?0:d.position);ScreenStyle::duration(z,draft->message.duration);snprintf(b,sizeof(b),"%s / %s",a,z);s.sub(b);if(d.sending){s.bar(d.sendPercent,146);s.footer("","CANCEL","");}else{s.text(d.playback==Playing?"PREVIEWING":"Ready to send",16,148,2,ScreenStyle::muted);s.footer("SEND","RETRY",d.playback==Playing?"PAUSE":"PLAY");}}
   else{int unread=d.selectedUnread(),heard=d.selectedReceived()-unread;
    int heardX=16,heardY=113;
    if(unread){snprintf(b,sizeof(b),"%d new",unread);int width=int(strlen(b))*12+8;s.c.fillRect(16,110,width,22,ScreenStyle::yellow);s.text(b,20,113,2,ScreenStyle::bg,24,1,ScreenStyle::yellow);heardX=16+width+12;}
    snprintf(b,sizeof(b),"%d heard",heard);if(heardX+int(strlen(b))*12>304){heardX=16;heardY=140;}s.text(b,heardX,heardY,2,ScreenStyle::muted,24);
    if(m && d.playback!=Idle){ScreenStyle::duration(a,d.position);ScreenStyle::duration(z,m->duration);snprintf(b,sizeof(b),"%s / %s",a,z);s.sub(b,heardY==140?174:146);}
    if(d.selected.group() && m)s.text(d.groupSender,16,190,2,ScreenStyle::white,24);
    s.footer(d.selected.group()?"OPEN":"SEL",!d.canSend()?"":"REC",d.playback==Playing?"PAUSE":"PLAY");
   }
  }
  if(!cardOK)s.notice(cardDetail[0]?cardDetail:cardStatus);else if(!encoderOK)s.notice("Check dial wiring");else s.notice(d.notice);
 }
};
