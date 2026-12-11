#pragma once
#include "../../v2-i2s-support/driver/i2s_std.h"

// With no microphone input a timed read expires. The recorder suite substitutes its PCM fixture.
inline esp_err_t i2s_channel_read(i2s_chan_handle_t channel, void*, size_t, size_t* received, int timeout) {
  assert(!channel->transmit && channel->enabled && timeout >= 0);
  delay(timeout);
  *received = 0;
  return ESP_ERR_TIMEOUT;
}
