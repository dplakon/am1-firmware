#pragma once
#include <Preferences.h>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <esp_system.h>
inline bool validUUID(const char* id){
  if(strlen(id)!=36)return false;
  for(int i=0;i<36;i++){
    if(i==8 || i==13 || i==18 || i==23){if(id[i]!='-')return false;}
    else if(!strchr("0123456789abcdef",id[i]))return false;
  }
  return id[14]=='4' && strchr("89ab",id[19]);
}
// Device-specific state is written atomically as one NVS value. Firmware carries
// only the relay hostname. Never regenerate a malformed/foreign stored identity.
class DeviceIdentity {
 char hardware[13]={};
 static bool hex(const char* s,size_t n){if(strlen(s)!=n)return false;for(size_t i=0;i<n;i++)if(!strchr("0123456789abcdef",s[i]))return false;return true;}
 bool save(bool confirmed){
  char value[220],encoded[49];const char* digits="0123456789abcdef";size_t len=strlen(name);
  for(size_t i=0;i<len;i++){encoded[2*i]=digits[uint8_t(name[i])>>4];encoded[2*i+1]=digits[uint8_t(name[i])&15];}encoded[2*len]=0;
  snprintf(value,sizeof(value),"AM1ID02 %s %s %s %d %s",hardware,uuid,token,int(confirmed),encoded);
  Preferences prefs;if(!prefs.begin("am1-relay",false)){error="Identity save failed";return false;}
  bool ok=prefs.putString("identity2",value)==strlen(value) && prefs.getString("identity2","")==value;prefs.end();
  if(!ok){error="Identity save failed";return false;}registered=confirmed;error="";return true;
 }
public:
 char uuid[37]={},token[65]={},name[25]={},legacyUUID[37]={};bool ready=false,registered=false,needsName=false;const char* error="";
 bool begin(const char* hardwareID){
  ready=registered=needsName=false;error="";
  if(!hex(hardwareID,12)){error="Hardware ID missing";return false;}strcpy(hardware,hardwareID);
  Preferences prefs;if(!prefs.begin("am1-relay",false)){error="Identity unavailable";return false;}
  String saved=prefs.getString("identity2","");String legacy=prefs.getString("uuid","");prefs.end();
  if(validUUID(legacy.c_str()))snprintf(legacyUUID,sizeof(legacyUUID),"%s",legacy.c_str());
  if(saved.length()==0){needsName=true;return true;}
  char hw[13],hexName[49],extra;int confirmed;
  if(sscanf(saved.c_str(),"AM1ID02 %12s %36s %64s %d %48s %c",hw,uuid,token,&confirmed,hexName,&extra)!=5 || strcmp(hw,hardware) || !validUUID(uuid) || !hex(token,64) || confirmed<0 || confirmed>1 || !strlen(hexName) || strlen(hexName)%2 || !hex(hexName,strlen(hexName))){error="Identity damaged";return false;}
  size_t n=strlen(hexName)/2;for(size_t i=0;i<n;i++){char pair[3]={hexName[i*2],hexName[i*2+1],0};unsigned c=strtoul(pair,nullptr,16);if(c<32 || c>126){error="Identity damaged";return false;}name[i]=char(c);}name[n]=0;
  if(strspn(name," ")==strlen(name)){error="Identity damaged";return false;}
  ready=true;registered=confirmed;return true;
 }
 bool create(const char* value){
  if(!needsName || !value[0] || strlen(value)>24 || strspn(value," ")==strlen(value))return false;
  for(const char* c=value;*c;c++)if(uint8_t(*c)<32 || uint8_t(*c)>126)return false;
  uint8_t bytes[48];esp_fill_random(bytes,sizeof(bytes));bytes[6]=(bytes[6]&15)|64;bytes[8]=(bytes[8]&63)|128;
  const char* digits="0123456789abcdef";int at=0;
  for(int i=0;i<16;i++){if(i==4 || i==6 || i==8 || i==10)uuid[at++]='-';uuid[at++]=digits[bytes[i]>>4];uuid[at++]=digits[bytes[i]&15];}uuid[at]=0;
  for(int i=0;i<32;i++){token[i*2]=digits[bytes[i+16]>>4];token[i*2+1]=digits[bytes[i+16]&15];}token[64]=0;memset(bytes,0,sizeof(bytes));snprintf(name,sizeof(name),"%s",value);
  if(!save(false))return false;ready=true;needsName=false;return true;
 }
 bool confirm(){return ready && save(true);}
};
