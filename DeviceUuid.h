#pragma once
#include <cstring>

inline bool canonicalUuid(const char* id){
  if(strlen(id)!=36)return false;
  for(int i=0;i<36;i++){
    if(i==8 || i==13 || i==18 || i==23){if(id[i]!='-')return false;}
    else if(!strchr("0123456789abcdef",id[i]))return false;
  }
  return true;
}

inline bool validUUID(const char* id){
  return canonicalUuid(id) && id[14]=='4' && strchr("89ab",id[19]);
}
