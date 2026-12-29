#include <driver/i2s_std.h>
#include <freertos/stream_buffer.h>
#include "../../AudioLimits.h"
#include <iostream>
#include <limits>

namespace {
size_t largestQueue=32768, selectedQueue=0;
size_t maxDescriptors=12,initAttempts=0;
esp_err_t initFixture(i2s_chan_handle_t rx,const i2s_std_config_t* standard){
  ++initAttempts;
  assert(allocated==selectedQueue && rx->config.dma_frame_num==256);
  if(rx->config.dma_desc_num>maxDescriptors)return ESP_ERR_NO_MEM;
  return i2s_channel_init_std_mode(rx,standard);
}
uint32_t inputLimit=0;
constexpr uint32_t warmup=am1audio::sampleRate/10;

StreamBufferHandle_t allocateQueue(size_t bytes,int trigger){
  if(bytes>largestQueue)return nullptr;
  auto queue=xStreamBufferCreate(bytes,trigger);
  if(queue)selectedQueue=bytes;
  return queue;
}

int32_t rawSample(uint32_t frame){
  // Include button clicks at both edges, around an ordinary speech-level tone.
  if(frame==warmup+10 || frame+20==inputLimit)return std::numeric_limits<int32_t>::max();
  return int32_t(1200*std::sin(2*3.141592653589793*440*frame/am1audio::sampleRate))*65536;
}

esp_err_t readFixture(i2s_chan_handle_t rx,void* data,size_t bytes,size_t* read,int timeout){
  assert(rx->enabled && timeout==20);
  delay(1);
  const size_t block=rx->position%512==0?bytes/8:bytes/16;
  const size_t frames=std::min(block,size_t(inputLimit-rx->position));
  auto pcm=static_cast<int32_t*>(data);
  for(size_t i=0;i<frames;i++){
    pcm[2*i]=rawSample(rx->position++);
    pcm[2*i+1]=0;
  }
  *read=frames*8;
  return frames?ESP_OK:ESP_ERR_TIMEOUT;
}
}

#include "../../Catalog.h"
namespace am1store {
const char* unknownPath="";
PathState fixturePathState(const char* path){
  return !strcmp(path,unknownPath)?PathState::Unknown:messagePathState(path);
}
}

// Exercise the production recorder with deterministic I2S input and heap limits.
#define messagePathState fixturePathState
#define xStreamBufferCreate allocateQueue
#define i2s_channel_read readFixture
#define i2s_channel_init_std_mode initFixture
#include "../../MicRecorder.h"
#undef i2s_channel_init_std_mode
#undef i2s_channel_read
#undef xStreamBufferCreate
#undef messagePathState

namespace {
void cleanup(MicRecorder& mic){
  mic.release();
  assert(!mic.readyToStart());
  if(captureThread.joinable())captureThread.join();
  assert(allocated==0 && !currentChannel && !mic.active());
}

void drainTo(MicRecorder& mic,uint32_t frames){
  const uint32_t started=millis();
  while(mic.frames()<frames){assert(mic.service());delay(1);assert(millis()-started<5000);}
}

uint32_t openDelay=0;
void delayCreate(){
  assert(!currentChannel && !captureClock::running);
  delay(openDelay);
}
int reserveId(int id){return id+1;}
bool begin(MicRecorder& mic,int id){
  return mic.prepare(id) && mic.startPrepared();
}
void checkRecording(MicRecorder& mic,int id,size_t budget,size_t limit=0,uint32_t seconds=1){
  const uint32_t saved=seconds*am1audio::sampleRate;
  const uint32_t capture=saved+StreamingWav::trimFrames;
  inputLimit=warmup+capture;
  largestQueue=limit?limit:budget;selectedQueue=initAttempts=0;
  const uint32_t before=millis();
  assert(mic.prepare(id,reserveId) && mic.readyToStart());
  assert(!mic.active() && !currentChannel && millis()-before>=openDelay);
  assert(mic.startPrepared() && !mic.readyToStart() && !mic.startPrepared());
  assert(selectedQueue==budget && !mic.error[0]);
  assert(currentChannel->config.dma_desc_num==(budget==32768?12u:budget==24576?8u:6u));
  drainTo(mic,capture);
  char path[64];
  assert(mic.finalize(path,sizeof(path)) && !mic.clipped && mic.duration()==saved*1000/am1audio::sampleRate);
  assert(mic.recordingId()==id+1);
  const auto& wav=SD.files[path]->bytes;
  am1wav::Info info;
  assert(am1wav::parse(wav.data(),44,wav.size(),info) && info.frames==saved);

  // Compare every saved frame, including the two fades, with the known raw stream.
  am1::MicFilter filter;
  const uint32_t start=warmup+StreamingWav::startTrimFrames;
  const uint32_t fade=am1audio::sampleRate/100;
  for(uint32_t frame=0;frame<inputLimit;++frame){
    bool clipped=false;
    int32_t sample=filter.process(rawSample(frame),board::micGain,clipped);
    if(frame<start || frame>=inputLimit-StreamingWav::endTrimFrames)continue;
    const uint32_t i=frame-start;
    sample=sample*int32_t(std::min({i,info.frames-1-i,fade}))/int32_t(fade);
    assert(int16_t(am1wav::u16(wav.data()+44+i*2))==sample);
  }
  cleanup(mic);
}
}

int main(){
  MicRecorder mic;
  SD.mkdir("/am1-box");
  SD.beforeCreate=delayCreate;
  checkRecording(mic,100,32768);
  checkRecording(mic,101,24576);
  checkRecording(mic,102,16384);

  // Reproduce r13's 1,184 ms exclusive create on the observed internal heap.
  freeDma=75744;largestDma=38900;openDelay=1184;
  checkRecording(mic,170,16384,16384,4);
  openDelay=3000;
  checkRecording(mic,172,24576);
  // Releasing during preparation leaves the previous draft untouched.
  assert(mic.prepare(176) && mic.readyToStart());
  cleanup(mic);
  assert(!mic.startPrepared() && !SD.exists("/am1-box/rec-00000176.wav"));
  openDelay=0;
  freeDma=66780;largestDma=27636;
  checkRecording(mic,121,16384,largestDma);
  assert(initAttempts==1);
  freeDma=128*1024;largestDma=64*1024;
  // Fragmentation can still prevent DMA setup despite the up-front estimate.
  maxDescriptors=6;
  checkRecording(mic,122,16384,32768);
  assert(initAttempts==3);
  maxDescriptors=4;initAttempts=0;
  assert(!begin(mic,151) && initAttempts==3 && !strcmp(mic.error,"Mic setup failed"));
  cleanup(mic);maxDescriptors=12;
  failStage=2;initAttempts=0;
  assert(!begin(mic,124) && initAttempts==1 && !strcmp(mic.error,"Mic setup failed"));
  cleanup(mic);failStage=0;

  largestQueue=8192;
  assert(!begin(mic,150) && !strcmp(mic.error,"Audio memory low"));
  cleanup(mic);

  largestQueue=16384;
  const uint32_t shortCapture=am1audio::minFrames+StreamingWav::trimFrames-1;
  inputLimit=warmup+shortCapture;
  assert(mic.prepare(140,reserveId) && mic.startPrepared());drainTo(mic,shortCapture);
  char path[64];
  assert(!mic.finalize(path,sizeof(path)) && !strcmp(mic.error,"Too short; try again"));
  cleanup(mic);

  assert(SD.exists("/am1-box/rec-00000141.wav.part") && !SD.exists("/am1-box/rec-00000141.wav"));

  StreamingWav direct;
  const char* part="/am1-box/rec-00000141.wav.part";
  const char* saved="/am1-box/rec-00000101.wav";
  const auto orphan=SD.files.at(part)->bytes,original=SD.files.at(saved)->bytes;
  assert(!direct.begin(101) && !direct.begin(141));
  for(const char* unknown:{"/am1-box/rec-00000180.wav","/am1-box/rec-00000180.wav.part"}){
    am1store::unknownPath=unknown;
    assert(!direct.begin(180) && !strcmp(direct.error,"Audio name in use"));
  }
  am1store::unknownPath="";
  // A stale reservation skips both probes but exclusive create must fail.
  const auto reads=readOperations;
  assert(!mic.prepare(140,reserveId) && !strcmp(mic.error,"Cannot save audio"));
  cleanup(mic);
  assert(readOperations==reads+1 && SD.files.at(part)->bytes==orphan);
  // A stale destination must also survive the final FAT rename.
  inputLimit=warmup+am1audio::minFrames+StreamingWav::trimFrames;
  assert(mic.prepare(100,reserveId) && mic.startPrepared());
  drainTo(mic,inputLimit-warmup);
  assert(!mic.finalize(path,sizeof(path)) && !strcmp(mic.error,"WAV finalize failed"));
  cleanup(mic);
  assert(SD.files.at(saved)->bytes==original);

  SD.failCreate=true;
  assert(!mic.prepare(145) && !strcmp(mic.error,"Cannot save audio"));
  cleanup(mic);SD.failCreate=false;
  assert(!SD.exists("/am1-box/rec-00000145.wav.part"));

  writeBudget=10;
  assert(!mic.prepare(142) && !strcmp(mic.error,"Audio save failed"));
  cleanup(mic);writeBudget=-1;
  assert(SD.files.at("/am1-box/rec-00000142.wav.part")->bytes.size()==10);
  assert(!mic.prepare(142) && !strcmp(mic.error,"Audio name in use"));
  cleanup(mic);
  checkRecording(mic,143,16384);

  // A stall beyond the smaller queue fails instead of saving missing samples.
  inputLimit=warmup+2*am1audio::sampleRate;
  assert(begin(mic,105));delay(500);
  assert(!mic.service() && !mic.finalize(path,sizeof(path)));
  cleanup(mic);

  failTask=true;
  assert(!begin(mic,106));cleanup(mic);failTask=false;
  for(int stage=1;stage<=4;stage++){
    failStage=stage;assert(!begin(mic,110+stage));cleanup(mic);
  }
  failStage=0;
  checkRecording(mic,160,32768);
  std::cout<<"Recorder slow open before capture, release, retry, both trims, exact PCM, overflow and restart recovery passed\n";
}
