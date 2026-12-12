#pragma once
#include "ScreenStyle.h"
#include "ContactManager.h"
class ContactSettingsUI {
 ScreenStyle s;
public:
 explicit ContactSettingsUI(Adafruit_GFX& c):s(c){}
 void draw(const am1contacts::Model& m,const ContactBook& book,uint32_t now,int top=0,int bottom=240,bool online=true){
  using namespace am1contacts;s.clipTop=top;s.clipBottom=bottom;s.start("SETTINGS > CONTACTS",online);char b[96];
  auto choices=[&](const char* const* labels,int count){int first=std::max(0,m.row-2);for(int i=first;i<count && i<first+3;i++)s.choice(labels[i],60+(i-first)*34,m.row==i);};
  if(!book.ready){s.title("Contacts unavailable");s.sub(book.error);s.footer("","BACK","");return;}
  if(m.page==Home){const char* labels[]={"Add contact","Requests","Manage contacts","My box","Back"};int first=m.firstHomeRow();
   choices(labels+first,5-first);
   if(m.pairingReadOnly)s.sub(managedPairingNotice,170);
   else if(m.pending){snprintf(b,sizeof(b),"%d pending",m.pending);s.sub(b,170,ScreenStyle::yellow);}}
  else if(m.page==Add){s.header("CONTACTS > ADD");const char* labels[]={"Show my code","Enter a code","Back"};choices(labels,3);}
  else if(m.page==ShowCode){s.header("MY INVITE CODE");if(m.expires && int32_t(m.expires-now)>0){snprintf(b,sizeof(b),"%.3s %.3s",m.code,m.code+3);s.text(b,16,62,5);snprintf(b,sizeof(b),"Expires in %lu:%02lu",(unsigned long)((m.expires-now)/60000),(unsigned long)((m.expires-now)/1000%60));s.sub(b,126);s.sub("Share with another box",164);}else{s.title(m.busy?"Getting code...":"Code expired");s.sub("Click for a new code");}s.footer("NEW","BACK","");}
  else if(m.page==EnterCode){s.header("ENTER INVITE CODE");s.text(m.code,16,62,5);s.c.fillRect(16+m.digit*30,111,27,3,ScreenStyle::blue);s.sub("Turn to change digit",139);s.sub("Click for next digit",168);s.footer(m.digit==5?"FIND":"NEXT","BACK","");}
  else if(m.page==ConfirmTarget){s.header("SEND CONTACT REQUEST");s.title(m.targetName);s.choice("Cancel",122,m.row==0);s.choice("Send request",156,m.row==1);}
  else if(m.page==Requests){s.header("CONTACT REQUESTS");int first=std::max(0,m.row-2);for(int i=first;i<=m.pending && i<first+3;i++){if(i==m.pending)strcpy(b,"Back");else snprintf(b,sizeof(b),"%s %s",m.requests[i].incoming?"IN":"OUT",m.requests[i].name);s.choice(b,60+(i-first)*34,m.row==i);}if(!m.pending)s.sub("No pending requests",170);}
  else if(m.page==RequestDetail){s.header(m.selected.incoming?"CONTACT REQUEST":"REQUEST SENT");s.title(m.selected.name);const char* labels[]={m.selected.incoming?"Accept":"Cancel request",m.selected.incoming?"Decline":"Back","Back"};for(int i=0;i<(m.selected.incoming?3:2);i++)s.choice(labels[i],116+i*28,m.row==i);}
  else if(m.page==Manage){s.header("MANAGE CONTACTS");int first=std::max(0,m.row-2);for(int i=first;i<=book.count && i<first+3;i++){if(i==book.count)strcpy(b,"Back");else snprintf(b,sizeof(b),"%s%s",book.items[i].active?"":"~ ",book.label(i));s.choice(b,60+(i-first)*34,m.row==i);}s.text("~ archived conversation",16,174,1,ScreenStyle::muted,28);}
  else if(m.page==Detail){s.header(book.items[m.slot].active?"CONTACT":"ARCHIVED CONTACT");s.title(book.label(m.slot));const char* labels[]={"History","Rename",book.items[m.slot].active?"Remove":"Removed","Back"};int back=m.detailBackRow();labels[back]="Back";int first=std::max(0,m.row-2);for(int i=first;i<=back && i<first+3;i++)s.choice(labels[i],116+(i-first)*28,m.row==i);}
  else if(m.page==RemoveConfirm){s.header("REMOVE CONTACT?");s.title(book.label(m.slot));s.choice("Cancel",116,m.row==0);s.choice("Remove",146,m.row==1);s.text("Recordings are kept",16,183,1,ScreenStyle::muted,28);}
  else if(m.page==MyBox){s.header("MY BOX");s.title(book.selfName);s.text("DEVICE ID",16,112,1,ScreenStyle::muted);s.text(book.selfUUID,16,132,1,ScreenStyle::white,24,2);s.footer("RENAME","BACK","");}
  else if(m.page==Rename){s.header(m.editSelf?"NAME YOUR BOX":"CONTACT NICKNAME");s.text(m.keyboard.candidate.password,16,65,2,ScreenStyle::white,24);int n=m.keyboard.characterCount();char glyph[2]={m.keyboard.key<n?m.keyboard.characters()[m.keyboard.key]:char(0),0};const char* label=m.keyboard.key<n?glyph:m.keyboard.key==n?"SPACE":m.keyboard.key==n+1?"DELETE":"BACK";s.text(label,16,127,3,ScreenStyle::yellow);s.text(m.keyboard.bankName(),248,132,2,ScreenStyle::muted,4);s.footer("ADD",m.keyboard.nextBankName(),"SAVE");}
  if(m.page!=ShowCode && m.page!=EnterCode && m.page!=MyBox && m.page!=Rename)s.footer("SEL","BACK","");
  if(m.busy)s.notice("Connecting...");else s.notice(m.notice);
 }
};
