#pragma once
#include <SD.h>
#include <driver/i2s_std.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
#include <esp_attr.h>
#include <esp_err.h>
#include "Experience.h"
#include "BoardConfig.h"
#include "Wav.h"
#include "VoiceFilter.h"
// Single-threaded SD/display access; DMA clocks audio independently.
class SdPlayer {
  i2s_chan_handle_t tx=nullptr;
  bool running=false;
  File file;
  portMUX_TYPE counterMux=portMUX_INITIALIZER_UNLOCKED;
  uint32_t playedFrames=0;
  uint32_t startFrame=0,totalFrames=0,readFrames=0,sampleRate=8000;
  int messageId=-1;
  int volumePercent=50;
  am1::VoiceFilter voice;
  uint8_t input[2048];
  int16_t stereo[2048];
  size_t pendingBytes=0,pendingOffset=0;
  // ESP32 core enables CONFIG_I2S_ISR_IRAM_SAFE: callback must live in IRAM.
  static bool IRAM_ATTR sent(i2s_chan_handle_t, i2s_event_data_t* event,void* user) {
    auto* player=static_cast<SdPlayer*>(user);
    portENTER_CRITICAL_ISR(&player->counterMux);
    player->playedFrames+=event->size/4;
    portEXIT_CRITICAL_ISR(&player->counterMux);
    return false;
  }
  static uint16_t u16(const uint8_t* p) {return uint16_t(p[0]) | uint16_t(p[1])<<8;}
  static uint32_t u32(const uint8_t* p) {return uint32_t(p[0]) | uint32_t(p[1])<<8 | uint32_t(p[2])<<16 | uint32_t(p[3])<<24;}
  bool fill(size_t frames) {
    size_t real=std::min(uint32_t(frames),totalFrames-readFrames);
    if(real && file.read(input,real*2)!=int(real*2)) return false;
    constexpr float makeupGain=1.12201845f; // +1 dB for gentle playback compression.
    const float outputGain=32768.0f*makeupGain*am1::volumeGainMillionths(volumePercent)/1000000.0f;
    for(size_t i=0;i<frames;i++) {
      int16_t value=0;
      if(i<real){
        const float sample=int16_t(u16(input+i*2))/32768.0f;
        const float processed=voice.process(sample)*outputGain;
        value=int16_t(std::clamp(processed,-32768.0f,32767.0f));
      }
      stereo[i*2]=stereo[i*2+1]=value;
    }
    readFrames+=real;pendingOffset=0;pendingBytes=frames*4;return true;
  }
  void fail(am1::Experience& d,const char* reason) {
    stop();d.playback=am1::Paused;d.notify(reason,millis());Serial.printf("[PLAY] failed: %s\n",reason);
  }
public:
  bool cardOK=false;
  void stop() {
    if(tx) {if(running) i2s_channel_disable(tx);i2s_del_channel(tx);tx=nullptr;}
    running=false;
    file.close();messageId=-1;pendingBytes=pendingOffset=0;
  }
  void progress(am1::Experience& d) {
    if(!tx || d.playback!=am1::Playing)return;
    auto m=d.current();
    if(m && m->id==messageId) {
      portENTER_CRITICAL(&counterMux);
      uint32_t completed=playedFrames;
      portEXIT_CRITICAL(&counterMux);
      uint32_t frames=std::min(totalFrames,startFrame+completed);
      const uint32_t millisPlayed=uint64_t(frames)*1000/sampleRate;
      // A WAV can contain a fractional final millisecond. Wait for those last
      // samples to reach the speaker before marking playback complete.
      if(frames<totalFrames && millisPlayed>=m->duration)return;
      d.audioProgress(millisPlayed,millis(),frames>=totalFrames);
    }
  }
  void service(am1::Experience& d) {
    volumePercent=d.volumePercent;
    // Idle/sleep rendering must not cause an SD history lookup on every loop.
    if(d.playback!=am1::Playing || d.health==am1::Missing){stop();return;}
    auto m=d.current();
    if(!m) {stop();return;}
    if(tx && messageId!=m->id) stop();
    if(!tx) {
      if(!cardOK) {fail(d,"Check SD connection");return;}
      const char* paths[]={"/grandma.wav","/dad.wav","/mia.wav"};
      const char* path=m->path[0]?m->path:paths[m->sample];
      file=SD.open(path,FILE_READ);
      if(!file) {fail(d,"Audio file missing");return;}
      uint8_t h[44];am1wav::Info info;
      if(!am1wav::parse(h,file.read(h,44),file.size(),info)) {
        fail(d,"Invalid audio file");return;
      }
      sampleRate=info.rate;totalFrames=info.frames;
      voice.configure(sampleRate,3,1.5f);
      m->duration=uint64_t(totalFrames)*1000/sampleRate;
      startFrame=std::min(uint32_t(uint64_t(d.position)*sampleRate/1000),totalFrames);readFrames=startFrame;
      if(!file.seek(44+startFrame*2)) {fail(d,"SD seek failed");return;}
      i2s_chan_config_t config=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0,I2S_ROLE_MASTER);
      config.dma_desc_num=12;config.dma_frame_num=256;config.auto_clear=true;
      if(i2s_new_channel(&config,&tx,nullptr)!=ESP_OK) {fail(d,"Audio memory low");return;}
      i2s_std_config_t stdConfig={};
      stdConfig.clk_cfg=I2S_STD_CLK_DEFAULT_CONFIG(sampleRate);
      stdConfig.slot_cfg=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,I2S_SLOT_MODE_STEREO);
      stdConfig.gpio_cfg.mclk=I2S_GPIO_UNUSED;stdConfig.gpio_cfg.bclk=gpio_num_t(board::bclk);
      stdConfig.gpio_cfg.ws=gpio_num_t(board::lrclk);stdConfig.gpio_cfg.dout=gpio_num_t(board::speakerData);stdConfig.gpio_cfg.din=I2S_GPIO_UNUSED;
      if(i2s_channel_init_std_mode(tx,&stdConfig)!=ESP_OK) {fail(d,"Audio init failed");return;}
      i2s_event_callbacks_t callbacks={};callbacks.on_sent=sent;
      esp_err_t callbackResult=i2s_channel_register_event_callback(tx,&callbacks,this);
      if(callbackResult!=ESP_OK) {
        Serial.printf("I2S callback registration: %s (0x%x)\n",esp_err_to_name(callbackResult),unsigned(callbackResult));
        fail(d,"Audio callback error");return;
      }
      playedFrames=0; // Channel disabled: no callbacks can run yet.
      for(int i=0;i<3;i++) {
        if(!fill(1024)) {fail(d,"SD read failed");return;}
        size_t loaded=0;
        if(i2s_channel_preload_data(tx,stereo,pendingBytes,&loaded)!=ESP_OK || loaded!=pendingBytes) {fail(d,"Audio preload failed");return;}
      }
      pendingBytes=pendingOffset=0;messageId=m->id;
      if(i2s_channel_enable(tx)!=ESP_OK) {fail(d,"Audio start failed");return;}
      running=true;
      Serial.printf("[PLAY] audio started volume=%d%%\n",volumePercent);
    }
    if(pendingOffset==pendingBytes && !fill(256)) {fail(d,"SD read failed");return;}
    size_t accepted=0;
    esp_err_t result=i2s_channel_write(tx,((uint8_t*)stereo)+pendingOffset,pendingBytes-pendingOffset,&accepted,0);
    pendingOffset+=accepted;
    if(result!=ESP_OK && result!=ESP_ERR_TIMEOUT) fail(d,"Audio output failed");
  }
};
