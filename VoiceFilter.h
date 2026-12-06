#pragma once
#include <stdint.h>
#include <cmath>

namespace am1 {
// Streaming speech EQ and RMS compression shared by capture and playback.
// All state is fixed-size. Reconfigure for a new WAV rate or processing depth.
class VoiceFilter {
  struct PeakingEq {
    float b0=1, b1=0, b2=0, a2=0;
    float z1=0, z2=0;

    void configure(uint32_t rate, float frequency, float q, float gainDb) {
      // W3C Audio EQ Cookbook peaking filter, normalized by a0.
      constexpr double twoPi=6.283185307179586;
      const double angle=twoPi*frequency/rate;
      const double a=std::pow(10.0,gainDb/40.0);
      const double alpha=std::sin(angle)/(2.0*q);
      const double a0=1.0+alpha/a;
      b0=(1.0+alpha*a)/a0;
      b1=-2.0*std::cos(angle)/a0; // The normalized a1 equals b1.
      b2=(1.0-alpha*a)/a0;
      a2=(1.0-alpha/a)/a0;
    }

    float process(float input) {
      const float output=b0*input+z1;
      z1=b1*(input-output)+z2;
      z2=b2*input-a2*output;
      return output;
    }

    void reset(){z1=z2=0;}
  };

  PeakingEq presence,lowMid;
  float envelopePower=0,attack=0,release=0,compressionSlope=0;

  float compress(float input) {
    constexpr float threshold=0.125f; // About -18 dBFS.
    constexpr float knee=2.82843f;
    constexpr float thresholdPower=threshold*threshold;
    constexpr float kneeStartPower=thresholdPower/knee;
    constexpr float kneeStopPower=thresholdPower*knee;
    constexpr float halfKnee=0.5198609f; // 0.5 * ln(knee), in log amplitude.

    const float power=input*input;
    const float delta=power-envelopePower;
    envelopePower+=delta*(delta>0?attack:release);
    if(envelopePower<=kneeStartPower)return input;

    const float aboveThreshold=0.5f*std::log(envelopePower/thresholdPower);
    float logGain=compressionSlope*aboveThreshold;
    if(envelopePower<kneeStopPower){
      const float intoKnee=aboveThreshold+halfKnee;
      logGain=compressionSlope*intoKnee*intoKnee/(4*halfKnee);
    }
    return input*std::exp(logGain);
  }

public:
  void configure(uint32_t rate,float eqDepthDb,float ratio){
    presence.configure(rate,3000,0.9f,eqDepthDb);
    lowMid.configure(rate,375,1.1f,-eqDepthDb);
    // FFmpeg's 12 ms attack and 120 ms release convention used in the audition.
    attack=4000.0f/(12*rate);
    release=4000.0f/(120*rate);
    compressionSlope=1.0f/ratio-1.0f;
    reset();
  }

  void reset(){
    envelopePower=0;
    presence.reset();
    lowMid.reset();
  }

  float process(float input){return compress(lowMid.process(presence.process(input)));}
};
}
