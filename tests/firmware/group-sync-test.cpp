#include <CapturedSerial.h>
#include "../../GroupProtocol.h"
#include <iostream>
#include <string>

using std::string;
using std::to_string;
constexpr const char* box="8502aae0-23d2-4578-ac28-000000000001";
string identity(int id) {
  char text[37];
  snprintf(text,sizeof(text),"55a4e073-e178-4d31-89ab-%012d",id);
  return text;
}
string row(int id,int period,int revision=1,bool muted=false,string name="Sibs") {
  return "{\"groupId\":\""+identity(id)+"\",\"membershipId\":\""+identity(period)+
         "\",\"name\":\""+name+"\",\"memberCount\":3,\"canSend\":true,\"muted\":"+
         (muted?"true":"false")+",\"muteRevision\":"+to_string(revision)+"}";
}
string page(int version,int offset,bool more,string rows) {
  return "{\"revision\":"+to_string(version)+",\"offset\":"+to_string(offset)+
         ",\"more\":"+(more?"true":"false")+",\"groups\":["+rows+"]}";
}
int main() {
  GroupBook book;
  am1::Experience device;
  device.nextId=129;
  am1group::Snapshot snapshot;
  const auto parse=[&](string json) {
    return snapshot.parse({json.data(),json.data()+json.size()},book,device,100);
  };
  assert(book.begin(box));
  string first;
  for (int i=0;i<8;++i) first+=(i?",":"")+row(i,200+i);
  assert(parse(page(1,0,true,first)));
  assert(book.count==0 && book.sync==GroupSync::Unknown);
  assert(!parse(page(2,8,false,row(8,208))));
  assert(book.count==0 && book.sync==GroupSync::Unknown);
  snapshot={};
  assert(parse(page(2,0,true,first)));
  assert(parse(page(2,8,false,row(8,208))));
  assert(book.sync==GroupSync::Synced && book.count==9 && book.find(identity(8).c_str())==8);
  assert(book.toggle(8,device));
  string key=book.get(8)->key;
  snapshot={};
  assert(parse(page(3,0,false,row(8,208,1,false,"Renamed")+","+row(4,204))));
  auto selected=*book.get(8);
  assert(selected.muted && selected.pending && selected.key==key && selected.cutoff==128);
  assert(!strcmp(selected.name,"Renamed") && !book.get(0)->active && book.get(4)->active);
  snapshot={};
  assert(!parse(page(2,0,false,row(8,208))));
  assert(book.get(8)->pending);
  snapshot={};
  assert(parse(page(4,0,false,row(8,208,2))));
  assert(!book.get(8)->pending && !book.get(8)->muted && book.get(8)->cutoff==128);
  assert(book.toggle(8,device));
  snapshot={};
  assert(parse(page(5,0,false,row(8,308))));
  assert(!book.get(8)->pending && !book.get(8)->muted && book.get(8)->membershipId==identity(308));
  snapshot={};
  assert(!parse(page(6,0,false,row(8,308)+","+row(8,308))));
  snapshot={};
  assert(!parse(page(6,0,false,row(8,308,2,false,string(65,'a')))));
  snapshot={};
  string name;
  for (int i=0;i<16;++i) name+="🎵";
  assert(parse(page(6,0,false,row(8,308,2,true,name))));
  assert(book.get(8)->muted && book.get(8)->name==name);
  snapshot={};
  for (int i=0;i<GroupBook::capacity;i+=8) {
    string rows;
    for (int j=0;j<8;++j) rows+=(j?",":"")+row(i+j,300+i+j,3);
    assert(parse(page(7,i,i+8<GroupBook::capacity,rows)));
  }
  assert(book.count==GroupBook::capacity);
  snapshot={};
  assert(!parse(page(8,0,false,row(800,801))) && book.full);
  book.discard();
  GroupBook reboot;
  assert(reboot.begin(box) && reboot.count==GroupBook::capacity && reboot.revision==7);
  assert(!reboot.begin(identity(70).c_str()));
  std::cout<<"Group sync passed: paged snapshots, stable slots, mute conflict, rejoin, UTF-8, capacity and reboot\n";
}
