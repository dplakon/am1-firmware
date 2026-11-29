#pragma once
#include "Experience.h"
#include <cmath>

namespace am1alert {
// E5 -> A5, with a little space between the notes and soft attack/release.
// Generated locally; no notification WAV or extra files are needed on the SD.
constexpr uint32_t sampleRate=32000,frames=14080; // 440 ms including a quiet tail.
inline int16_t sample(uint32_t frame,int volume){
  uint32_t local=frame,length=4480;float frequency=659.255f;
  if(frame>=7040){local=frame-7040;length=5760;frequency=880.0f;}
  if(local>=length)return 0;
  constexpr float pi=3.14159265358979323846f;
  float attack=std::min(1.0f,float(local)/480.0f);
  float release=std::min(1.0f,float(length-1-local)/1600.0f);
  float envelope=std::sin(attack*pi/2)*std::sin(release*pi/2);
  envelope*=envelope;
  // Peak below 19% of full scale even at maximum user volume.
  int16_t pcm=int16_t(6000.0f*envelope*std::sin(2*pi*frequency*float(local)/sampleRate));
  return am1::scaleVolume(pcm,volume);
}

class Schedule {
  bool initialized=false,pending=false,hasUnread=false;
  int newestSeen=-1;
  uint32_t lastAlert=0,lastActivity=0,lastArrival=0;
public:
  static constexpr uint32_t reminderMs=60000;
  void observe(const am1::Experience& d,uint32_t now){
    int newest=-1;hasUnread=false;
    for(int i=0;i<d.count;i++){
      const auto& m=d.messages[i];
      // Sample fixtures and outgoing recordings don't produce notifications.
      if(!m.outgoing && m.path[0]){
        newest=std::max(newest,m.id);hasUnread|=!m.listened;
      }
    }
    if(!initialized){
      initialized=true;newestSeen=newest;pending=hasUnread;
      lastAlert=lastActivity=lastArrival=now;return; // Allow five seconds at boot.
    }
    if(newest>newestSeen){newestSeen=newest;pending=hasUnread;lastArrival=now;}
    if(!hasUnread)pending=false;
  }
  void interact(uint32_t now){lastActivity=now;}
  bool due(const am1::Experience& d,uint32_t now,bool blocked) const {
    if(!initialized || !hasUnread || blocked || d.volumePercent<=0 || d.health==am1::Missing ||
       d.recording() || d.saving || d.sending || d.playback!=am1::Idle ||
       (d.view!=am1::Contacts && d.view!=am1::History))return false;
    if(now-lastActivity<2000 || now-lastAlert<5000)return false;
    return pending?now-lastArrival>=800:now-lastAlert>=reminderMs;
  }
  // Called on an attempt, even if I2S allocation fails: never retry in a tight loop.
  void attempted(uint32_t now){pending=false;lastAlert=now;}
};
}
