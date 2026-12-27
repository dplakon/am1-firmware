#include "../../ContactSettingsUI.h"
#include "../../DisplayCanvas.h"
#include <cassert>
#include <iostream>
#include <vector>

int main(){
  am1::Experience device;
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
