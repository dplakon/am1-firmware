#include "../../NotificationSound.h"
#include "../../Wav.h"
#include "../../ButtonInput.h"
#include "../../StreamingWav.h"
#include <cassert>
#include <iostream>

int main(){
  using namespace am1sound;
  NotificationSound sound;
  for(auto kind:{Kind::Alert,Kind::Dial,Kind::Select,Kind::Record,Kind::Play}){
    assert(!sound.begin(0,0,kind) && !sound.active() && !currentChannel);
    assert(sound.begin(100,0,kind) && configuredRate==32000);
    uint32_t now=0;
    while(sound.active()){
      ++now;assert(now<500);
      if(now%8==0)dmaTick();
      sound.service(now);
    }
    assert(!currentChannel && !underflows);
    assert(playedAudio.size()==frames(kind)*4);
    int peak=0;long sum=0;
    for(uint32_t i=0;i<frames(kind);++i){
      int16_t expected=sample(kind,i,100);
      assert(int16_t(am1wav::u16(playedAudio.data()+i*4))==expected);
      assert(int16_t(am1wav::u16(playedAudio.data()+i*4+2))==expected);
      assert(sample(kind,i,0)==0);
      peak=std::max(peak,std::abs(int(expected)));sum+=expected;
    }
    assert(sample(kind,0,100)==0 && sample(kind,frames(kind)-1,100)==0);
    assert(sample(kind,frames(kind),100)==0 && peak>100);
    if(kind!=Kind::Alert){assert(peak<=3500);assert(std::abs(sum/long(frames(kind)))<100);}
    // Stopping a partially played cue frees the shared channel immediately.
    assert(sound.begin(50,1000,kind));sound.stop();assert(!currentChannel);
    assert(sound.begin(50,2000,kind));sound.service(5001);assert(!currentChannel);
    for(int stage=1;stage<=5;++stage){
      failStage=stage;assert(!sound.begin(50,6000,kind));assert(!currentChannel);
    }
    failStage=0;assert(sound.begin(50,7000,kind));
    failStage=6;sound.service(7001);assert(!currentChannel);failStage=0;
  }
  Pending pending;bool released=false;
  assert(!pending.recordPendingOrActive(false));
  pending.queue('c');
  assert(pending.recordPendingOrActive(false));
  pending.recordReleased();
  assert(pending.recordPendingOrActive(false));
  assert(pending.take(released)=='c' && released && !pending.input);
  Button key;
  assert(!key.finishAfterCue(released,true) && key.down);
  assert(pending.recordPendingOrActive(true));
  assert(!key.pressed(true,100) && key.down); // Re-press doesn't toggle off.
  assert(!key.pressed(false,101) && key.down);
  assert(!key.pressed(false,131) && !key.down);
  assert(!pending.recordPendingOrActive(false));
  pending.queue('c');pending.recordReleased();
  assert(pending.take(released)=='c' && key.finishAfterCue(released,false));
  StreamingWav tap;char path[64];
  assert(tap.begin(100) && !tap.finish(path,sizeof(path)));
  assert(!strcmp(tap.error,"Too short; try again"));tap.abort();
  assert(pending.take(released)==0 && !released); // No second recording action.
  pending.queue('p');pending.recordReleased();
  assert(pending.take(released)=='p' && !released);
  pending.queue('c');pending.queue('k');
  assert(pending.take(released)=='k' && !released);
  std::cout<<"Control cues: exact stereo PCM, bounded peaks, fades, mute, DMA completion, partial writes, cancellation, I2S errors and record-release handoff passed\n";
}
