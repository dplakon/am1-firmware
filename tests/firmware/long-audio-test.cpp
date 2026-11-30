#include "../../StreamingWav.h"
#include "../../ReceiveProtocol.h"
#include <cassert>
#include <iostream>
int main(){
 static_assert(am1audio::maxFrames==1920000 && am1audio::maxWavBytes==3840044);
 StreamingWav wav;assert(wav.begin(100));int16_t pcm[1024];std::fill(pcm,pcm+1024,1000);
 for(uint32_t i=0;i<am1audio::maxFrames;){uint32_t n=std::min(1024u,am1audio::maxFrames-i);assert(wav.append(pcm,n));i+=n;}
 char path[64];assert(wav.finish(path,sizeof(path)));assert(SD.files[path]->bytes.size()==am1audio::maxWavBytes);
 auto& bytes=SD.files[path]->bytes;am1wav::Info info;assert(am1wav::parse(bytes.data(),44,bytes.size(),info) && info.frames==am1audio::maxFrames);
 assert(bytes[44]==0 && bytes[45]==0 && bytes[bytes.size()-1]==0 && bytes[bytes.size()-2]==0);
 StreamingWav tooLong;assert(tooLong.begin(101));assert(!tooLong.append(pcm,am1audio::maxFrames+1));
 am1::Message m={100,0,60000,true,true,0,true};strcpy(m.path,path);assert(am1store::validMessage(m));m.duration=60001;assert(!am1store::validMessage(m));m.duration=20000;assert(am1store::validMessage(m));
 auto parse=[](unsigned length,unsigned duration){char h[400];snprintf(h,sizeof(h),"HTTP/1.1 200 OK\r\nContent-Length: %u\r\nX-AM1-Message: 0123456789abcdef0123456789abcdef\r\nX-AM1-Contact: 0\r\nX-AM1-Duration: %u\r\nX-AM1-CRC32: 01234567\r\n\r\n",length,duration);am1receive::Header meta;return am1receive::parse(h,meta);};
 assert(parse(3840044,60000));assert(parse(1280044,20000));assert(!parse(3840046,60000));assert(!parse(3840044,60001));
 assert(sizeof(StreamingWav)<2500);
 std::cout<<"One-minute streaming WAV, fades, exact size, duration bounds and 20s compatibility passed\n";
}
