#pragma once
#include <mutex>

// Use the same lock on the task and ISR sides of a shared audio counter.
using portMUX_TYPE = std::mutex;
#define portMUX_INITIALIZER_UNLOCKED {}
inline void portENTER_CRITICAL(portMUX_TYPE* mux) { mux->lock(); }
inline void portEXIT_CRITICAL(portMUX_TYPE* mux) { mux->unlock(); }
inline void portENTER_CRITICAL_ISR(portMUX_TYPE* mux) { mux->lock(); }
inline void portEXIT_CRITICAL_ISR(portMUX_TYPE* mux) { mux->unlock(); }
