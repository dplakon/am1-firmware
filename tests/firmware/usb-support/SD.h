#pragma once
#include <stdint.h>
#include <cstring>
#include <mutex>
#include <condition_variable>
struct FakeSD {
 bool fail=false,hold=false,entered=false;std::mutex mutex;std::condition_variable condition;
 unsigned size=512,count=8,reads=0;
 unsigned sectorSize(){return size;} unsigned numSectors(){return count;}
 bool readRAW(uint8_t* buffer,uint32_t sector){
  std::unique_lock<std::mutex> lock(mutex);++reads;entered=true;condition.notify_all();
  condition.wait(lock,[&]{return !hold;});
  if(fail)return false;memset(buffer,sector,512);return true;
 }
};
inline FakeSD SD;
