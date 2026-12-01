#include "../../ContactManager.h"
#include "../../ContactProtocol.h"
#include <cassert>
#include <chrono>
#include <thread>
#include <iostream>
int main(int argc,char** argv){
 assert(argc==3);std::string token,command;std::getline(std::cin,token);std::getline(std::cin,command);
 ContactHTTP http;auto start=std::chrono::steady_clock::now();auto now=[&](){return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count());};
 if(command=="MANAGER"){
  SD.mkdir("/am1-net");ContactManager manager;am1::Experience d;assert(manager.book.begin(argv[1],"",""));manager.book.attach(d);manager.configure("localhost",token.c_str(),argv[1]);manager.model.open();
  manager.service(now(),d,true,true);assert(manager.busy()); // Background GET.
  manager.input('k',0,now(),d);manager.input('k',0,now(),d); // Show code preempts it.
  while(manager.busy()){assert(now()<40000);manager.service(now(),d,true,true);std::this_thread::sleep_for(std::chrono::milliseconds(1));}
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
