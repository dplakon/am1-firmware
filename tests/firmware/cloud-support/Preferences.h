#pragma once
#include <map>
#include <string>
#include <cstring>
using String=std::string;
class Preferences {
  using Records=std::map<std::string,std::string>;
  Records* current=nullptr;
public:
  inline static std::map<std::string,Records> namespaces;
  // Existing identity tests seed the relay namespace directly.
  inline static Records& values=namespaces["am1-relay"];
  inline static bool beginOK=true,writeOK=true,readBackOK=true,removeOK=true;
  bool begin(const char* space,bool) { current=beginOK ? &namespaces[space] : nullptr; return beginOK; }
  bool isKey(const char* key) { return current && current->count(key); }
  bool remove(const char* key) { return current && writeOK && removeOK && current->erase(key); }
  String getString(const char* key,const char* fallback) { return isKey(key) ? current->at(key) : fallback; }
  size_t getString(const char* key,char* dest,size_t cap) {
    if (!readBackOK || !isKey(key)) return 0;
    const auto& value=current->at(key);
    if (value.size()+1>cap) return 0;
    memcpy(dest,value.c_str(),value.size()+1);
    return value.size()+1; // Arduino ESP32 returns the length including NUL.
  }
  size_t putString(const char* key,const char* value) {
    if (!current || !writeOK) return 0;
    (*current)[key]=value;
    return strlen(value);
  }
  void end() { current=nullptr; }
};
