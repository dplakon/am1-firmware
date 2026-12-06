#include "../../ContactManager.h"
#include "../../ContactProtocol.h"
#include "../../FirstRun.h"
#include <cassert>
#include <chrono>
#include <thread>
#include <iostream>
int main(int argc,char** argv){
 assert(argc==3);std::string token,command;std::getline(std::cin,token);std::getline(std::cin,command);
 ContactHTTP http;auto start=std::chrono::steady_clock::now();auto now=[&](){return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count());};
 if(command=="FIRST_RUN"){
  DeviceIdentity id;assert(id.begin("001122334455"));am1wifi::Model editor;FirstRun setup(id,http,editor);setup.begin();
  strcpy(editor.candidate.password,"New box");setup.input('p',0);assert(id.ready && !id.registered);std::string uuid=id.uuid,secret=id.token;
  setup.service("localhost",now(),false,true);assert(!setup.busy());
  setup.service("localhost",now(),true,true);assert(setup.busy());setup.service("localhost",now(),false,true);assert(!setup.busy());
  setup.row=1;setup.input('k',0);
  while(setup.active()){assert(now()<40000);setup.service("localhost",now(),true,true);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
  DeviceIdentity reboot;assert(reboot.begin("001122334455") && reboot.registered && uuid==reboot.uuid && secret==reboot.token);
  assert(http.begin("localhost",id.token,id.uuid,"",now()));while(http.busy()){assert(now()<40000);http.service(now());std::this_thread::sleep_for(std::chrono::milliseconds(1));}assert(http.ok());
  std::cout<<"First-run registration, Wi-Fi interruption, durable identity and authenticated contacts passed\n";return 0;
 }
 if(command=="MANAGER"){
  SD.mkdir("/am1-net");ContactManager manager;am1::Experience d;assert(manager.book.begin(argv[1],"",""));manager.book.attach(d);manager.configure("localhost",token.c_str(),argv[1]);manager.model.open();
  manager.service(now(),d,true,true,false);assert(!manager.busy()); // Active navigation defers passive GET.
  manager.service(now(),d,true,true);assert(manager.busy()); // Background GET.
  manager.service(now(),d,true,true,false);assert(!manager.busy()); // A turn cancels passive TLS work.
  manager.forceSync();manager.service(now(),d,true,true);assert(manager.busy());
  manager.input('k',0,now(),d);manager.input('k',0,now(),d); // Show code preempts it.
  while(manager.busy()){assert(now()<40000);manager.service(now(),d,true,true,false);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
  assert(manager.model.page==am1contacts::ShowCode && manager.model.expires>now());
  manager.forceSync();manager.service(now(),d,true,true);assert(manager.busy());manager.service(now(),d,false,true);assert(!manager.busy()); // Wi-Fi can reconnect.
  std::cout<<"Manager preemption and offline cancellation passed\n";return 0;
 }
 assert(http.begin("localhost",token.c_str(),argv[1],command.c_str(),0));while(http.busy()){assert(now()<40000);http.service(now());std::this_thread::sleep_for(std::chrono::milliseconds(1));}
 if(http.status!=atoi(argv[2])){std::cerr<<http.status<<" "<<http.response();return 1;}
 std::cout<<http.response();
 if(command.empty() && http.ok()){
  am1contacts::Snapshot snapshot;assert(am1contacts::parse(http.response(),snapshot));assert(!strcmp(snapshot.self,argv[1]));
  SD.mkdir("/am1-net");ContactBook book;assert(book.begin(argv[1],"",""));assert(am1contacts::apply(snapshot,book));
  ContactBook reboot;assert(reboot.begin(argv[1],"",""));assert(reboot.count==snapshot.count);
 }
}
