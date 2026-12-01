#pragma once
#include <driver/i2s_std.h>
#include <freertos/FreeRTOS.h>
#include <freertos/portmacro.h>
#include <esp_attr.h>
#include <esp_err.h>
#include "BoardConfig.h"
#include "MessageAlert.h"
#include "ControlSound.h"

// Shares I2S0 with the existing speaker player and recorder. The controller
// starts this only when both are idle and stops it before any local audio input.
// Keep this object's callback context in internal DRAM, like SdPlayer.
class NotificationSound {
  i2s_chan_handle_t tx=nullptr;
  bool running=false;
  portMUX_TYPE counterMux=portMUX_INITIALIZER_UNLOCKED;
  uint32_t played=0,generated=0,started=0;
  int volume=0;
  am1sound::Kind kind=am1sound::Kind::Alert;
  int16_t stereo[512];
  size_t offset=0;
  static bool IRAM_ATTR sent(i2s_chan_handle_t,i2s_event_data_t* event,void* user){
    auto* self=static_cast<NotificationSound*>(user);
    portENTER_CRITICAL_ISR(&self->counterMux);self->played+=event->size/4;portEXIT_CRITICAL_ISR(&self->counterMux);
    return false;
  }
  void fill(){
    for(int i=0;i<256;i++){
      int16_t pcm=am1sound::sample(kind,generated,volume);
      stereo[i*2]=stereo[i*2+1]=pcm;++generated;
    }
    offset=0;
  }
  bool fail(const char* reason){Serial.println(reason);stop();return false;}
public:
  bool active() const{return running;}
  void stop(){
    if(tx){if(running)i2s_channel_disable(tx);i2s_del_channel(tx);tx=nullptr;}
    running=false;offset=sizeof(stereo);
  }
  bool begin(int percent,uint32_t now,am1sound::Kind sound=am1sound::Kind::Alert){
    stop();if(percent<=0)return false;kind=sound;volume=std::min(100,percent);played=generated=0;started=now;
    i2s_chan_config_t config=I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0,I2S_ROLE_MASTER);
    config.dma_desc_num=6;config.dma_frame_num=256;config.auto_clear=true;
    if(i2s_new_channel(&config,&tx,nullptr)!=ESP_OK)return fail("Notification audio allocation failed");
    i2s_std_config_t settings={};
    settings.clk_cfg=I2S_STD_CLK_DEFAULT_CONFIG(am1alert::sampleRate);
    settings.slot_cfg=I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,I2S_SLOT_MODE_STEREO);
    settings.gpio_cfg.mclk=I2S_GPIO_UNUSED;settings.gpio_cfg.bclk=gpio_num_t(board::bclk);
    settings.gpio_cfg.ws=gpio_num_t(board::lrclk);settings.gpio_cfg.dout=gpio_num_t(board::speakerData);settings.gpio_cfg.din=I2S_GPIO_UNUSED;
    if(i2s_channel_init_std_mode(tx,&settings)!=ESP_OK)return fail("Notification audio init failed");
    i2s_event_callbacks_t callbacks={};callbacks.on_sent=sent;
    if(i2s_channel_register_event_callback(tx,&callbacks,this)!=ESP_OK)return fail("Notification callback failed");
    for(int i=0;i<6;i++){
      fill();size_t loaded=0;
      if(i2s_channel_preload_data(tx,stereo,sizeof(stereo),&loaded)!=ESP_OK || loaded!=sizeof(stereo))return fail("Notification preload failed");
    }
    offset=sizeof(stereo);
    if(i2s_channel_enable(tx)!=ESP_OK)return fail("Notification start failed");
    running=true;return true;
  }
  void service(uint32_t now){
    if(!running)return;
    portENTER_CRITICAL(&counterMux);uint32_t completed=played;portEXIT_CRITICAL(&counterMux);
    const uint32_t timeout=kind==am1sound::Kind::Alert?3000:150;
    if(completed>=am1sound::frames(kind) || now-started>timeout){stop();return;}
    if(offset==sizeof(stereo))fill();
    size_t accepted=0;
    esp_err_t result=i2s_channel_write(tx,reinterpret_cast<uint8_t*>(stereo)+offset,sizeof(stereo)-offset,&accepted,0);
    offset+=accepted;
    if(result!=ESP_OK && result!=ESP_ERR_TIMEOUT)fail("Notification output failed");
  }
};
