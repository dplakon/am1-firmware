#include "../../ContactSettingsUI.h"
#include "../../DisplayCanvas.h"
#include <cassert>
#include <iostream>
#include <vector>

int main(){
  am1::Experience device;
  for(int id:{100,101,102}){
    am1::Message m={id,0,30000,false,true,0,id==102};
    assert(device.append(m));
  }
  auto frame=device;frame.freeze();
  assert(frame.current()->id==100);
  device.play(1);device.audioProgress(16000,16001);device.play(16002);
  frame=device;frame.freeze();
  assert(device.playback==am1::Paused && frame.current()->id==100 && frame.current()->listened);
  device.stop();assert(device.current()->id==101);
  device.view=am1::ContactSettings;
  device.contactCount=2;
  device.names[0]="Alex";device.names[1]="Cecilia";
  DisplayCanvas band; GFXcanvas16 full(320,240);
  std::vector<uint16_t> pixels(320*240);
  for(int row=0;row<=device.contactCount;++row){
    device.listRow=row;
    ContactSettingsUI frame(full),stripe(band);
    frame.capture(device);stripe.capture(device);
    frame.draw(0,240,true);
    for(int y=0;y<240;y+=8){
      band.beginBand(y); stripe.draw(y,y+8,true);
      std::copy(band.getBuffer(),band.getBuffer()+2560,pixels.begin()+320*y);
    }
    assert(!memcmp(pixels.data(),full.getBuffer(),pixels.size()*2));
  }
  std::cout<<"Active and archived conversations, Back row and band rendering passed\n";
}
