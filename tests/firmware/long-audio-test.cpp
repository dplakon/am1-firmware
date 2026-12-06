#include "../../StreamingWav.h"
#include "../../ReceiveProtocol.h"
#include <cassert>
#include <iostream>
int main(){
 static_assert(am1audio::maxFrames==1920000 && am1audio::maxWavBytes==3840044);
 StreamingWav wav;assert(wav.begin(100));int16_t pcm[1024];std::fill(pcm,pcm+1024,1000);
 constexpr uint32_t maxWriterInput=am1audio::maxFrames+StreamingWav::startTrimFrames;
 for(uint32_t i=0;i<maxWriterInput;){uint32_t n=std::min(1024u,maxWriterInput-i);assert(wav.append(pcm,n));i+=n;}
 char path[64];assert(wav.finish(path,sizeof(path)));assert(SD.files[path]->bytes.size()==am1audio::maxWavBytes);
 auto& bytes=SD.files[path]->bytes;am1wav::Info info;assert(am1wav::parse(bytes.data(),44,bytes.size(),info) && info.frames==am1audio::maxFrames);
 assert(bytes[44]==0 && bytes[45]==0 && bytes[bytes.size()-1]==0 && bytes[bytes.size()-2]==0);
 StreamingWav tooLong;assert(tooLong.begin(101));assert(!tooLong.append(pcm,maxWriterInput+1));
 am1::Message m={100,0,60000,true,true,0,true};strcpy(m.path,path);assert(am1store::validMessage(m));m.duration=60001;assert(!am1store::validMessage(m));m.duration=20000;assert(am1store::validMessage(m));
 auto parse=[](unsigned length,unsigned duration){char h[400];snprintf(h,sizeof(h),"HTTP/1.1 200 OK\r\nContent-Length: %u\r\nX-AM1-Message: 0123456789abcdef0123456789abcdef\r\nX-AM1-Contact: 0\r\nX-AM1-Duration: %u\r\nX-AM1-CRC32: 01234567\r\n\r\n",length,duration);am1receive::Header meta;return am1receive::parse(h,meta);};
 assert(parse(3840044,60000));assert(parse(1280044,20000));assert(!parse(3840046,60000));assert(!parse(3840044,60001));
 static_assert(sizeof(StreamingWav)<2500,"Trimming must not expand the WAV writer's RAM buffer");

 // The recorder has already withheld the end trim; the writer trims the start.
 constexpr uint32_t rate=am1audio::sampleRate;
 constexpr uint32_t minimumInput=am1audio::minFrames+StreamingWav::startTrimFrames;
 constexpr uint32_t fade=rate/100;
 static_assert(StreamingWav::startTrimFrames==800 && StreamingWav::endTrimFrames==2400);
 assert(StreamingWav::savedFrames(1)==0 && StreamingWav::savedFrames(minimumInput+StreamingWav::endTrimFrames)==am1audio::minFrames);
 assert(wav.begin(102));
 for(uint32_t pos=0;pos<minimumInput;){
  const uint32_t n=std::min(137u,minimumInput-pos);
  for(uint32_t i=0;i<n;++i){
   const uint32_t frame=pos+i;
   pcm[i]=frame<StreamingWav::startTrimFrames ? INT16_MAX : 1000;
  }
  assert(wav.append(pcm,n));pos+=n;
 }
 assert(wav.frames()==minimumInput && wav.finish(path,sizeof(path)) && !wav.clipped);
 const auto& trimmed=SD.files[path]->bytes;
 assert(am1wav::parse(trimmed.data(),44,trimmed.size(),info) && info.frames==am1audio::minFrames);
 for(uint32_t i=0;i<info.frames;++i){
  const uint32_t fadeLevel=std::min({i,info.frames-1-i,fade});
  assert(am1wav::u16(trimmed.data()+44+i*2)==1000*fadeLevel/fade);
 }

 assert(wav.begin(103));
 std::fill(pcm,pcm+1024,INT16_MAX);
 for(uint32_t i=0;i<minimumInput-1;){uint32_t n=std::min(1024u,minimumInput-1-i);assert(wav.append(pcm,n));i+=n;}
 assert(!wav.finish(path,sizeof(path)) && strcmp(wav.error,"Too short; try again")==0);
 assert(!SD.exists("/am1-net/rec-00000103.wav"));
 assert(wav.begin(104));
 for(uint32_t i=0;i<minimumInput;){uint32_t n=std::min(1024u,minimumInput-i);assert(wav.append(pcm,n));i+=n;}
 assert(wav.finish(path,sizeof(path)) && wav.clipped);
 std::cout<<"One-minute streaming WAV, start trim, fades, exact size, duration bounds and 20s compatibility passed\n";
}
