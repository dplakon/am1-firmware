#pragma once
#include <stdint.h>
#include <cstring>
#include <algorithm>

namespace am1wifi {
enum Security : uint8_t { Open, Personal, Unsupported };
enum Page { Home, Networks, Password, Joining, JoinError, ForgetConfirm };
enum Request { None, Scan, Join, Reconnect, Disconnect, Forget, CancelJoin, CancelScan };

// One versioned NVS blob, so SSID and password cannot come from different writes.
struct Credentials {
  uint8_t version=1;
  char ssid[33]={},password[65]={};
  uint8_t security=Personal;
  bool valid() const {
    if(version!=1 || !memchr(ssid,0,sizeof(ssid)) || !ssid[0] ||
       !memchr(password,0,sizeof(password)) || security>Personal)return false;
    size_t n=strlen(password);
    if(security==Open)return n==0;
    if(n<8 || n>64)return false;
    for(size_t i=0;i<n;i++){
      unsigned char c=password[i];
      if(c<32 || c>126)return false;
      if(n==64 && !((c>='0' && c<='9') || (c>='a' && c<='f') || (c>='A' && c<='F')))return false;
    }
    return true;
  }
};
static_assert(sizeof(Credentials)==100,"Credential layout must remain stable");
template<size_t N> inline void copy(char (&out)[N],const char* text){
  size_t n=std::min(N-1,strlen(text));memcpy(out,text,n);out[n]=0;
}
// Clear temporary secrets rather than retaining them in abandoned input screens.
inline void wipe(Credentials& c){volatile uint8_t* p=reinterpret_cast<volatile uint8_t*>(&c);for(size_t i=0;i<sizeof(c);i++)p[i]=0;}
struct Network {char ssid[33]={};int rssi=-100;Security security=Personal;};
struct Model {
  static constexpr int maxNetworks=16;
  Network networks[maxNetworks];int count=0,row=0,homeRow=0,bank=0,key=0,confirmRow=0;
  Page page=Home;Request request=None;
  bool scanning=false,connected=false,connecting=false,hasSaved=false,exit=false;
  char savedSSID[33]={},activeSSID[33]={},ip[16]={};int rssi=0;
  const char* notice="";
  Credentials candidate;
  const char* characters() const {
    static const char* groups[]={"abcdefghijklmnopqrstuvwxyz","ABCDEFGHIJKLMNOPQRSTUVWXYZ","0123456789","!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~"};
    return groups[bank];
  }
  const char* bankName() const {static const char* names[]={"abc","ABC","123","#+="};return names[bank];}
  const char* nextBankName() const {static const char* names[]={"ABC","123","#+=","abc"};return names[bank];}
  int characterCount() const {return int(strlen(characters()));}
  int keyCount() const {return characterCount()+3;} // Space, delete, back.
  void open(){page=Home;homeRow=0;exit=false;notice="";wipe(candidate);}
  void addNetwork(const char* ssid,int signal,Security security){
    if(!ssid[0] || strlen(ssid)>32)return;
    int index=count;
    for(int i=0;i<count;i++)if(!strcmp(networks[i].ssid,ssid) && networks[i].security==security){index=i;break;}
    if(index<count){if(signal<=networks[index].rssi)return;}
    else if(count<maxNetworks)++count;
    else{if(signal<=networks[count-1].rssi)return;index=count-1;}
    copy(networks[index].ssid,ssid);networks[index].rssi=signal;networks[index].security=security;
    std::sort(networks,networks+count,[](const Network& a,const Network& b){return a.rssi>b.rssi;});
  }
  void startScan(){request=Scan;page=Networks;scanning=true;count=row=0;notice="";wipe(candidate);}
  void browse(int delta){
    notice="";
    if(page==Home)homeRow=std::max(0,std::min(3,homeRow+delta));
    else if(page==Networks && !scanning)row=std::max(0,std::min(count,row+delta)); // Last item is scan again.
    else if(page==Password)key=((key+delta)%keyCount()+keyCount())%keyCount();
    else if(page==ForgetConfirm)confirmRow=std::max(0,std::min(1,confirmRow+delta));
  }
  void submit(){
    if(!candidate.valid()){notice="Invalid password";return;}
    request=Join;page=Joining;notice="";
  }
  void click(){
    if(page==Home){
      if(homeRow==0)startScan();
      else if(homeRow==1){
        if(connected || connecting)request=Disconnect;
        else if(hasSaved){request=Reconnect;page=Joining;}
        else notice="Find a network first";
      }else if(homeRow==2){
        if(hasSaved){page=ForgetConfirm;confirmRow=0;notice="";}
        else notice="No saved network";
      }else exit=true;
    }else if(page==Networks && !scanning){
      if(row==count){startScan();return;}
      auto& n=networks[row];
      if(n.security==Unsupported){notice="Unsupported Wi-Fi";return;}
      candidate=Credentials{};copy(candidate.ssid,n.ssid);candidate.security=n.security;
      bank=key=0;notice="";
      if(n.security==Open)submit();else page=Password;
    }else if(page==Password){
      int n=characterCount();size_t length=strlen(candidate.password);
      if(key==n+2){back();return;}
      if(key==n+1){if(length)candidate.password[length-1]=0;notice="";return;}
      if(length>=64){notice="Password full";return;}
      candidate.password[length]=key==n?' ':characters()[key];candidate.password[length+1]=0;notice="";
    }else if(page==JoinError){
      if(candidate.security==Open)submit();else{page=Password;notice="";}
    }else if(page==ForgetConfirm){
      if(confirmRow==1)request=Forget;
      page=Home;
    }
  }
  void play(){if(page==Password || page==JoinError)submit();}
  void record(){if(page==Password){bank=(bank+1)%4;key=0;notice="";}else back();}
  void back(){
    if(page==Joining){request=CancelJoin;wipe(candidate);page=Home;}
    else if(page==Networks){if(scanning)request=CancelScan;page=Home;}
    else if(page==Password || page==JoinError){wipe(candidate);page=Networks;notice="";}
    else if(page==ForgetConfirm)page=Home;
    else exit=true;
  }
};

// Overlay only. Keep the normal menu closed so automatic retries continue.
struct NetworkPrompt {
  bool visible=false, dismissed=false, offline=false;
  uint32_t since=0;
  bool update(const Model& wifi,uint32_t now,bool linked,bool idle) {
    if (!linked || wifi.connected) { *this={}; return false; }
    if (!offline) { offline=true; since=now; }
    if (visible || dismissed || !idle || (wifi.hasSaved && now-since<120000)) return false;
    visible=true;
    return true;
  }
  bool control(Model& wifi,char input) {
    visible=false;
    dismissed=true;
    if (input!='k') return false;
    wifi.open();
    wifi.startScan();
    return true;
  }
};
}
