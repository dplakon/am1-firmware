#pragma once
#include <SD.h>
#include "Catalog.h"
// The recorder keeps the end trim in its PCM queue;
// this writer only keeps the 10 ms fade-out in RAM.
class StreamingWav {
public:
  static constexpr uint32_t startTrimFrames=am1audio::sampleRate*25/1000;
  static constexpr uint32_t endTrimFrames=am1audio::sampleRate*75/1000;
  static constexpr uint32_t trimFrames=startTrimFrames+endTrimFrames;
  static constexpr uint32_t maxInputFrames=am1audio::maxFrames+trimFrames;
  static uint32_t savedFrames(uint32_t inputFrames){return inputFrames-std::min(inputFrames,trimFrames);}

private:
  File file;
  char destination[64]={},temp[72]={};
  static constexpr size_t fadeFrames=am1audio::sampleRate*10/1000;
  int16_t tail[fadeFrames]={};
  size_t head=0,tailCount=0,buffered=0;
  uint8_t output[1024];
  uint32_t received=0;
  bool failed=false;
  bool fail(const char* reason){failed=true;error=reason;return false;}
  bool flushPCM(){
    if(buffered && file.write(output,buffered)!=buffered)return fail("SD write failed");
    buffered=0;return true;
  }
  bool emit(int16_t sample){
    clipped|=sample==INT16_MIN || sample==INT16_MAX;
    am1wav::put16(output+buffered,uint16_t(sample));buffered+=2;
    return buffered<sizeof(output) || flushPCM();
  }
public:
  const char* error="";
  bool clipped=false;
  uint32_t frames() const{return received;}
  void abort(){file.close();} // Incomplete .part remains for recovery, never indexed.
  bool begin(int id){return begin(id,false);}
private:
  friend class MicRecorder;
  bool begin(int id,bool verifiedUnused){
    abort();head=tailCount=buffered=received=0;failed=clipped=false;error="";
    am1store::pathFor(id,destination,sizeof(destination));snprintf(temp,sizeof(temp),"%s.part",destination);
    if(!verifiedUnused && (am1store::messagePathState(destination)!=am1store::PathState::Missing ||
                           am1store::messagePathState(temp)!=am1store::PathState::Missing))return fail("Audio name in use");
    // ESP32 VFS passes wx to fopen. FAT creates a new file exclusively,
    // so even a stale reservation cannot truncate an orphan.
    file=SD.open(temp,"wx");if(!file)return fail("Cannot save audio");
    uint8_t h[44];am1wav::header(h,am1audio::sampleRate,0);
    if(file.write(h,sizeof(h))!=sizeof(h)){abort();return fail("Audio save failed");}
    // Force buffered header and first cluster allocation before sampling.
    file.flush();
    if(file.size()!=sizeof(h)){abort();return fail("Audio save failed");}
    return true;
  }
public:
  bool append(const int16_t* pcm,size_t count){
    if(failed || !file)return false;
    if(count>maxInputFrames-endTrimFrames-received)return fail("Recording too long");
    for(size_t i=0;i<count;i++,++received){
      if(received<startTrimFrames)continue;
      if(tailCount==fadeFrames){if(!emit(tail[head]))return false;head=(head+1)%fadeFrames;--tailCount;}
      int32_t sample=pcm[i];
      uint32_t frame=received-startTrimFrames;
      if(frame<fadeFrames)sample=sample*int32_t(frame)/int32_t(fadeFrames);
      tail[(head+tailCount)%fadeFrames]=int16_t(sample);++tailCount;
    }
    return true;
  }
  bool finish(char* path,size_t capacity){
    if(failed || !file)return false;
    const uint32_t framesToSave=received-std::min(received,startTrimFrames);
    if(framesToSave<am1audio::minFrames)return fail("Too short; try again");
    if(capacity<=strlen(destination))return fail("Audio path too long");
    for(size_t i=0;i<tailCount;i++){
      int32_t value=tail[(head+i)%fadeFrames];
      if(!emit(int16_t(value*int32_t(tailCount-1-i)/int32_t(tailCount))))return false;
    }
    tailCount=0;if(!flushPCM())return false;
    uint8_t h[44];am1wav::header(h,am1audio::sampleRate,framesToSave);
    if(!file.seek(0) || file.write(h,sizeof(h))!=sizeof(h))return fail("Audio save failed");
    file.flush();file.close();
    File check=SD.open(temp,FILE_READ);am1wav::Info info;
    bool ok=check && am1wav::parse(h,check.read(h,44),check.size(),info) && info.frames==framesToSave && info.rate==am1audio::sampleRate;
    check.close();if(!ok)return fail("Audio check failed");
    if(!SD.rename(temp,destination))return fail("WAV finalize failed");
    strcpy(path,destination);return true;
  }
};
