#include "../../ReadOnlyBlocks.h"
#include "../../Experience.h"
#include <cassert>
#include <vector>
#include <iostream>
int main(){
 std::vector<uint8_t> card(512*4);for(size_t i=0;i<card.size();i++)card[i]=(i*17+i/512)%251;
 int reads=0;auto read=[&](uint8_t* b,uint32_t sector){++reads;if(sector>=4)return false;memcpy(b,card.data()+sector*512,512);return true;};
 uint8_t out[1200];
 for(uint32_t offset:{0u,1u,511u,512u,700u}){
  assert(am1usb::readBlocks(4,0,offset,out,1200,read)==1200);assert(!memcmp(out,card.data()+offset,1200));
 }
 reads=0;assert(am1usb::readBlocks(4,3,500,out,20,read)==-1 && reads==0);
 assert(am1usb::readBlocks(4,UINT32_MAX,UINT32_MAX,out,1,read)==-1 && reads==0);
 assert(am1usb::readBlocks(4,0,0,out,UINT32_MAX,read)==-1 && reads==0);
 assert(am1usb::readBlocks(4,0,0,out,10,[](uint8_t*,uint32_t){return false;})==-1);
 assert(am1usb::readBlocks(4,4,0,out,0,read)==0);
 am1::Experience d;d.view=am1::SettingsMenu;d.settingsItem=2;d.click(1);assert(d.view==am1::DiskMenu);
 d.click(2);assert(d.usbRequested);d.view=am1::USBExport;d.sleep();assert(d.awake);d.record(3);d.browse(1,4);d.click(5);assert(d.view==am1::USBExport && !d.recording());
 d.view=am1::DiskMenu;d.record(6);assert(d.view==am1::SettingsMenu);
 std::cout<<"USB sector offsets/bounds/read failures and Disk mode navigation passed\n";
}
