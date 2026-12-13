#include "../../ContactSettingsUI.h"
#include "../../DisplayCanvas.h"
#include <cassert>
#include <iostream>
#include <vector>

int main(){
  ContactBook book;
  book.count=2;
  strcpy(book.items[0].name,"Alex"); book.items[0].active=true;
  strcpy(book.items[1].name,"Cecilia");
  DisplayCanvas band; GFXcanvas16 full(320,240);
  std::vector<uint16_t> pixels(320*240);
  for(int row=0;row<=book.count;++row){
    ContactSettingsUI(full).draw(row,book,0,240,true);
    for(int y=0;y<240;y+=8){
      band.beginBand(y); ContactSettingsUI(band).draw(row,book,y,y+8,true);
      std::copy(band.getBuffer(),band.getBuffer()+2560,pixels.begin()+320*y);
    }
    assert(!memcmp(pixels.data(),full.getBuffer(),pixels.size()*2));
  }
  std::cout<<"Active and archived conversations, Back row and band rendering passed\n";
}
