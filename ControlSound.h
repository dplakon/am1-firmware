#pragma once
#include "MessageAlert.h"

namespace am1sound {
enum class Kind { Alert, Dial, Select, Record, Play };
inline uint32_t frames(Kind kind){
  return kind==Kind::Alert?am1alert::frames:kind==Kind::Dial?512:1536;
}
inline int16_t sample(Kind kind,uint32_t frame,int volume){
  if(kind==Kind::Alert)return am1alert::sample(frame,volume);
  // Button cues include 8 ms of silence before capture/playback takes over.
  const uint32_t length=kind==Kind::Dial?512:1280;
  if(frame>=length)return 0;
  constexpr float pi=3.14159265358979323846f;
  const float t=float(frame)/am1alert::sampleRate;
  const float attack=std::min(1.0f,float(frame)/96.0f);
  const float release=std::min(1.0f,float(length-1-frame)/192.0f);
  float envelope=std::sin(attack*pi/2)*std::sin(release*pi/2);
  envelope*=envelope;
  float wave;
  if(kind==Kind::Dial){
    // A small, damped low-frequency tap, rather than a bright digital click.
    envelope*=std::exp(-t*220.0f);
    wave=std::sin(2*pi*180.0f*t)+0.22f*std::sin(2*pi*540.0f*t);
  }else{
    const float hz=kind==Kind::Record?523.251f:kind==Kind::Play?987.767f:739.989f;
    wave=std::sin(2*pi*hz*t)+0.08f*std::sin(2*pi*hz*2*t);
  }
  return am1::scaleVolume(int16_t(3200.0f*envelope*wave),volume);
}

// At most one button waits for its cue. New input flushes the previous action
// first; no stale recording/playback action can fire on a different screen.
struct Pending {
  char input=0;
  bool released=false;
  bool recordPendingOrActive(bool capturing) const{return input=='c' || capturing;}
  void queue(char value){input=value;released=false;}
  void recordReleased(){if(input=='c')released=true;}
  char take(bool& finishRecording){
    char value=input;finishRecording=released;input=0;released=false;return value;
  }
};
}
