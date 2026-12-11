#pragma once
// One shared I2S port. A test advances the speaker by one DMA descriptor per tick.
#include <Arduino.h>
#include <esp_err.h>
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <deque>
#include <vector>

using gpio_num_t = int;
constexpr int I2S_NUM_0 = 0, I2S_ROLE_MASTER = 0, I2S_GPIO_UNUSED = -1;
constexpr int I2S_DATA_BIT_WIDTH_16BIT = 16, I2S_DATA_BIT_WIDTH_32BIT = 32, I2S_SLOT_MODE_STEREO = 2;
struct i2s_chan_config_t {
  size_t dma_desc_num = 0, dma_frame_num = 0;
  bool auto_clear = false;
};
struct i2s_std_config_t {
  struct Clock { uint32_t sample_rate_hz; } clk_cfg;
  struct Slot { int data_bit_width, slot_mode; } slot_cfg;
  struct { gpio_num_t mclk, bclk, ws, dout, din; } gpio_cfg;
};
inline i2s_chan_config_t I2S_CHANNEL_DEFAULT_CONFIG(int, int) { return {}; }
inline i2s_std_config_t::Clock I2S_STD_CLK_DEFAULT_CONFIG(uint32_t rate) { return {rate}; }
inline i2s_std_config_t::Slot I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(int bits, int slots) { return {bits, slots}; }

struct FakeAudioChannel;
using i2s_chan_handle_t = FakeAudioChannel*;
struct i2s_event_data_t { size_t size; };
using AudioCallback = bool (*)(i2s_chan_handle_t, i2s_event_data_t*, void*);
struct i2s_event_callbacks_t { AudioCallback on_sent, on_recv_q_ovf; };
struct FakeAudioChannel {
  i2s_chan_config_t config;
  bool transmit, enabled = false;
  uint32_t position = 0; // RX frame cursor for the test's microphone fixture.
  size_t descriptorBytes = 0;
  i2s_event_callbacks_t callbacks{};
  void* context = nullptr;
  std::deque<uint8_t> queued{};
};
inline i2s_chan_handle_t currentChannel = nullptr;
inline uint32_t configuredRate = 0;
inline int failStage = 0, underflows = 0;
inline std::vector<uint8_t> playedAudio;

// Firmware logs setup failures on the Arduino serial port.
struct FakeAudioSerial {
  void println(const char*) {}
  void printf(const char*, ...) {}
};
inline FakeAudioSerial Serial;

inline esp_err_t i2s_new_channel(const i2s_chan_config_t* config, i2s_chan_handle_t* tx, i2s_chan_handle_t* rx) {
  assert(bool(tx) != bool(rx) && "expected one I2S direction");
  if (failStage == 1 || currentChannel) return ESP_FAIL;
  currentChannel = new FakeAudioChannel{*config, tx != nullptr};
  *(tx ? tx : rx) = currentChannel;
  configuredRate = 0;
  underflows = 0;
  playedAudio.clear();
  return ESP_OK;
}

inline esp_err_t i2s_channel_init_std_mode(i2s_chan_handle_t channel, const i2s_std_config_t* standard) {
  if (failStage == 2) return ESP_FAIL;
  configuredRate = standard->clk_cfg.sample_rate_hz;
  const auto slot = standard->slot_cfg;
  channel->descriptorBytes = channel->config.dma_frame_num * slot.slot_mode * slot.data_bit_width / 8;
  return ESP_OK;
}

inline esp_err_t i2s_channel_register_event_callback(i2s_chan_handle_t channel, const i2s_event_callbacks_t* callbacks, void* context) {
  if (failStage == 3) return ESP_FAIL;
  channel->callbacks = *callbacks;
  channel->context = context;
  return ESP_OK;
}

inline size_t queueAudioBytes(i2s_chan_handle_t channel, const void* data, size_t bytes) {
  const size_t capacity = channel->config.dma_desc_num * channel->descriptorBytes;
  const size_t accepted = std::min(bytes, capacity - channel->queued.size());
  const auto* first = static_cast<const uint8_t*>(data);
  channel->queued.insert(channel->queued.end(), first, first + accepted);
  return accepted;
}

inline esp_err_t i2s_channel_preload_data(i2s_chan_handle_t channel, const void* data, size_t bytes, size_t* loaded) {
  assert(channel->transmit && !channel->enabled);
  *loaded = 0;
  if (failStage == 4) return ESP_FAIL;
  *loaded = queueAudioBytes(channel, data, bytes);
  return ESP_OK;
}

inline esp_err_t i2s_channel_enable(i2s_chan_handle_t channel) {
  // RX skips the TX preload stage.
  if (failStage == (channel->transmit ? 5 : 4)) return ESP_FAIL;
  channel->enabled = true;
  return ESP_OK;
}

inline esp_err_t i2s_channel_write(i2s_chan_handle_t channel, const void* data, size_t bytes, size_t* written, int timeout) {
  assert(channel->transmit && channel->enabled && timeout == 0);
  *written = 0;
  if (failStage == 6) return ESP_FAIL;
  // Short writes exercise the firmware's retry offset even when space is available.
  *written = queueAudioBytes(channel, data, std::min(bytes, channel->descriptorBytes / 2));
  return *written == bytes ? ESP_OK : ESP_ERR_TIMEOUT;
}

inline void dmaTick() {
  auto* channel = currentChannel;
  assert(channel && channel->transmit && channel->enabled);
  const size_t bytes = std::min(channel->descriptorBytes, channel->queued.size());
  auto end = channel->queued.begin() + bytes;
  playedAudio.insert(playedAudio.end(), channel->queued.begin(), end);
  channel->queued.erase(channel->queued.begin(), end);
  if (bytes < channel->descriptorBytes) {
    ++underflows;
    playedAudio.insert(playedAudio.end(), channel->descriptorBytes - bytes, 0);
  }
  i2s_event_data_t event{channel->descriptorBytes};
  if (channel->callbacks.on_sent) channel->callbacks.on_sent(channel, &event, channel->context);
}

inline esp_err_t i2s_channel_disable(i2s_chan_handle_t channel) {
  channel->enabled = false;
  return ESP_OK;
}

inline esp_err_t i2s_del_channel(i2s_chan_handle_t channel) {
  assert(channel == currentChannel && !channel->enabled);
  delete channel;
  currentChannel = nullptr;
  return ESP_OK;
}
