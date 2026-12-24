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

// Exercise the production recorder with deterministic I2S input and heap limits.
#define xStreamBufferCreate allocateQueue
#define i2s_channel_read readFixture
#define i2s_channel_init_std_mode initFixture
#include "../../MicRecorder.h"
#undef i2s_channel_init_std_mode
#undef i2s_channel_read
#undef xStreamBufferCreate

namespace {
void cleanup(MicRecorder& mic){
  mic.release();
  if(captureThread.joinable())captureThread.join();
  assert(allocated==0 && !currentChannel && !mic.active());
}

void drainTo(MicRecorder& mic,uint32_t frames){
  const uint32_t started=millis();
  while(mic.frames()<frames){assert(mic.service());delay(1);assert(millis()-started<5000);}
}

void checkRecording(MicRecorder& mic,int id,size_t budget,size_t limit=0){
  const uint32_t capture=am1audio::sampleRate+StreamingWav::trimFrames;
  inputLimit=warmup+capture;
  largestQueue=limit?limit:budget;selectedQueue=initAttempts=0;
  assert(mic.begin(id) && selectedQueue==budget && !mic.error[0]);
  assert(currentChannel->config.dma_desc_num==(budget==32768?12u:budget==24576?8u:6u));
  drainTo(mic,capture);
  char path[64];
  assert(mic.finalize(path,sizeof(path)) && !mic.clipped && mic.duration()==1000);
  const auto& wav=SD.files[path]->bytes;
  am1wav::Info info;
  assert(am1wav::parse(wav.data(),44,wav.size(),info) && info.frames==am1audio::sampleRate);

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
  checkRecording(mic,100,32768);
  checkRecording(mic,101,24576);
  checkRecording(mic,102,16384);

  // A 24 KiB queue alone fits the reported Feather heap, but leaves little
  // room for DMA and the worker. Start small without a failed driver call.
  freeDma=66780;largestDma=27636;
  checkRecording(mic,121,16384,largestDma);
  assert(initAttempts==1);
  freeDma=128*1024;largestDma=64*1024;
  // Fragmentation can still prevent DMA setup despite the up-front estimate.
  maxDescriptors=6;
  checkRecording(mic,122,16384,32768);
  assert(initAttempts==3);
  maxDescriptors=4;initAttempts=0;
  assert(!mic.begin(123) && initAttempts==3 && !strcmp(mic.error,"Mic setup failed"));
  cleanup(mic);maxDescriptors=12;
  failStage=2;initAttempts=0;
  assert(!mic.begin(124) && initAttempts==1 && !strcmp(mic.error,"Mic setup failed"));
  cleanup(mic);failStage=0;

  largestQueue=8192;
  assert(!mic.begin(103) && !strcmp(mic.error,"Audio memory low"));
  cleanup(mic);

  largestQueue=16384;
  const uint32_t shortCapture=am1audio::minFrames+StreamingWav::trimFrames-1;
  inputLimit=warmup+shortCapture;
  assert(mic.begin(104));drainTo(mic,shortCapture);
  char path[64];
  assert(!mic.finalize(path,sizeof(path)) && !strcmp(mic.error,"Too short; try again"));
  cleanup(mic);

  // A stall beyond the smaller queue fails instead of saving missing samples.
  inputLimit=warmup+2*am1audio::sampleRate;
  assert(mic.begin(105));delay(500);
  assert(!mic.service() && !mic.finalize(path,sizeof(path)));
  cleanup(mic);

  failTask=true;
  assert(!mic.begin(106));cleanup(mic);failTask=false;
  for(int stage=1;stage<=4;stage++){
    failStage=stage;assert(!mic.begin(110+stage));cleanup(mic);
  }
  failStage=0;
  checkRecording(mic,120,32768);
  std::cout<<"Recorder queue allocation fallback, both trims, exact PCM, overflow and restart recovery passed\n";
}
