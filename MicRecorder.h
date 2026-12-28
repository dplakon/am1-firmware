#pragma once
#include <driver/i2s_std.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/stream_buffer.h>
#include <freertos/portmacro.h>
#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <cmath>
#include <atomic>
#include "BoardConfig.h"
#include "MicFilter.h"
#include "StreamingWav.h"
// Core 0 drains I2S into a bounded PCM queue while the foreground writes
// SD and updates TFT. During startup only the open task may use SPI.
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
  size_t stageBytes=0;
  int16_t* stage=nullptr;
  size_t staged=0;
  std::atomic<bool> opening{false};
  int audioId=0;
  int (*reserveId)(int)=nullptr;
  const char* openError="";

  void openFile(){
    const uint32_t start=millis();
    if(reserveId)audioId=reserveId(audioId);
    if(audioId<0)openError="Checking IDs; retry";
    else if(!wav.begin(audioId,reserveId!=nullptr))openError=wav.error;
    Serial.printf("[MIC] open id=%d ms=%lu result=%s\n",audioId,
                  (unsigned long)(millis()-start),openError[0]?openError:"ok");
  }
  static void openTask(void* context){
    auto* self=static_cast<MicRecorder*>(context);
    self->openFile();
    self->opening=false; // Publish the file and result after the last SPI access.
    vTaskDelete(nullptr);
  }
  void freeStage(){
    heap_caps_free(stage);stage=nullptr;stageBytes=staged=0;
  }
  bool flushStage(){
    if(openError[0]){error=openError;return false;}
    if(!stage)return true;
    const bool ok=!staged || wav.append(stage,staged/2);
    freeStage();
    if(!ok)error=wav.error;
    return ok;
  }
  bool stageAudio(){
    const size_t available=xStreamBufferBytesAvailable(queue);
    if(available<=endTrimBytes || staged==stageBytes)return true;
    // When full, leave subsequent PCM in the FIFO, including the end trim.
    const size_t wanted=std::min(stageBytes-staged,available-endTrimBytes);
    staged+=xStreamBufferReceive(queue,stage+staged/2,wanted,0);
    if(staged%2){error="Mic buffer error";return false;}
    return true;
  }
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
  bool openingFile() const{return opening.load();}
  int recordingId() const{return audioId;} // Read only after stop joins the opener.
  bool active() const{return running;}
  uint32_t frames(){portENTER_CRITICAL(&mux);uint32_t n=captured;portEXIT_CRITICAL(&mux);return n;}
  bool full(){return frames()>=StreamingWav::maxInputFrames;}
  uint32_t duration(){return uint64_t(StreamingWav::savedFrames(frames()))*1000/board::captureRate;}
  bool lostAudio(){
    if(!openingFile() && openError[0]){error=openError;return true;}
    return !status();
  }
  void stop(){
    portENTER_CRITICAL(&mux);stopRequested=true;acceptOverrun=false;portEXIT_CRITICAL(&mux);
    for(;;){portENTER_CRITICAL(&mux);bool done=workerDone;portEXIT_CRITICAL(&mux);if(done)break;delay(1);}
    if(rx){if(running)i2s_channel_disable(rx);i2s_del_channel(rx);rx=nullptr;}
    running=false;
    while(openingFile())delay(1);
    pinMode(board::speakerData,OUTPUT);digitalWrite(board::speakerData,LOW);
  }
private:
  struct Buffers {size_t queueBytes,descriptors;};
  static constexpr size_t dmaFrames=256,taskBytes=6144;
  static constexpr uint32_t dmaCaps=MALLOC_CAP_INTERNAL|MALLOC_CAP_DMA;
  void releaseCapture(){
    stop();
    if(queue){vStreamBufferDelete(queue);queue=nullptr;}
  }
  esp_err_t startCapture(Buffers buffers){
    stopRequested=overflow=false;
    queue=xStreamBufferCreate(buffers.queueBytes,1);
    if(!queue){error="Audio memory low";return ESP_ERR_NO_MEM;}
    i2s_chan_config_t config=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0,I2S_ROLE_MASTER);
    config.dma_desc_num=buffers.descriptors;config.dma_frame_num=dmaFrames;
    esp_err_t result=i2s_new_channel(&config,nullptr,&rx);
    if(result!=ESP_OK){error="Mic channel failed";return result;}
    i2s_std_config_t standard={};standard.clk_cfg=I2S_STD_CLK_DEFAULT_CONFIG(board::captureRate);
    standard.slot_cfg=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,I2S_SLOT_MODE_STEREO);
    standard.gpio_cfg.mclk=I2S_GPIO_UNUSED;standard.gpio_cfg.bclk=gpio_num_t(board::bclk);
    standard.gpio_cfg.ws=gpio_num_t(board::lrclk);standard.gpio_cfg.dout=I2S_GPIO_UNUSED;standard.gpio_cfg.din=gpio_num_t(board::micData);
    result=i2s_channel_init_std_mode(rx,&standard);
    if(result!=ESP_OK){error="Mic setup failed";return result;}
    i2s_event_callbacks_t callbacks={};callbacks.on_recv_q_ovf=overrun;
    result=i2s_channel_register_event_callback(rx,&callbacks,this);
    if(result!=ESP_OK){error="Mic callback failed";return result;}
    acceptOverrun=true;
    result=i2s_channel_enable(rx);
    if(result!=ESP_OK){error="Mic start failed";return result;}
    running=true;workerDone=false;
    if(xTaskCreatePinnedToCore(captureTask,"am1-mic",taskBytes,this,3,nullptr,0)!=pdPASS){
      workerDone=true;error="Mic task failed";return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
  }
  esp_err_t startMic(){
    // Budget the contiguous SD queue together with the stereo 32-bit DMA
    // buffers and worker stack. Keep headroom for driver overhead and Wi-Fi.
    constexpr Buffers profiles[]={{32768,12},{24576,8},{16384,6}};
    const size_t reserve=taskBytes+24*1024+(stage?taskBytes:0);
    for(auto buffers:profiles){
      const size_t dmaBytes=buffers.descriptors*dmaFrames*2*sizeof(int32_t);
      if(buffers.queueBytes>16384 && (heap_caps_get_free_size(dmaCaps)<buffers.queueBytes+dmaBytes+reserve ||
         heap_caps_get_largest_free_block(dmaCaps)<buffers.queueBytes))continue;
      const esp_err_t result=startCapture(buffers);
      if(result==ESP_OK){
        error="";
        Serial.printf("[MIC] started queue=%u DMA=%u bytes\n",unsigned(buffers.queueBytes),unsigned(dmaBytes));
        return ESP_OK;
      }
      Serial.printf("[MIC] %s: %s (0x%x) queue=%u DMA=%u free DMA=%u largest=%u bytes\n",
        error,esp_err_to_name(result),unsigned(result),unsigned(buffers.queueBytes),unsigned(dmaBytes),
        unsigned(heap_caps_get_free_size(dmaCaps)),unsigned(heap_caps_get_largest_free_block(dmaCaps)));
      // No worker started on failure.
      releaseCapture();
      if(result!=ESP_ERR_NO_MEM)return result;
    }
    return ESP_ERR_NO_MEM;
  }
public:
  void release(){releaseCapture();freeStage();wav.abort();}
  // A successful reservation must confirm both names missing (Storage::unusedId).
  bool begin(int id,int (*reserve)(int)=nullptr){
    release();error=openError="";captured=0;level=peakLevel=workerLevel=workerPeak=0;
    clipped=workerClipped=false;workerError="";workerDone=true;
    audioId=id;reserveId=reserve;
    // Minimum FIFO, six stereo DMA blocks, both stacks and 16 KiB
    // for driver, filesystem and network overhead. Only foreground PCM
    // can live in PSRAM. DMA and task stacks still need internal memory.
    constexpr size_t reserveBytes=16384+6*dmaFrames*2*sizeof(int32_t)+2*taskBytes+16384;
    constexpr size_t tiers[]={24576,16384,12288};
    const size_t freeBytes=heap_caps_get_free_size(dmaCaps);
    const size_t largest=heap_caps_get_largest_free_block(dmaCaps);
    constexpr uint32_t external=MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT;
    constexpr uint32_t internal=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    bool psram=false;
    if(freeBytes>=reserveBytes && largest>=16384){
      const size_t externalBlock=heap_caps_get_largest_free_block(external);
      for(size_t bytes:tiers){
        if(bytes<=externalBlock)
          stage=static_cast<int16_t*>(heap_caps_malloc(bytes,external));
        psram=stage!=nullptr;
        if(!stage && freeBytes>=reserveBytes+bytes && largest>=bytes)
          stage=static_cast<int16_t*>(heap_caps_malloc(bytes,internal));
        if(stage){stageBytes=bytes;break;}
      }
    }
    if(stage){
      const auto result=startMic();
      if(result==ESP_OK){
        opening=true;
        if(xTaskCreatePinnedToCore(openTask,"am1-open",taskBytes,this,2,nullptr,0)==pdPASS){
          Serial.printf("[MIC] async stage=%u free=%u largest=%u memory=%s\n",
                        unsigned(stageBytes),unsigned(freeBytes),unsigned(largest),psram?"PSRAM":"internal");
          return true;
        }
        opening=false;
        releaseCapture();
        captured=0;workerError="";workerLevel=workerPeak=0;workerClipped=false;
      }
      freeStage();
      if(result!=ESP_OK && result!=ESP_ERR_NO_MEM)return false;
    }
    Serial.printf("[MIC] sync fallback: startup RAM or task unavailable free=%u largest=%u\n",
                  unsigned(heap_caps_get_free_size(dmaCaps)),unsigned(heap_caps_get_largest_free_block(dmaCaps)));
    openFile();
    if(openError[0]){error=openError;return false;}
    if(startMic()==ESP_OK)return true;
    wav.abort();return false;
  }
  bool service(){
    if(!running)return true;
    if(!status())return false;
    if(openingFile())return stageAudio();
    if(!flushStage())return false;
    for(int block=0;block<4 && xStreamBufferBytesAvailable(queue)>endTrimBytes;block++)if(!drain())return false;
    return status();
  }
  bool finalize(char* path,size_t size){
    stop();if(lostAudio())return false;
    if(duration()<500){error="Too short; try again";return false;}
    if(!flushStage())return false;
    while(xStreamBufferBytesAvailable(queue)>endTrimBytes)if(!drain())return false;
    if(xStreamBufferBytesAvailable(queue)!=endTrimBytes || wav.frames()+StreamingWav::endTrimFrames!=frames()){
      error="Recording incomplete";return false;
    }
    if(!wav.finish(path,size)){error=wav.error;return false;}
    clipped=wav.clipped;return true;
  }
};
