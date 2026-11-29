#pragma once
#include <stdint.h>
struct USBMSC {
 inline static bool present=false,writable=true;
 inline static int32_t (*reader)(uint32_t,uint32_t,void*,uint32_t)=nullptr;
 inline static int32_t (*writer)(uint32_t,uint32_t,uint8_t*,uint32_t)=nullptr;
 inline static bool (*startStop)(uint8_t,bool,bool)=nullptr;
 bool begin(uint32_t count,uint16_t size){return count && size && reader && writer;}
 void vendorID(const char*){} void productID(const char*){} void productRevision(const char*){}
 void onRead(decltype(reader) cb){reader=cb;} void onWrite(decltype(writer) cb){writer=cb;}
 void onStartStop(decltype(startStop) cb){startStop=cb;}
 void isWritable(bool value){writable=value;} void mediaPresent(bool value){present=value;}
};
