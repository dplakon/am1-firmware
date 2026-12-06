#pragma once
#include <driver/i2s_std.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/stream_buffer.h>
#include <freertos/portmacro.h>
#include <esp_attr.h>
#include <cmath>
#include "BoardConfig.h"
#include "MicFilter.h"
#include "StreamingWav.h"
// Core 0 drains I2S into a bounded PCM queue while the foreground writes
// SD and updates TFT. Neither the worker nor its ISR uses SPI or the filesystem.
class MicRecorder {
  static constexpr size_t endTrimBytes=StreamingWav::endTrimFrames*sizeof(int16_t);
  i2s_chan_handle_t rx=nullptr;
  StreamBufferHandle_t queue=nullptr;
  bool running=false;
  portMUX_TYPE mux=portMUX_INITIALIZER_UNLOCKED;
  bool stopRequested=false,workerDone=true,overflow=false,acceptOverrun=false;
  uint32_t captured=0;
  int workerLevel=0,workerPeak=0;
  bool workerClipped=false;
  const char* workerError="";
  int16_t pending[2048];
  StreamingWav wav;
  static bool IRAM_ATTR overrun(i2s_chan_handle_t,i2s_event_data_t*,void* context){
    auto* self=static_cast<MicRecorder*>(context);
    portENTER_CRITICAL_ISR(&self->mux);
    // Frames clocked after an intentional stop or the length limit are unused.
    // Keep the ISR free of large constant literals that require a flash pool.
    if(self->acceptOverrun)self->overflow=true;
    portEXIT_CRITICAL_ISR(&self->mux);return false;
  }
  static void captureTask(void* context){static_cast<MicRecorder*>(context)->capture();}
  void capture(){
    int32_t raw[512];int16_t pcm[256];am1::MicFilter filter;
    uint32_t total=0,discard=board::captureRate/10,lastData=millis();
    int meter=0,peakMeter=0;bool clippedInput=false;const char* failure="";
    while(total<StreamingWav::maxInputFrames){
      portENTER_CRITICAL(&mux);bool done=stopRequested,over=overflow;portEXIT_CRITICAL(&mux);
      if(done)break;
      if(over){failure="Mic overloaded";break;}
      size_t bytes=0;esp_err_t result=i2s_channel_read(rx,raw,sizeof(raw),&bytes,20);
      if(result!=ESP_OK && result!=ESP_ERR_TIMEOUT){failure="Mic read failed";break;}
      if(bytes%8){failure="Mic data error";break;}
      if(!bytes){if(millis()-lastData>1000){failure="Check mic wiring";break;}continue;}
      lastData=millis();size_t count=0;int peak=0;
      for(size_t i=0;i<bytes/8 && total<StreamingWav::maxInputFrames;i++){
        bool sampleClipped=false;int16_t sample=filter.process(raw[2*i],board::micGain,sampleClipped);
        if(discard){--discard;continue;}
        pcm[count++]=sample;++total;clippedInput|=sampleClipped;peak=std::max(peak,std::abs(int(sample)));
      }
      // Nonblocking producer: explicitly fail rather than silently drop audio.
      if(count && xStreamBufferSend(queue,pcm,count*2,0)!=count*2){failure="SD too slow";break;}
      int value=peak?int((20.0f*log10f(float(peak)/32768.0f)+60.0f)*100.0f/60.0f):0;
      value=std::max(0,std::min(100,value));meter=std::max(meter*9/10,value);peakMeter=std::max(peakMeter,value);
      portENTER_CRITICAL(&mux);
      captured=total;workerLevel=meter;workerPeak=peakMeter;workerClipped=clippedInput;
      if(total>=StreamingWav::maxInputFrames)acceptOverrun=false;
      portEXIT_CRITICAL(&mux);
    }
    portENTER_CRITICAL(&mux);workerError=failure;workerDone=true;portEXIT_CRITICAL(&mux);
    vTaskDelete(nullptr); // No more accesses to this object after publishing done.
  }
  bool status(){
    portENTER_CRITICAL(&mux);
    bool over=overflow;const char* failure=workerError;
    level=workerLevel;peakLevel=workerPeak;clipped=workerClipped;
    portEXIT_CRITICAL(&mux);
    if(over){error="Mic overloaded";return false;}
    if(failure[0]){error=failure;return false;}return true;
  }
  bool drain(){
    const size_t available=xStreamBufferBytesAvailable(queue);
    // Leave the newest 75 ms in the queue. Only the producer can add bytes,
    // so this snapshot is a safe bound on how much the sole reader can remove.
    if(available<=endTrimBytes)return true;
    const size_t wanted=std::min(sizeof(pending),available-endTrimBytes);
    size_t bytes=xStreamBufferReceive(queue,pending,wanted,0);
    if(bytes%2){error="Mic buffer error";return false;}
    if(bytes && !wav.append(pending,bytes/2)){error=wav.error;return false;}return true;
  }
public:
  static constexpr uint32_t maxFrames=board::captureRate*board::captureSeconds;
  const char* error="";
  int level=0,peakLevel=0;bool clipped=false;
  bool active() const{return running;}
  uint32_t frames(){portENTER_CRITICAL(&mux);uint32_t n=captured;portEXIT_CRITICAL(&mux);return n;}
  bool full(){return frames()>=StreamingWav::maxInputFrames;}
  uint32_t duration(){return uint64_t(StreamingWav::savedFrames(frames()))*1000/board::captureRate;}
  bool lostAudio(){return !status();}
  void stop(){
    portENTER_CRITICAL(&mux);stopRequested=true;acceptOverrun=false;portEXIT_CRITICAL(&mux);
    for(;;){portENTER_CRITICAL(&mux);bool done=workerDone;portEXIT_CRITICAL(&mux);if(done)break;delay(1);}
    if(rx){if(running)i2s_channel_disable(rx);i2s_del_channel(rx);rx=nullptr;}
    running=false;
    pinMode(board::speakerData,OUTPUT);digitalWrite(board::speakerData,LOW);
  }
  void release(){stop();if(queue){vStreamBufferDelete(queue);queue=nullptr;}wav.abort();}
  bool begin(int id){
    release();error="";captured=0;level=peakLevel=workerLevel=workerPeak=0;clipped=workerClipped=false;
    stopRequested=overflow=false;workerError="";workerDone=true;
    if(!wav.begin(id)){error=wav.error;return false;}
    // Maintain a large SD-stall buffer when possible; a fragmented heap may
    // only have a smaller contiguous allocation available on a no-PSRAM S3.
    for(size_t capacity:{32768u,24576u,16384u}){
      queue=xStreamBufferCreate(capacity,1);
      if(queue)break;
    }
    if(!queue){error="Audio memory low";release();return false;}
    i2s_chan_config_t config=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0,I2S_ROLE_MASTER);
    config.dma_desc_num=12;config.dma_frame_num=256;
    if(i2s_new_channel(&config,nullptr,&rx)!=ESP_OK){error="Mic memory low";release();return false;}
    i2s_std_config_t standard={};standard.clk_cfg=I2S_STD_CLK_DEFAULT_CONFIG(board::captureRate);
    standard.slot_cfg=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,I2S_SLOT_MODE_STEREO);
    standard.gpio_cfg.mclk=I2S_GPIO_UNUSED;standard.gpio_cfg.bclk=gpio_num_t(board::bclk);
    standard.gpio_cfg.ws=gpio_num_t(board::lrclk);standard.gpio_cfg.dout=I2S_GPIO_UNUSED;standard.gpio_cfg.din=gpio_num_t(board::micData);
    if(i2s_channel_init_std_mode(rx,&standard)!=ESP_OK){error="Mic setup failed";release();return false;}
    i2s_event_callbacks_t callbacks={};callbacks.on_recv_q_ovf=overrun;
    if(i2s_channel_register_event_callback(rx,&callbacks,this)!=ESP_OK){error="Mic callback failed";release();return false;}
    acceptOverrun=true;
    if(i2s_channel_enable(rx)!=ESP_OK){error="Mic start failed";release();return false;}
    running=true;workerDone=false;
    if(xTaskCreatePinnedToCore(captureTask,"am1-mic",6144,this,3,nullptr,0)!=pdPASS){
      workerDone=true;error="Mic task failed";release();return false;
    }
    return true;
  }
  bool service(){
    if(!running)return true;
    if(!status())return false;
    for(int block=0;block<4 && xStreamBufferBytesAvailable(queue)>endTrimBytes;block++)if(!drain())return false;
    return status();
  }
  bool finalize(char* path,size_t size){
    stop();if(!status())return false;
    if(duration()<500){error="Too short; try again";return false;}
    while(xStreamBufferBytesAvailable(queue)>endTrimBytes)if(!drain())return false;
    if(xStreamBufferBytesAvailable(queue)!=endTrimBytes || wav.frames()+StreamingWav::endTrimFrames!=frames()){
      error="Recording incomplete";return false;
    }
    if(!wav.finish(path,size)){error=wav.error;return false;}
    clipped=wav.clipped;return true;
  }
};
