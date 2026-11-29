#pragma once
#include <Preferences.h>
#include <cstring>
inline bool validUUID(const char* id){
  if(strlen(id)!=36)return false;
  for(int i=0;i<36;i++){
    if(i==8 || i==13 || i==18 || i==23){if(id[i]!='-')return false;}
    else if(!strchr("0123456789abcdef",id[i]))return false;
  }
  return id[14]=='4' && strchr("89ab",id[19]);
}
class DeviceIdentity {
public:
  char uuid[37]={};bool ready=false;
  bool begin(const char* provisioned){
    if(!validUUID(provisioned))return false;
    Preferences preferences;if(!preferences.begin("am1-relay",false))return false;
    String saved=preferences.getString("uuid","");
    if(saved.length()==0){
      if(preferences.putString("uuid",provisioned)!=36){preferences.end();return false;}
      saved=preferences.getString("uuid","");
    }
    preferences.end();
    // Refuse to silently change a previously provisioned box's identity.
    if(saved!=provisioned)return false;
    memcpy(uuid,provisioned,37);ready=true;return true;
  }
};
