#include "../../SdPlayer.h"
#include "../../GroupHistory.h"
#include "../../ContactsUI.h"
#include <iostream>
#include <random>

constexpr char owner[]="12345678-1234-4123-8123-123456789000";
constexpr char period[]="cccccccc-1234-4123-8123-123456789000";
constexpr char staged[]="/am1-box/group.part";

am1::Message directMessage(int id,int contact,bool sent=false){
  am1::Message m={id,contact,1000,sent,true,contact,sent};
  if(sent)am1store::pathFor(id,m.path,sizeof(m.path));
  else snprintf(m.path,sizeof(m.path),"/am1-box/m-%048x.wav",id);
  return m;
}

GroupFormat::Record delivery(int id,int group){
  GroupFormat::Record r;
  r.message={id,0,1000,false,true,group,false};
  strcpy(r.membership,period);
  snprintf(r.delivery,sizeof(r.delivery),"ffffffff-1234-4123-8123-%012d",id);
  snprintf(r.label,sizeof(r.label),"Sender %d",id);
  GroupFormat::path(r,r.message.path);
  return r;
}

struct Box {
  Storage card;
  am1::Experience d;
  GroupBook book;
  GroupHistory groups;
  void boot(){
    assert(card.begin(d) && book.begin(owner) && groups.begin(book,d,card));
    d.contactCount=6;
    for(auto& active:d.contactActive)active=true;
    if(book.count==0)configure();
    book.sync=GroupSync::Synced;
    assert(groups.refresh());
    d.selectDirect(0);
  }
  void configure(){
    assert(book.startSnapshot(book.revision+1));
    for(int i=0;i<2;++i){
      GroupEntry e;
      snprintf(e.groupId,sizeof(e.groupId),"dddddddd-1234-4123-8123-%012d",i);
      strcpy(e.membershipId,period);strcpy(e.name,"Family");e.canSend=true;
      assert(book.stage(e,d.nextId-1));
    }
    assert(book.finishSnapshot(d,1) && groups.refresh());
  }
  void receive(int id,int group){
    auto r=delivery(id,group);
    SD.open(staged,FILE_WRITE).close();
    assert(groups.receive(group,r.delivery,period,r.label,1000,staged));
  }
  void sendGroup(){
    d.record(1);
    int id=d.groupDraft.message.id;
    char path[64];am1store::pathFor(id,path,sizeof(path));
    SD.open(path,FILE_WRITE).close();
    assert(d.finishRecording(1000,path,1001) && card.save(d) && groups.saveDraft());
    assert(groups.sent(id,1002));
  }
};

bool receipt(const char* path,const char* suffix,const char* contents){
  auto it=SD.files.find(std::string(path)+"."+suffix);
  if(it==SD.files.end())return false;
  auto& bytes=it->second->bytes;
  return !contents || std::string(bytes.begin(),bytes.end())==contents;
}

template<class Format>
int committed(){
  int slots=-1;
  for(auto name:Format::checkpoints){
    auto& b=SD.files.at(name)->bytes;
    if(b.size()>=16 && !memcmp(b.data(),Format::magic,8) &&
       am1wav::u32(b.data()+8)==am1store::crc(b.data()+12,b.size()-12))
      slots=std::max(slots,int(am1wav::u32(b.data()+12)));
  }
  assert(slots>=0);
  return slots;
}

struct Expected {
  int tail=-1,latest=-1,first=-1,last=-1,newest=-1;
  int visible=0,incoming=0,fresh=0,eligible=0;
  am1::Message preview;
  std::string sender;
};

struct IndexTest {
  static inline unsigned seed=0,step=0;
  static void check(bool ok,bool grouped,int contact,int slot,const char* field){
    if(ok)return;
    std::cerr<<"seed="<<seed<<" step="<<step<<" catalog="<<(grouped?"group":"direct")
             <<" conversation="<<contact<<" slot="<<slot<<" field="<<field<<std::endl;
    abort();
  }
  template<class Format>
  static int compare(Box& box){
    constexpr bool grouped=std::is_same_v<Format,GroupFormat>;
    auto& store=box.card;
    auto& groups=box.groups;
    auto& links=grouped?store.budget.group:store.budget.direct;
    int slots=committed<Format>();
    bool indexed=store.budget.indexed();
    check(!indexed || int(links.count)==slots,grouped,-1,slots,"physical count");
    auto& data=SD.files.at(Format::history)->bytes;
    std::vector<Expected> expected(grouped?box.book.count:16);
    int total=0,unread=0,incoming=0;
    for(int i=0;i<slots;++i){
      typename Format::Record r;
      bool valid=am1store::Catalog<Format>::decodeRecord(data.data()+i*Format::size,r);
      am1::Message m;
      if constexpr(grouped)m=r.message;else m=r;
      auto link=indexed?links.at(i):am1store::MessageIndexEntry{};
      if(!valid || receipt(m.path,Format::removed,Format::deleted)){
        check(link.conversation==255 && link.newer==65535 && link.older==65535,grouped,m.contact,i,"hidden");
        continue;
      }
      auto& e=expected.at(m.contact);
      m.listened|=receipt(m.path,"heard",Format::heard);
      bool eligible=!m.outgoing && !m.listened;
      if constexpr(grouped){
        auto entry=box.book.get(m.contact);
        eligible=eligible && entry->active && !entry->muted && uint32_t(m.id)>entry->cutoff &&
                 !strcmp(entry->membershipId,r.membership);
      }
      if(indexed){
        check(link.conversation==m.contact && link.older==uint16_t(e.tail),grouped,m.contact,i,"older");
        if(e.tail>=0)check(links.at(e.tail).newer==i,grouped,m.contact,e.tail,"newer");
        check((link.flags&7)==(m.outgoing+2*m.listened+4*eligible),grouped,m.contact,i,"flags");
      }
      ++total;++e.visible;e.tail=i;
      if(m.outgoing)continue;
      ++incoming;++e.incoming;e.latest=i;e.newest=std::max(e.newest,m.id);
      if(!m.listened)++e.fresh;
      if(!e.eligible){
        e.preview=m;
        if constexpr(grouped)e.sender=r.label;
      }
      if(eligible){
        if(!e.eligible)e.first=i;
        ++e.eligible;++unread;e.last=m.id;
      }
    }
    for(int c=0;c<int(expected.size());++c){
      auto& e=expected[c];
      if(indexed && e.tail>=0)check(links.at(e.tail).newer==65535,grouped,c,e.tail,"tail");
      int slot=e.first<0?e.latest:e.first;
      auto verify=[&](bool ok,const char* field){check(ok,grouped,c,slot,field);};
      if(grouped){
        auto& item=groups.itemAt(c);
        auto& s=item.summary;
        verify(s.visible==e.visible && s.received==e.incoming && s.fresh==e.fresh && s.eligible==e.eligible,"counts");
        verify(s.tail==e.tail && s.first==e.first && s.latest==e.latest && s.last==e.last,"summary");
        verify(groups.select(c),"select");
        if(slot>=0)verify(e.sender==item.view.display.label,"sender");
      }else{
        verify(store.countFor(c)==e.visible && store.receivedFor(c)==e.incoming &&
               store.receivedFor(c,true)==e.fresh && store.newestFor(c)==e.newest,"counts");
        verify(store.contactTail[c]==e.tail && store.contactLatest[c]==e.latest,"summary");
        if(indexed)verify(store.cards()[c].first==uint16_t(e.first) && store.cards()[c].display==uint16_t(slot),"display");
      }
      am1::ThreadHistory& history=grouped?static_cast<am1::ThreadHistory&>(groups):store;
      auto preview=history.latestReceived(true,c);
      if(!preview)preview=history.latestReceived(false,c);
      verify(slot<0?!preview:preview && preview->id==e.preview.id && preview->listened==e.preview.listened &&
             preview->duration==e.preview.duration && !strcmp(preview->path,e.preview.path),"preview");
    }
    check(grouped?groups.total==total:store.size()==total && store.receivedCount()==incoming &&
          store.unreadCount()==unread,grouped,-1,-1,"totals");
    return unread;
  }
  static void checkMessageIndexAgainstFullScan(Box& box){
    int direct=compare<ContactFormat>(box);
    int groups=compare<GroupFormat>(box);
    check(box.d.unread()==direct+groups,true,-1,-1,"global unread");
  }
  // Write a fixture directly to the two existing catalog codecs. Avoid the
  // quadratic delivery retry checks when exercising the largest card.
  static void fill(Box& box,unsigned count){
    auto& card=box.card;
    auto& group=box.groups.index;
    for(unsigned i=0;i<count;++i){
      int id=box.d.nextId++;
      if(i%2)assert(group.appendRecord(delivery(id,(i/2)%2)));
      else assert(card.appendRecord(directMessage(id,(i/2)%6)));
    }
    assert(card.save(box.d,true) && group.checkpoint());
  }
  static auto& budget(Box& box){return box.card.budget;}
};

void playCard(Box& box){
  auto& d=box.d;
  auto m=*d.current();
  auto& file=SD.files[m.path];
  file=std::make_shared<FakeFileData>();
  file->bytes.resize(44+64000);
  am1wav::header(file->bytes.data(),32000,32000);
  SD.opens.clear();auto stats=SD.stats;
  SdPlayer player;player.cardOK=true;
  d.play(10);player.service(d);
  assert(currentChannel && d.playbackId==m.id && SD.opens.size()==1 && SD.opens.at(m.path)==1 && SD.stats==stats);
  player.stop();d.stop();
}

void navigation(unsigned count){
  SD={};
  Box box;box.boot();IndexTest::fill(box,count);
  SD.opens.clear();SD.stats=0;readOperations=0;
  box.boot();
  assert(SD.opens.at(ContactFormat::history)==1 && SD.opens.at(GroupFormat::history)==2);
  for(auto& file:SD.opens)assert(file.first.find(".date")==std::string::npos);
  std::cout<<count<<" boot stats="<<SD.stats<<" opens=";
  int opens=0;for(auto& file:SD.opens)opens+=file.second;
  std::cout<<opens<<std::endl;
  // Exact totals measured with the same fixture on 8577282.
  assert(readOperations==count*4+34);
  assert(SD.stats==count*2+10 && opens==count/2+13);
  auto& d=box.d;
  for(int delta:{5,2,-1,-5,4,1,-6}){
    auto before=readOperations;
    d.browse(delta,2);
    auto frame=d;frame.freeze();
    assert(frame.current() && before==readOperations);
    playCard(box);
  }
  IndexTest::checkMessageIndexAgainstFullScan(box);
}

void dialNotice(bool atBoot) {
  SD = {};
  Box box;
  auto& d = box.d;
  auto& budget = IndexTest::budget(box);
  GFXcanvas16 screen(320, 240), expected(320, 240);
  ContactsUI ui(screen);
  auto frame = [&](uint32_t now, bool visible, bool encoder = true, bool card = true, bool busy = false) {
    auto snapshot = d;
    snapshot.freeze();
    auto normal = snapshot;
    auto reads = readOperations, writes = writeOperations;
    ui.captureDialNotice(snapshot, now, box.card.slowCards(), encoder, card, busy);
    ui.draw(snapshot, now, encoder, card);
    assert(readOperations == reads && writeOperations == writes);
    if (visible) {
      expected.fillScreen(ScreenStyle::bg);
      SmoothFont::draw(expected, "The dial may", 52, 88, 3, ScreenStyle::yellow, ScreenStyle::bg);
      SmoothFont::draw(expected, "be slower", 79, 125, 3, ScreenStyle::yellow, ScreenStyle::bg);
    } else {
      if (normal.view == am1::SettingsMenu) normal.notice = "Dial may be slower";
      ContactsUI(expected).draw(normal, now, encoder, card);
    }
    assert(!memcmp(screen.getBuffer(), expected.getBuffer(), 320 * 240 * 2));
  };
  if (atBoot) budget.allocationsLeft = 0;
  box.boot();
  if (!atBoot) {
    IndexTest::fill(box, am1store::indexLimit);
    box.boot();
    assert(!box.card.slowCards());
    frame(100, false);
    d.record(200);
    assert(d.recording());
    assert(d.append(directMessage(d.nextId++, 1)));
    frame(300, false);
    d.drafts[0] = {};
  }
  assert(box.card.slowCards());
  frame(400, false, false);
  frame(500, false, true, false);
  frame(600, false, true, true, true);
  d.view = am1::SettingsMenu;
  d.settingsItem = 2;
  frame(700, false);
  d.view = am1::Contacts;
  d.playback = am1::Playing;
  frame(800, false);
  d.playback = am1::Paused;
  frame(900, false);
  d.stop();
  d.notify("Playback finished", 1000);
  frame(3100, false);
  d.tick(3200);
  frame(3200, true);
  if (atBoot) {
    frame(5399, true);
    frame(5400, false);
  } else {
    assert(ui.dismissDialNotice());
    d.browse(1, 3300);
    frame(3300, false);
  }
  d.browse(1, 5500);
  frame(5500, false);
  frame(9000, false);

  // A fresh display can also lose an active notice to a hardware error.
  ContactsUI restarted(screen);
  auto snapshot = d;
  snapshot.freeze();
  restarted.captureDialNotice(snapshot, 9100, box.card.slowCards(), true, true, false);
  restarted.captureDialNotice(snapshot, 9200, box.card.slowCards(), false, true, false);
  restarted.draw(snapshot, 9200, false, true);
  ContactsUI(expected).draw(snapshot, 9200, false, true);
  assert(!memcmp(screen.getBuffer(), expected.getBuffer(), 320 * 240 * 2));
}

void limits(){
  SD={};
  Box box;box.boot();
  const unsigned cap=am1store::indexLimit;
  IndexTest::fill(box,cap-1);
  SD.files.at(ContactFormat::history)->bytes[4]^=1;
  box.boot();
  assert(!box.card.slowCards());
  auto& d=box.d;
  assert(box.groups.select(1));
  int id=box.groups.row(0)->id;
  SD.opens.clear();
  assert(box.groups.erase(false,id) && SD.opens.at(GroupFormat::history)==1);
  box.receive(90001,1);
  assert(!box.card.slowCards());
  IndexTest::checkMessageIndexAgainstFullScan(box);
  assert(d.append(directMessage(d.nextId++,2)));
  assert(box.card.slowCards());
  auto& budget=IndexTest::budget(box);
  assert(!budget.previews && !budget.direct.blocks[0] && !budget.group.blocks[0]);
  box.receive(90002,0);box.boot();
  assert(box.card.slowCards() && budget.warnings==1);
  IndexTest::checkMessageIndexAgainstFullScan(box);
  for(int fail:{0,1,2}){
    SD={};Box low;low.boot();IndexTest::fill(low,200);
    auto& b=IndexTest::budget(low);
    b.allocationsLeft=fail;
    low.boot();
    assert(b.warnings==1 && !b.indexed());
    for(bool group:{false,true}){
      if(group)assert(low.groups.select(0));else low.d.selectDirect(0);
      int first=low.d.current()->id;
      low.d.play(1);assert(low.d.playbackId==first);
      low.d.audioProgress(1000,1001,true);
      assert(low.d.playback==am1::Playing && low.d.playbackId!=first);
      low.d.stop();
    }
    IndexTest::checkMessageIndexAgainstFullScan(low);
  }
  if(cap==2048){
    SD={};Box low;
    auto& b=IndexTest::budget(low);
    low.boot();b.freeBytes=40960+767;
    low.receive(1,0);low.receive(2,0);
    assert(b.warnings==1 && !b.indexed());
    IndexTest::checkMessageIndexAgainstFullScan(low);
  }
}

void randomOperations(unsigned seed){
  SD={};IndexTest::seed=seed;
  std::cerr<<"message index seed="<<seed<<std::endl;
  Box box;box.boot();
  auto& d=box.d;
  std::mt19937 random(seed);
  for(unsigned i=0;i<400;++i){
    IndexTest::step=i;
    int contact=random()%6,group=random()%2;
    bool grouped=random()%2;
    if(grouped)assert(box.groups.select(group));else d.selectDirect(contact);
    int n=d.selectedCount();
    auto row=n?d.selectedRow(random()%n):nullptr;
    switch(random()%14){
      case 0:box.boot();break;
      case 1:assert(box.groups.toggleMute(group));break;
      case 2:box.configure();break;
      case 3:if(row && !row->outgoing)assert(d.markHeard(row->id));break;
      case 4:if(row){
        if(grouped)assert(box.groups.erase(false,row->id));
        else assert(box.card.eraseHistory(d,false,row->id,1));
      }break;
      case 5:if(n && random()%3==0){
        if(grouped)assert(box.groups.erase(true,-1));
        else assert(box.card.eraseHistory(d,true,-1,1));
      }break;
      case 6:if(grouped)box.sendGroup();else assert(d.append(directMessage(d.nextId++,contact,true)));break;
      case 7:if(!grouped && row)assert(d.append(*row));break;
      default:
        if(grouped){box.receive(i,group);box.receive(i,group);}
        else assert(d.append(directMessage(d.nextId++,contact)));
    }
    IndexTest::checkMessageIndexAgainstFullScan(box);
  }
}

// Adjacent snapshots represent both sides of each create/truncate, write,
// rename or removal. Clone file contents because writes mutate shared nodes.
std::vector<FakeSD> images;
void snapshot(){
  auto image=SD;
  for(auto& item:image.files)item.second=std::make_shared<FakeFileData>(*item.second);
  images.push_back(std::move(image));
}
void powerLoss(){
  for(bool grouped:{false,true})for(int op=0;op<4;++op){
    SD={};Box box;box.boot();auto& d=box.d;
    if(grouped){box.receive(1,0);assert(box.groups.select(0));}
    else assert(d.append(directMessage(d.nextId++,0)));
    int id=d.current()->id;
    images.clear();snapshot();afterMutation=snapshot;
    if(op==0){
      if(grouped)box.receive(2,0);else assert(d.append(directMessage(d.nextId++,0)));
    }
    if(op==1){
      if(grouped)box.sendGroup();
      else{
        d.record(1);
        int draft=d.draft()->message.id;
        char path[64];am1store::pathFor(draft,path,sizeof(path));
        SD.open(path,FILE_WRITE).close();
        assert(d.finishRecording(1000,path,1001) && box.card.save(d));
        assert(d.completeSend(0,draft,1002) && box.card.save(d));
      }
    }
    if(op==2)assert(d.markHeard(id));
    if(op==3){
      if(grouped)assert(box.groups.erase(false,id));
      else assert(box.card.eraseHistory(d,false,id,0));
    }
    afterMutation=nullptr;
    assert(images.size()>1);
    for(auto& image:images){
      SD=std::move(image);
      Box restored;restored.boot();
      IndexTest::checkMessageIndexAgainstFullScan(restored);
      if(grouped && op==0){
        restored.receive(2,0);assert(restored.groups.total==2);
      }
    }
  }
}

void groupPlayback(){
  SD={};Box box;box.boot();
  auto& d=box.d;
  box.receive(10,0);box.receive(11,0);
  assert(box.groups.select(0));
  d.play(1);d.play(2);
  box.receive(12,0);
  auto before=readOperations;
  auto screen=d;screen.freeze();
  assert(screen.current()->id==100 && !strcmp(screen.groupSender,"Sender 10"));
  d.play(3);
  assert(readOperations==before);
  SD.opens.clear();
  d.audioProgress(1000,1003,true);
  assert(d.playbackId==101 && SD.opens.at(GroupFormat::history)==1);
  d.stop();d.click(1004);
  assert(d.view==am1::History && d.current()->id==102);
  box.receive(13,0);
  assert(d.current()->id==102);
  d.record(1005);
  assert(box.groups.toggleMute(0));
  assert(!d.unread() && d.current()->id==103);
  playCard(box);
  d.play(1006);d.audioProgress(1000,2006,true);
  assert(d.playback==am1::Idle && !d.unread());
  IndexTest::checkMessageIndexAgainstFullScan(box);
}

void sharedGroupPath(){
  SD={};Box box;box.boot();
  box.receive(2,0);box.receive(1,0);box.receive(1,1);
  box.boot();
  assert(box.groups.total==3 && box.groups.select(1));
  auto id=box.groups.row(0)->id;
  assert(box.groups.heard(id) && box.d.unread()==1);
  IndexTest::checkMessageIndexAgainstFullScan(box);
  assert(box.groups.select(1) && box.groups.row(0)->id==id);
  SD.opens.clear();
  assert(box.groups.erase(false,id) && box.groups.total==1);
  assert(SD.opens.at(GroupFormat::history)==1);
  box.receive(1,1);
  assert(box.groups.total==1 && committed<GroupFormat>()==3);
  IndexTest::checkMessageIndexAgainstFullScan(box);
}

void sharedPath(){
  SD={};Box box;box.boot();
  auto& d=box.d;
  auto m=directMessage(d.nextId++,0);
  assert(d.append(m));
  m.id=d.nextId++;m.contact=1;assert(d.append(m));
  box.boot();
  assert(box.card.heard(m.id) && !box.card.unreadCount());
  IndexTest::checkMessageIndexAgainstFullScan(box);
  assert(box.card.atContact(1,0)->id==m.id);
  SD.opens.clear();
  assert(box.card.eraseHistory(d,false,m.id,1));
  assert(SD.opens.at(ContactFormat::history)==1 && !d.count);
  assert(d.append(m) && !d.count && committed<ContactFormat>()==2);
  IndexTest::checkMessageIndexAgainstFullScan(box);
}

int main(){
  for(unsigned n:{200,2000,10000})if(n<=am1store::indexLimit)navigation(n);
  dialNotice(true);dialNotice(false);
  limits();sharedPath();sharedGroupPath();groupPlayback();powerLoss();
  for(unsigned seed:{1429,85772825,20261228})randomOperations(seed);
  std::cout<<"Message index, "<<am1store::indexLimit<<" slots passed\n";
}
