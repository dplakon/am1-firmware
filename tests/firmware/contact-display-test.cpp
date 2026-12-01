#include "../../ContactSettingsUI.h"
#include "../../DisplayCanvas.h"
#include <cassert>
#include <iostream>
#include <fstream>
#include <vector>
int main(int argc,char** argv){
 ContactManager manager;am1::Experience d;SD.mkdir("/am1-net");
 assert(manager.book.begin("11111111-1111-4111-8111-111111111111","22222222-2222-4222-8222-222222222222","Cecilia"));manager.book.attach(d);
 auto& m=manager.model;m.open();d.view=am1::ContactSettings;
 manager.input('k',0,0,d);assert(m.page==am1contacts::Add);manager.input('b',1,1,d);manager.input('k',0,2,d);assert(m.page==am1contacts::EnterCode);
 for(int i=0;i<6;i++){manager.input('b',i+1,3,d);manager.input('k',0,4,d);}assert(!strcmp(m.code,"123456") && m.busy);
 manager.suspend();m.open();m.row=2;manager.input('k',0,5,d);manager.input('k',0,6,d);assert(m.page==am1contacts::Detail);
 m.row=2;manager.input('k',0,7,d);assert(m.page==am1contacts::RemoveConfirm && m.row==0);
 manager.input('k',0,8,d);assert(manager.book.items[0].active);m.row=2;manager.input('k',0,9,d);manager.input('b',1,10,d);manager.input('k',0,11,d);assert(!manager.book.items[0].active && manager.book.items[0].removePending);
 // Pending requests are copied when opened, so later polling cannot retarget Accept.
 m.page=am1contacts::Requests;m.row=0;m.pending=1;strcpy(m.requests[0].id,"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");strcpy(m.requests[0].name,"Grandma");m.requests[0].incoming=true;manager.input('k',0,12,d);m.requests[0].id[0]='b';assert(m.selected.id[0]=='a');
 DisplayCanvas band;GFXcanvas16 full(320,240);std::vector<uint16_t> pixels(320*240);
 m.busy=false;m.notice="";strcpy(m.code,"123456");m.expires=601000;strcpy(m.targetName,"Grandma June");m.slot=0;
 const am1contacts::Page pages[]={am1contacts::Home,am1contacts::Add,am1contacts::ShowCode,am1contacts::EnterCode,am1contacts::ConfirmTarget,am1contacts::Requests,am1contacts::RequestDetail,am1contacts::Manage,am1contacts::Detail,am1contacts::RemoveConfirm,am1contacts::MyBox,am1contacts::Rename};
 for(int i=0;i<12;i++){
  m.page=pages[i];m.row=0;ContactSettingsUI f(full);f.draw(m,manager.book,1000);
  for(int y=0;y<240;y+=8){band.beginBand(y);ContactSettingsUI b(band);b.draw(m,manager.book,1000,y,y+8);std::copy(band.getBuffer(),band.getBuffer()+2560,pixels.begin()+320*y);}
  assert(!memcmp(pixels.data(),full.getBuffer(),pixels.size()*2));
  if(argc>1){std::ofstream out(std::string(argv[1])+"/"+std::to_string(i)+".ppm",std::ios::binary);out<<"P6\n320 240\n255\n";for(auto p:pixels){char rgb[]={char(((p>>11)&31)*255/31),char(((p>>5)&63)*255/63),char((p&31)*255/31)};out.write(rgb,3);}}
 }
 std::cout<<"Contact controls, six-digit entry, removal confirmation and twelve screen renders passed\n";
}
