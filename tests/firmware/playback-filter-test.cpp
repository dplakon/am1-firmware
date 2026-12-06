#include "../../SdPlayer.h"
#include "../../Storage.h"
#include <iostream>
#include <vector>

namespace {
double db(double ratio){return 20*std::log10(ratio);}

double steadyRms(uint32_t rate,int frequency,double amplitude){
  am1::VoiceFilter voice;
  voice.configure(rate,3,1.5f);
  double power=0;
  for(uint32_t i=0;i<rate;++i){
    const float sample=std::min(1.0,i/(0.05*rate))*amplitude*std::sin(2*3.141592653589793*frequency*i/rate);
    const float output=voice.process(sample);
    if(i>=rate/2)power+=output*output;
  }
  return std::sqrt(power/(rate/2));
}

void verifyPlayback(uint32_t rate,int volume,bool pause){
  const uint32_t frames=rate+17;
  const std::string path="/audio.wav";
  auto node=std::make_shared<FakeFileData>();
  node->bytes.resize(44+2*frames);
  am1wav::header(node->bytes.data(),rate,frames);
  for(uint32_t i=0;i<frames;++i){
    const int16_t sample=int16_t(int(i*31%60001)-30000);
    am1wav::put16(node->bytes.data()+44+2*i,uint16_t(sample));
  }
  SD.files[path]=node;
  const auto original=node->bytes;

  am1::Experience d;
  d.reset(0,am1::Ready,0);
  am1::Message message={100,0,frames*1000/rate,false,true,0,false};
  strcpy(message.path,path.c_str());
  assert(d.append(message));
  d.volumePercent=volume;
  SdPlayer player;
  player.cardOK=true;
  d.play(0);player.service(d);
  assert(currentChannel && configuredRate==rate);

  uint32_t startFrame=0;
  if(pause){
    for(int i=0;i<10;++i){dmaTick();player.progress(d);for(int j=0;j<4;++j)player.service(d);}
    const uint32_t position=d.position;
    assert(position==10*256*1000/rate);
    d.play(1);player.service(d);
    assert(!currentChannel && d.playback==am1::Paused);
    d.play(2);player.service(d);
    assert(currentChannel);
    startFrame=position*rate/1000;
  }
  for(unsigned tick=0;d.playback==am1::Playing;++tick){
    assert(tick<frames/256+2);
    dmaTick();player.progress(d);for(int j=0;j<4;++j)player.service(d);
  }
  assert(!currentChannel && !underflows && d.position==message.duration);

  // Check the entire audible stream and trailing DMA padding against DSP output.
  am1::VoiceFilter reference;
  reference.configure(rate,3,1.5f);
  const float gain=32768.0f*1.12201845f*am1::volumeGainMillionths(volume)/1000000.0f;
  bool changed=false;
  assert(playedAudio.size()>=size_t(frames-startFrame)*4);
  for(size_t i=0;i<playedAudio.size()/4;++i){
    int16_t expected=0;
    if(i<frames-startFrame){
      const int16_t input=int16_t(am1wav::u16(original.data()+44+(startFrame+i)*2));
      const float output=reference.process(input/32768.0f)*gain;
      expected=int16_t(std::clamp(output,-32768.0f,32767.0f));
      changed|=expected!=am1::scaleVolume(input,volume);
    }
    assert(int16_t(am1wav::u16(playedAudio.data()+i*4))==expected);
    assert(int16_t(am1wav::u16(playedAudio.data()+i*4+2))==expected);
  }
  assert(changed==(volume!=0));
  assert(node->bytes==original);
}
}

int main(){
  // No idle/paused service may look up the current message, even when the
  // selected conversation has SD-backed history.
  struct CountingStorage:Storage {int lookups=0;am1::Message* latestReceived(bool unread=false,int contact=-1)override{++lookups;return nullptr;}} history;
  am1::Experience idle;idle.history=&history;SdPlayer quiet;
  for(int i=0;i<100;i++)quiet.service(idle);
  idle.playback=am1::Paused;for(int i=0;i<100;i++)quiet.service(idle);
  assert(history.lookups==0);

  for(uint32_t rate:{8000u,32000u}){
    constexpr double amplitude=0.02;
    const double rms=amplitude/std::sqrt(2.0);
    assert(std::abs(db(steadyRms(rate,375,amplitude)/rms)+3)<0.2);
    assert(std::abs(db(steadyRms(rate,3000,amplitude)/rms)-3)<0.2);
    assert(std::abs(db(steadyRms(rate,1000,0.7)/steadyRms(rate,1000,0.35))-4.014)<0.1);
  }
  verifyPlayback(32000,50,true);
  verifyPlayback(8000,100,false);
  verifyPlayback(8000,0,false);
  std::cout<<"Playback EQ, 1.5:1 compression, both WAV rates, streamed PCM, volume, mute and pause/resume passed\n";
}
