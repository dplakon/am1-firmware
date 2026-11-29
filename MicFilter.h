#pragma once
#include <stdint.h>
#include <algorithm>
namespace am1 {
// The signed high 16 bits of a 32-bit I2S slot map to 16-bit PCM amplitude.
// A simple DC blocker removes offset before applying user-configured gain.
class MicFilter {
  float previousInput=0,previousOutput=0;
public:
  void reset(){previousInput=previousOutput=0;}
  int16_t process(int32_t raw,float gain,bool& clipped){
    float input=float(raw)/65536.0f;
    float filtered=input-previousInput+0.995f*previousOutput;
    previousInput=input;previousOutput=filtered;
    float value=filtered*gain;
    if(value>32767 || value<-32768)clipped=true;
    return int16_t(std::max(-32768.0f,std::min(32767.0f,value)));
  }
};
}
