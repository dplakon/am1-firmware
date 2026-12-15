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
  inline static bool corruptBlobReadBack=false;
  size_t getBytesLength(const char* key) { return isKey(key) ? current->at(key).size() : 0; }
  size_t getBytes(const char* key,void* destination,size_t capacity) {
    const auto size=getBytesLength(key);
    if (!size || !readBackOK || size>capacity) return 0;
    memcpy(destination,current->at(key).data(),size);
    if (corruptBlobReadBack) static_cast<unsigned char*>(destination)[0]^=1;
    return size;
  }
  size_t putBytes(const char* key,const void* bytes,size_t size) {
    if (!current || !writeOK) return 0;
    (*current)[key].assign(static_cast<const char*>(bytes),size);
    return size;
  }
  bool clear() {
    if (!current || !writeOK || !removeOK) return false;
    current->clear();
    return true;
  }
  void end() { current=nullptr; }
};
