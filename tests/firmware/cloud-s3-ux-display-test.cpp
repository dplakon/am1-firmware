#include "../../DisplayCanvas.h"
#include "../../ContactsUI.h"
#include "../../WiFiUI.h"
#include <cassert>
#include <iostream>
#include <vector>
#include <fstream>
DisplayCanvas bands;
GFXcanvas16 full(320,240);
std::vector<uint16_t> output(320*240);
template<class Draw> void compare(Draw draw){
  draw(full);
  for(int y=0;y<240;y+=DisplayCanvas::bandRows){bands.beginBand(y);draw(bands);std::copy(bands.getBuffer(),bands.getBuffer()+320*DisplayCanvas::bandRows,output.begin()+320*y);}
  assert(!memcmp(output.data(),full.getBuffer(),output.size()*2));
}
int main(int argc,char** argv){
  assert(sizeof(bands)<6000 && bands.width()==320 && bands.height()==240);
  compare([](Adafruit_GFX& c){c.fillScreen(1);c.fillRect(-10,-10,40,90,2);c.fillRect(310,235,30,30,3);c.fillTriangle(-10,2,199,240,400,130,4);c.drawCircle(170,40,30,5);});
  am1::Experience d;d.reset(3,am1::Ready,0);
  auto contacts=[&](Adafruit_GFX& c){ContactsUI ui(c);ui.draw(d,100,true,true,"Wi-Fi connected");};
  compare(contacts);
  if(argc>1){std::ofstream f(argv[1],std::ios::binary);f<<"P6\n320 240\n255\n";for(auto p:output){char rgb[]={char(((p>>11)&31)*255/31),char(((p>>5)&63)*255/63),char((p&31)*255/31)};f.write(rgb,3);}}
  for(int contact=0;contact<=1;contact++){d.selectedContact=contact;compare(contacts);}
  d.selectedContact=0;d.record(0);d.micLevel=67;d.recordedMs=12345;compare(contacts);d.micClipped=true;d.saving=true;compare(contacts);
  assert(d.finishRecording(12345,"/am1-v2/rec-00000100.wav",13000));compare(contacts);
  d.sending=true;d.sendPercent=63;d.sendPhase="Uploading";compare(contacts);d.sending=false;
  for(auto v:{am1::History,am1::SettingsMenu,am1::VolumeEdit,am1::DeleteConfirm,am1::ClearConfirm,am1::DiskMenu,am1::USBExport}){d.view=v;compare(contacts);}
  d.drafts[0]=am1::Draft{};
  for(int i=0;i<24;i++){am1::Message v;v.id=i;v.duration=20000;v.outgoing=i%2;d.append(v);}
  d.view=am1::Contacts;compare(contacts);
  d.view=am1::History;for(int i=0;i<24;i++){d.historyRow=i;compare(contacts);}
  d.view=am1::SettingsMenu;for(int i=0;i<4;i++){d.settingsItem=i;compare(contacts);}
  d.sleep();compare(contacts);
  am1wifi::Model m;
  auto wifi=[&](Adafruit_GFX& c){WiFiUI ui(c);ui.draw(m,650);};
  for(auto page:{am1wifi::Home,am1wifi::Networks,am1wifi::Password,am1wifi::Joining,am1wifi::JoinError,am1wifi::ForgetConfirm}){m.page=page;compare(wifi);}
  m.page=am1wifi::Networks;m.scanning=true;compare(wifi);
  m.scanning=false;m.addNetwork("A very long 32 character network",-40,am1wifi::Personal);compare(wifi);m.row=m.count;compare(wifi);
  m.page=am1wifi::Password;for(int bank=0;bank<4;bank++){m.bank=bank;for(int key=0;key<m.keyCount();key++){m.key=key;compare(wifi);}}
  std::cout<<"8-row renderer matches full RGB565 framebuffer pixel-for-pixel across contacts, history, recording/draft/settings and Wi-Fi screens; buffer under 6 KiB\n";
}
