#pragma once
#include <SD.h>
#include "Manifest.h"
// Foreground-only SD access. Hold 10 ms of PCM back for the final fade-out.
class StreamingWav {
  File file;
  char destination[64]={},temp[72]={};
  static constexpr size_t fadeFrames=320;
  int16_t tail[fadeFrames]={};
  size_t head=0,tailCount=0,buffered=0;
  uint8_t output[1024];
  uint32_t received=0;
  bool failed=false;
  bool fail(const char* reason){failed=true;error=reason;return false;}
  bool flushPCM(){
    if(buffered && file.write(output,buffered)!=buffered)return fail("SD write failed; draft kept");
    buffered=0;return true;
  }
  bool emit(int16_t sample){
    am1wav::put16(output+buffered,uint16_t(sample));buffered+=2;
    return buffered<sizeof(output) || flushPCM();
  }
public:
  const char* error="";
  uint32_t frames() const{return received;}
  void abort(){file.close();} // Incomplete .part remains for recovery, never indexed.
  bool begin(int id){
    abort();head=tailCount=buffered=received=0;failed=false;error="";
    am1store::pathFor(id,destination,sizeof(destination));snprintf(temp,sizeof(temp),"%s.part",destination);
    if(SD.exists(destination) || SD.exists(temp))return fail("Recording name in use");
    file=SD.open(temp,FILE_WRITE);if(!file)return fail("Cannot create recording");
    uint8_t h[44];am1wav::header(h,32000,0);
    if(file.write(h,sizeof(h))!=sizeof(h)){abort();return fail("Cannot write WAV header");}
    return true;
  }
  bool append(const int16_t* pcm,size_t count){
    if(failed || !file)return false;
    if(count>640000u-received)return fail("Recording length exceeded");
    for(size_t i=0;i<count;i++){
      if(tailCount==fadeFrames){if(!emit(tail[head]))return false;head=(head+1)%fadeFrames;--tailCount;}
      int32_t sample=pcm[i];
      if(received<fadeFrames)sample=sample*int32_t(received)/int32_t(fadeFrames);
      tail[(head+tailCount)%fadeFrames]=int16_t(sample);++tailCount;++received;
    }
    return true;
  }
  bool finish(char* path,size_t capacity){
    if(failed || !file)return false;
    if(received<16000)return fail("Too short: previous draft kept");
    if(capacity<=strlen(destination))return fail("Recording path too long");
    for(size_t i=0;i<tailCount;i++){
      int32_t value=tail[(head+i)%fadeFrames];
      if(!emit(int16_t(value*int32_t(tailCount-1-i)/int32_t(tailCount))))return false;
    }
    tailCount=0;if(!flushPCM())return false;
    uint8_t h[44];am1wav::header(h,32000,received);
    if(!file.seek(0) || file.write(h,sizeof(h))!=sizeof(h))return fail("WAV header save failed");
    file.flush();file.close();
    File check=SD.open(temp,FILE_READ);am1wav::Info info;
    bool ok=check && am1wav::parse(h,check.read(h,44),check.size(),info) && info.frames==received && info.rate==32000;
    check.close();if(!ok)return fail("WAV verification failed");
    if(!SD.rename(temp,destination))return fail("WAV finalize failed");
    strcpy(path,destination);return true;
  }
};
