#include "../../FirstRunUI.h"
#include "../../ContactBook.h"
#include "../../DisplayCanvas.h"
#include <cassert>
#include <iostream>
#include <fstream>
#include <vector>
int main(int argc,char** argv){
 Preferences::values.clear();DeviceIdentity id;assert(id.begin("001122334455") && id.needsName);
 ContactHTTP http;am1wifi::Model editor;FirstRun setup(id,http,editor);setup.begin();
 setup.input('p',0);assert(id.needsName && !id.ready);
 strcpy(editor.candidate.password,"Parents");Preferences::writeOK=false;setup.input('p',0);assert(!id.ready);Preferences::writeOK=true;
 setup.input('p',0);assert(id.ready && !id.registered);std::string uuid=id.uuid,token=id.token;
 DeviceIdentity reboot;assert(reboot.begin("001122334455") && !reboot.needsName && !reboot.registered && uuid==reboot.uuid && token==reboot.token);
 DeviceIdentity cloned;assert(!cloned.begin("aabbccddeeff") && !cloned.needsName);
 auto first=Preferences::values;Preferences::values.clear();DeviceIdentity second;assert(second.begin("aabbccddeeff") && second.create("Cecilia"));assert(uuid!=second.uuid && token!=second.token);
 Preferences::values=first;Preferences::values["identity2"]="broken";DeviceIdentity bad;assert(!bad.begin("001122334455") && !bad.needsName);Preferences::values=first;
 // Legacy identity is not adopted; saved contact slots survive as archives.
 const char* old="11111111-1111-4111-8111-111111111111";const char* peer="22222222-2222-4222-8222-222222222222";
 Preferences::values.clear();Preferences::values["uuid"]=old;DeviceIdentity migrated;assert(migrated.begin("001122334455") && migrated.needsName && migrated.create("Parents"));assert(strcmp(migrated.uuid,old));
 SD.mkdir("/am1-net");ContactBook book;assert(book.begin(old,peer,"Cecilia"));strcpy(book.items[0].alias,"Kiddo");assert(book.save());
 // Interrupt the second mirrored checkpoint, then retry under the new owner.
 writeBudget=167+50;assert(!book.beginIndependent(migrated.uuid,old,"Parents"));writeBudget=-1;
 ContactBook recovered;assert(recovered.beginIndependent(migrated.uuid,old,"Parents"));assert(recovered.count==1 && !recovered.items[0].active && !strcmp(recovered.items[0].uuid,peer) && !strcmp(recovered.label(0),"Kiddo"));
 assert(!ContactBook{}.beginIndependent(second.uuid,"","Other"));
 // Full-frame / eight-row rendering must match for all setup states.
 DisplayCanvas band;GFXcanvas16 full(320,240);FirstRunUI ui(full);std::vector<uint16_t> pixels(320*240);
 for(int phase=0;phase<3;phase++){
  auto frame=setup.frame(false);frame.phase=phase;strcpy(frame.name,"Grandma June");strcpy(frame.key,"DELETE");strcpy(frame.notice,"Enter your name");
  ui.draw(frame);for(int y=0;y<240;y+=8){band.beginBand(y);FirstRunUI b(band);b.draw(frame,y,y+8);std::copy(band.getBuffer(),band.getBuffer()+2560,pixels.begin()+320*y);}assert(!memcmp(full.getBuffer(),pixels.data(),pixels.size()*2));
  if(argc>1){std::ofstream out(std::string(argv[1])+"/setup-"+std::to_string(phase)+".ppm",std::ios::binary);out<<"P6\n320 240\n255\n";for(auto p:pixels){char rgb[]={char(((p>>11)&31)*255/31),char(((p>>5)&63)*255/63),char((p&31)*255/31)};out.write(rgb,3);}}
 }
 std::cout<<"First-run naming, unique durable credentials, failed saves, cloned/corrupt NVS, legacy archives and setup render parity passed\n";
}
