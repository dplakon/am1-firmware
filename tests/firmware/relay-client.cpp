#include "../../MessageReceiver.h"
#include <cassert>
#include <chrono>
#include <thread>
#include <iostream>
#include <fstream>
#include <iterator>
int main(int argc,char** argv){
 assert(argc==6); // mode, own UUID, peer UUID, WAV fixture, expected result
 std::string mode=argv[1],token;std::getline(std::cin,token);
 std::ifstream input(argv[4],std::ios::binary);std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(input)),{});
 Storage store;am1::Experience d;assert(store.begin(d) && d.count==0 && d.contactCount==1);
 assert(d.names[0]==std::string("Cecilia"));
 auto start=std::chrono::steady_clock::now();auto now=[&](){return uint32_t(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-start).count());};
 if(mode=="upload"){
  auto node=std::make_shared<FakeFileData>();node->bytes=bytes;const char* path="/am1-net/rec-00000100.wav";SD.files[path]=node;
  d.record(0);assert(d.finishRecording((bytes.size()-44)*1000/64000,path,1));assert(store.save(d));
  MessageUploader u;assert(u.begin(d.draft()->message,"localhost",443,token.c_str(),argv[2],argv[3],0));
  while(u.busy()){assert(now()<60000);u.service(now());if(std::string(argv[5])=="cancel" && u.percent()>10)u.cancel();std::this_thread::sleep_for(std::chrono::milliseconds(1));}
  if(std::string(argv[5])=="success"){if(!u.delivered())std::cerr<<u.error()<<'\n';assert(u.delivered());assert(d.completeSend(0,100,now()));assert(store.save(d));assert(d.count==1 && d.drafts[0].state==am1::None);}
  else {assert(!u.delivered());assert(d.drafts[0].state==am1::DraftReady);}
  assert(node->bytes==bytes);
 }else{
  std::string expected=argv[5];
  if(expected=="short")writeBudget=100;
  if(expected=="index-retry")writeBudget=bytes.size();
  if(expected=="rename")SD.failRename=true;
  auto run=[&](MessageReceiver& r,uint32_t offset){
   bool active=false;auto elapsedStart=now();
   do{assert(now()-elapsedStart<60000);r.service(offset+now(),d,store,true);active|=r.busy();std::this_thread::sleep_for(std::chrono::milliseconds(1));}while(!active || r.busy());
  };
  {
   MessageReceiver r;r.configure("localhost",443,token.c_str(),argv[2]);run(r,0);
   if(expected=="success") {if(r.error()[0])std::cerr<<r.error()<<'\n';assert(!r.error()[0] && d.count==1);}
   else if(expected=="empty")assert(!r.error()[0] && d.count==0);
   else if((expected=="ack-reboot" || expected=="deleted-retry"))assert(r.error()[0] && d.count==1);
   else assert(r.error()[0] && d.count==0);
  }
  if(expected=="deleted-retry"){assert(store.eraseHistory(d,false,(*d.historyAt(0,0)).id,now()));assert(d.count==0);}
  if(expected=="index-retry" || (expected=="ack-reboot" || expected=="deleted-retry")){
   writeBudget=-1;assert(store.begin(d));
   MessageReceiver r;r.configure("localhost",443,token.c_str(),argv[2]);run(r,40000);
   if(r.error()[0])std::cerr<<r.error()<<'\n';assert(!r.error()[0] && d.count==(expected=="deleted-retry"?0:1));
  }
  if(expected=="success" || expected=="index-retry" || expected=="ack-reboot"){
   assert(!(*d.historyAt(0,0)).outgoing && (*d.historyAt(0,0)).contact==0 && am1receive::validPath((*d.historyAt(0,0)).path));
   assert(SD.files[(*d.historyAt(0,0)).path]->bytes==bytes);Storage reboot;am1::Experience restored;assert(reboot.begin(restored) && restored.count==1);
   d.play(now());assert(d.playback==am1::Playing);
  }
  for(const auto& file:SD.files)assert(file.first.find(".part")==std::string::npos);
 }
 std::cout<<"Actual cloud firmware "<<mode<<" test passed: "<<argv[5]<<'\n';
}
