#pragma once
#include <map>
#include <string>
#include <cstring>
using String=std::string;
class Preferences {
public:
 inline static std::map<std::string,std::string> values;
 inline static bool beginOK=true,writeOK=true;
 bool begin(const char*,bool){return beginOK;}
 String getString(const char* key,const char* fallback){return values.count(key)?values[key]:fallback;}
 size_t putString(const char* key,const char* value){if(!writeOK)return 0;values[key]=value;return strlen(value);}
 void end(){}
};
