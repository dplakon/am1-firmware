#pragma once
#include <atomic>
#include <USB.h>
#include <USBMSC.h>
#include <SD.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "ReadOnlyBlocks.h"
#if ARDUINO_USB_MODE || ARDUINO_USB_MSC_ON_BOOT
#error "Use USB-OTG (TinyUSB), with USB Firmware MSC On Boot disabled."
#endif
// Construct before USB.begin() so the MSC interface joins the CDC descriptor.
// Normal firmware never accesses SD or the shared TFT SPI bus while exported.
class USBDrive {
 USBMSC msc;
 SemaphoreHandle_t mutex=nullptr;
 uint32_t sectors=0;
 std::atomic<bool> active{false};
 inline static USBDrive* instance=nullptr;
 static int32_t read(uint32_t lba,uint32_t offset,void* data,uint32_t length){
  auto* self=instance;if(!self || !self->mutex)return -1;
  if(xSemaphoreTake(self->mutex,pdMS_TO_TICKS(2000))!=pdTRUE)return -1;
  int32_t result=self->active?am1usb::readBlocks(self->sectors,lba,offset,data,length,
   [](uint8_t* b,uint32_t sector){return SD.readRAW(b,sector);}):-1;
  xSemaphoreGive(self->mutex);return result;
 }
 static int32_t rejectWrite(uint32_t,uint32_t,uint8_t*,uint32_t){return -1;}
 static bool startStop(uint8_t,bool start,bool loadEject){
  if(instance && loadEject && !start)instance->unmount();
  return true;
 }
public:
 USBDrive(){instance=this;}
 bool begin(){
  mutex=xSemaphoreCreateMutex();if(!mutex)return false;
  msc.vendorID("AM-1");msc.productID("SD Read Only");msc.productRevision("1.0");
  msc.onRead(read);msc.onWrite(rejectWrite);msc.onStartStop(startStop);
  msc.isWritable(false);msc.mediaPresent(false);
  return USB.begin();
 }
 bool mounted() const { return active.load(); }
 bool mount(){
  if(!mutex || SD.sectorSize()!=512 || !SD.numSectors() || uint64_t(SD.numSectors())>UINT32_MAX)return false;
  sectors=uint32_t(SD.numSectors());
  if(!msc.begin(sectors,512))return false;
  xSemaphoreTake(mutex,portMAX_DELAY);active=true;msc.isWritable(false);msc.mediaPresent(true);xSemaphoreGive(mutex);
  return true;
 }
 // Wait for any in-flight read before permitting TFT/filesystem access again.
 void unmount(){
  if(!mutex)return;
  xSemaphoreTake(mutex,portMAX_DELAY);msc.mediaPresent(false);active=false;xSemaphoreGive(mutex);
 }
};
