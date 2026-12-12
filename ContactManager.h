#pragma once
#include "ContactProtocol.h"
#include "AppAllowlistEnforcement.h"
#include "ContactHTTP.h"
#include "WiFiModel.h"
#include <esp_system.h>
namespace am1contacts {
constexpr const char* managedPairingNotice="Managed in AM-1 app";
enum Page {Home,Add,ShowCode,EnterCode,ConfirmTarget,Requests,RequestDetail,Manage,Detail,RemoveConfirm,MyBox,Rename};
struct Model {
 Page page=Home;int row=0,slot=0,digit=0;char code[7]="000000",target[37]={},targetName[25]={},text[25]={};
 uint32_t expires=0,noticeUntil=0;const char* notice="";bool busy=false,exit=false,editSelf=false,pairingReadOnly=false;
 am1wifi::Model keyboard;Request selected;Request requests[8];int pending=0;
 int firstHomeRow()const{return pairingReadOnly?2:0;}
 int detailBackRow()const{return pairingReadOnly?2:3;}
 void tell(const char* value,uint32_t now){notice=value;noticeUntil=now+2500;}
 void open(){page=Home;row=0;exit=false;notice="";}
};
}
class ContactManager {
 ContactHTTP http;const char* host="",*token="",*identity="";uint32_t lastPoll=0;bool polled=false;
 char command[160]={};enum Work{Sync,Invite,Lookup,Request,Decision,AutoAccept,Remove,Name};Work work=Sync;
 const am1app::Allowlist* policy=nullptr;
 int removing=-1;char nonce[33]={};am1contacts::Snapshot snapshot;
 void newNonce(){uint8_t bytes[16];esp_fill_random(bytes,sizeof(bytes));const char* hex="0123456789abcdef";for(int i=0;i<16;i++){nonce[i*2]=hex[bytes[i]>>4];nonce[i*2+1]=hex[bytes[i]&15];}nonce[32]=0;}
 void queue(Work next,const char* text){http.cancel();work=next;snprintf(command,sizeof(command),"%s",text);model.busy=true;}
 void queuePairingDecision(const char* verb,const char* requestId,Work decision){
  char text[64];snprintf(text,sizeof(text),"%s %s",verb,requestId);queue(decision,text);
 }
 void acceptFirstApprovedRequest(uint32_t now){
  for(int i=0;i<snapshot.pending;++i){
   const auto& request=snapshot.requests[i];
   if(request.incoming && am1app::decideIncomingPairingRequest(policy,request.uuid)==am1app::PairingDecision::Accept){
    queuePairingDecision("ACCEPT",request.id,AutoAccept);
    model.busy=false; // Background acceptance never takes over the dial UI.
    http.begin(host,token,identity,command,now);
    return;
   }
  }
 }
 void showCode(){model.expires=0;newNonce();char b[80];snprintf(b,sizeof(b),"INVITE %s",nonce);queue(Invite,b);}
 void changePage(am1contacts::Page page){model.page=page;model.row=0;}
 const char* error(const char* reply){
  if(strstr(reply,"rate"))return "Too many tries";if(strstr(reply,"full"))return "Contact list full";if(strstr(reply,"code"))return "Code invalid/expired";
  if(strstr(reply,"expired"))return "Request expired";if(strstr(reply,"connected"))return "Already connected";if(strstr(reply,"pending"))return "Request pending";
  if(strstr(reply,"missing"))return "Request unavailable";return "Contact sync failed";
 }
public:
 // Setup owns this transport exclusively until registration completes.
 ContactHTTP& setupTransport(){return http;}
 ContactBook book;am1contacts::Model model;
 bool busy()const{return http.busy() || http.finished() || model.busy;}
 bool configured=false;
 void configure(const char* h,const char* auth,const char* id){host=h;token=auth;identity=id;configured=true;}
 void suspend(){http.cancel();model.busy=false;command[0]=0;polled=false;}
 void forceSync(){polled=false;}
 // Called on the main task after each publication (including offline recovery)
 // and when the operational assignment is cleared. Return the skipped count.
 int setAppAllowlist(const am1app::Allowlist* applied,am1::Experience& d){
  policy=applied;
  bool readOnly=am1app::dialPairingActionsAreReadOnly(policy);
  if(readOnly!=model.pairingReadOnly){
   suspend();model.pairingReadOnly=readOnly;
   model.open();model.pending=0;d.contactRequests=0;
   if(!strcmp(d.notice,"Contact request"))d.notice="";
  }
  if(!policy || !book.ready)return 0;
  auto plan=am1app::reconcileContactsWithAppAllowlist(book,*policy);
  bool changed=false;
  for(int i=0;i<plan.count;++i){
   const auto& slot=plan.slots[i];
   auto& contact=book.items[i];
   bool approved=slot.uuid!=nullptr;
   if(contact.active!=approved){contact.active=approved;changed=true;}
   if(!approved)continue;
   if(i>=book.count){strcpy(contact.uuid,slot.uuid);changed=true;}
   if(contact.removePending){contact.removePending=false;changed=true;}
   if(!contact.alias[0]){
    char name[sizeof(contact.name)]{};
    // F1 names are length-delimited UTF-8. Keep a NUL inside a name from
    // hiding the rest of it on the dial, which uses NUL-terminated labels.
    for(unsigned j=0;j<slot.owner->displayNameBytes;++j){
     char c=slot.owner->displayName[j];name[j]=c?c:'?';
    }
    if(strcmp(contact.name,name)){strcpy(contact.name,name);changed=true;}
   }
  }
  book.count=plan.count;
  if(changed){
   if(book.save())book.attach(d);
   else d.notify(book.error,millis());
  }
  return plan.skipped;
 }
 void input(char input,int delta,uint32_t now,am1::Experience& d){
  using namespace am1contacts;
  if(model.busy){if(input=='c'){suspend();model.exit=true;model.tell("Canceled",now);}return;}
  if(input=='b'){
   if(model.page==EnterCode){model.code[model.digit]=char('0'+((model.code[model.digit]-'0'+delta)%10+10)%10);return;}
   if(model.page==Rename){model.keyboard.browse(delta);return;}
   int maximum=model.page==Home?4-model.firstHomeRow():model.page==Add?2:model.page==ConfirmTarget || model.page==RemoveConfirm?1:model.page==Requests?model.pending:model.page==RequestDetail?(model.selected.incoming?2:1):model.page==Manage?book.count:model.page==Detail?model.detailBackRow():0;
   model.row=std::max(0,std::min(maximum,model.row+delta));return;
  }
  if(input=='c'){
   if(model.page==Rename){model.keyboard.record();return;}
   if(model.page==EnterCode && model.digit>0){--model.digit;return;}
   if(model.page==Home){model.exit=true;return;}
   changePage(model.page==Detail || model.page==RemoveConfirm?Manage:model.page==RequestDetail?Requests:model.page==ShowCode || model.page==EnterCode || model.page==ConfirmTarget?Add:Home);return;
  }
  if(model.page==Rename){
   if(input=='p'){
    const char* value=model.keyboard.candidate.password;if(!value[0] || strspn(value," ")==strlen(value)){model.tell("Enter a name",now);return;}
    if(strlen(value)>24){model.tell("Name: 24 chars max",now);return;}
    if(model.editSelf){char hex[49],b[80];am1contacts::hexName(value,hex);snprintf(b,sizeof(b),"NAME %s",hex);queue(Name,b);}
    else{snprintf(book.items[model.slot].alias,25,"%s",value);if(book.save()){book.attach(d);changePage(Detail);model.tell("Name saved",now);}else model.tell(book.error,now);}
   }else if(input=='k'){
    if(model.keyboard.key==model.keyboard.characterCount()+2){changePage(model.editSelf?MyBox:Detail);return;}
    if(strlen(model.keyboard.candidate.password)>=24 && model.keyboard.key<=model.keyboard.characterCount()){model.tell("Name: 24 chars max",now);return;}
    model.keyboard.click();
   }return;
  }
  if(input!='k')return;
  if(model.page==Home){int row=model.row+model.firstHomeRow();if(row==4){model.exit=true;return;}Page pages[]={Add,Requests,Manage,MyBox};changePage(pages[row]);}
  else if(model.page==Add){if(model.row==0){changePage(ShowCode);showCode();}else if(model.row==1){changePage(EnterCode);strcpy(model.code,"000000");model.digit=0;}else changePage(Home);}
  else if(model.page==ShowCode)showCode();
  else if(model.page==EnterCode){if(model.digit<5)++model.digit;else{char b[32];snprintf(b,sizeof(b),"LOOKUP %s",model.code);queue(Lookup,b);}}
  else if(model.page==ConfirmTarget){if(!model.row){changePage(Add);return;}newNonce();char b[128];snprintf(b,sizeof(b),"REQUEST %s %s %s",model.code,model.target,nonce);queue(Request,b);}
  else if(model.page==Requests){if(model.row==model.pending){changePage(Home);return;}model.selected=model.requests[model.row];changePage(RequestDetail);}
  else if(model.page==RequestDetail){
   int back=model.selected.incoming?2:1;if(model.row==back){changePage(Requests);return;}
   queuePairingDecision(model.selected.incoming?(model.row==0?"ACCEPT":"DECLINE"):"CANCEL",model.selected.id,Decision);
  }else if(model.page==Manage){if(model.row==book.count){changePage(Home);return;}model.slot=model.row;changePage(Detail);}
  else if(model.page==Detail){
   if(model.row==0){d.stop();d.selectedContact=model.slot;d.historyRow=0;d.view=am1::History;return;}
   if(model.row==model.detailBackRow()){changePage(Manage);return;}
   if(model.row==2){if(!book.items[model.slot].active){model.tell("Already removed",now);return;}changePage(RemoveConfirm);return;}
   model.editSelf=false;changePage(Rename);model.keyboard.page=am1wifi::Password;model.keyboard.bank=model.keyboard.key=0;am1wifi::copy(model.keyboard.candidate.password,book.label(model.slot));
  }else if(model.page==RemoveConfirm){
   if(model.row==0){changePage(Detail);return;}
   if(book.remove(model.slot)){suspend();book.attach(d);changePage(Manage);model.tell("Removed; syncing",now);polled=false;}else model.tell(book.error,now);
  }else if(model.page==MyBox){model.editSelf=true;changePage(Rename);model.keyboard.page=am1wifi::Password;model.keyboard.bank=model.keyboard.key=0;am1wifi::copy(model.keyboard.candidate.password,book.selfName);}
 }
 void service(uint32_t now,am1::Experience& d,bool online,bool allowed,bool backgroundAllowed=true){
  using namespace am1contacts;
  if(model.notice[0] && int32_t(now-model.noticeUntil)>=0)model.notice="";
  if(!configured || !book.ready || !allowed){if(busy())suspend();return;}
  if(!online){if(busy()){http.cancel();model.busy=false;command[0]=0;polled=true;lastPoll=now;model.tell("Connect Wi-Fi first",now);}return;}
  // Explicit invite/accept/name commands still run immediately. A passive sync
  // must not start (or keep handshaking) while the user turns the dial.
  if(!backgroundAllowed && !model.busy){
   if(http.busy() || http.finished()){http.cancel();lastPoll=now;polled=true;}return;
  }
  if(http.finished()){
   bool ok=http.ok();char* reply=http.response();model.busy=false;lastPoll=now;polled=true;
   if(!ok){model.tell(error(reply),now);http.cancel();command[0]=0;return;}
   if(work==Sync){
    bool valid=parse(reply,snapshot) && !strcmp(snapshot.self,book.selfUUID);
    if(valid && policy){
     // The relay still owns this Box's own name and the pending request IDs.
     // Only the app snapshot can change contact slots in managed mode.
     if(strcmp(book.selfName,snapshot.name)){
      strcpy(book.selfName,snapshot.name);
      if(!book.save()){model.tell(book.error,now);http.cancel();return;}
     }
     http.cancel();acceptFirstApprovedRequest(now);return;
    }
    if(!valid || !apply(snapshot,book)){model.tell(book.ready?"Invalid contact data":book.error,now);}
    else{
     bool newRequest=false;for(int i=0;i<snapshot.pending;i++)if(snapshot.requests[i].incoming){bool seen=false;for(int j=0;j<model.pending;j++)seen|=!strcmp(snapshot.requests[i].id,model.requests[j].id);newRequest|=!seen;}
     d.contactRequests=0;for(int i=0;i<snapshot.pending;i++)d.contactRequests+=snapshot.requests[i].incoming;
     model.pending=snapshot.pending;std::copy(snapshot.requests,snapshot.requests+snapshot.pending,model.requests);if(model.page==Requests)model.row=std::min(model.row,model.pending);book.attach(d);
     if(newRequest){d.wake(now);d.notify("Contact request",now);}
    }
   }else if(work==Invite){unsigned seconds;char code[7],extra;if(sscanf(reply,"CODE %6s %u %c",code,&seconds,&extra)==2 && strlen(code)==6 && seconds<=600){bool valid=true;for(char c:code)if(c && (c<'0' || c>'9'))valid=false;if(valid){strcpy(model.code,code);model.expires=now+seconds*1000;model.page=ShowCode;}else model.tell("Invalid contact data",now);}else model.tell("Invalid contact data",now);}
   else if(work==Lookup){char hex[49],extra;if(sscanf(reply,"TARGET %36s %48s %c",model.target,hex,&extra)==2 && validUUID(model.target) && name(hex,model.targetName))changePage(ConfirmTarget);else model.tell("Invalid contact data",now);}
   else if(work==Request){char id[33],extra;if(sscanf(reply,"REQUEST %32s %c",id,&extra)==1 && am1receive::hex(id,32)){changePage(Requests);model.tell("Request sent",now);polled=false;}else model.tell("Invalid contact data",now);}
   else if(strcmp(reply,"OK\n")){model.tell("Invalid contact data",now);}
   else{
    if(work==Remove && removing>=0){book.items[removing].removePending=false;if(!book.save())model.tell(book.error,now);removing=-1;}
    if(work==Decision){changePage(Requests);model.tell("Request updated",now);}
    if(work==Name){changePage(MyBox);model.tell("Name saved",now);}
    polled=false;
   }
   http.cancel();command[0]=0;return;
  }
  if(http.busy()){http.service(now);return;}
  if(model.busy){http.begin(host,token,identity,command,now);return;}
  if(polled && now-lastPoll<15000)return;
  removing=book.pendingRemoval();
  if(removing>=0){char b[64];snprintf(b,sizeof(b),"REMOVE %s",book.items[removing].uuid);queue(Remove,b);}
  else{work=Sync;command[0]=0;http.begin(host,token,identity,"",now);}
 }
};
