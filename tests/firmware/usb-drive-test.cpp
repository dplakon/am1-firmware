#include "../../USBDrive.h"
#include <cassert>
#include <thread>
#include <atomic>
#include <iostream>
int main(){
 USBDrive drive;assert(drive.begin());uint8_t data[800];assert(!drive.mounted() && !USBMSC::present && !USBMSC::writable);
 assert(USBMSC::reader(0,0,data,512)==-1 && SD.reads==0);
 assert(drive.mount() && drive.mounted() && USBMSC::present && !USBMSC::writable);
 assert(USBMSC::reader(0,500,data,800)==800 && data[0]==0 && data[12]==1 && data[524]==2);
 unsigned reads=SD.reads;assert(USBMSC::writer(0,0,data,512)==-1 && SD.reads==reads);
 SD.fail=true;assert(USBMSC::reader(0,0,data,512)==-1);SD.fail=false;
 SD.hold=true;SD.entered=false;std::atomic<bool> closed{false},started{false};
 std::thread read([&]{assert(USBMSC::reader(0,0,data,512)==512);});
 {std::unique_lock<std::mutex> lock(SD.mutex);SD.condition.wait(lock,[&]{return SD.entered;});}
 std::thread close([&]{started=true;drive.unmount();closed=true;});
 while(!started)std::this_thread::yield();assert(!closed && drive.mounted());
 {std::lock_guard<std::mutex> lock(SD.mutex);SD.hold=false;}SD.condition.notify_all();
 read.join();close.join();assert(closed && !drive.mounted() && !USBMSC::present);
 assert(USBMSC::reader(0,0,data,512)==-1);
 assert(drive.mount());assert(USBMSC::startStop(0,false,true));assert(!drive.mounted() && !USBMSC::present && USBMSC::reader(0,0,data,512)==-1);
 SD.size=1024;assert(!drive.mount());SD.size=512;SD.count=0;assert(!drive.mount());
 std::cout<<"USB drive: read-only callbacks, failures, eject, and in-flight read drain passed\n";
}
