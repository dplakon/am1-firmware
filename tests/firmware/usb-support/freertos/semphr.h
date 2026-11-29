#pragma once
#include <mutex>
using SemaphoreHandle_t=std::mutex*;
inline SemaphoreHandle_t xSemaphoreCreateMutex(){static std::mutex mutex;return &mutex;}
inline int xSemaphoreTake(SemaphoreHandle_t m,unsigned){m->lock();return 1;}
inline void xSemaphoreGive(SemaphoreHandle_t m){m->unlock();}
