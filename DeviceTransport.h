#pragma once
#include "AppEndpoint.h"
#if defined(ARDUINO_ARCH_ESP32)
#include <esp_heap_caps.h>
#endif
#include <esp_tls.h>
#include <esp_crt_bundle.h>
#include <ctime>
#include <cstring>
#include <cerrno>
// ESP-TLS async handshake and nonblocking I/O. Audio/SD stays on the main
// thread; only one device-server connection is active at a time on the no-PSRAM S3.
class DeviceTransport {
  esp_tls_t* tls=nullptr;
  esp_tls_cfg_t config={};
  // Keep the shared workspace in zero-initialized RAM. begin validates port 443.
  char host[128]={};int port=0;
  int lastIO=0;
  int result(ssize_t n){
    lastIO=int(n);
    if(n==ESP_TLS_ERR_SSL_WANT_READ || n==ESP_TLS_ERR_SSL_WANT_WRITE){errno=EAGAIN;return -1;}
    if(n<0)errno=EIO;return int(n);
  }
public:
  DeviceTransport()=default;
  DeviceTransport(const DeviceTransport&)=delete;
  DeviceTransport& operator=(const DeviceTransport&)=delete;
  int lastResult() const {return lastIO;}
  static bool waiting(){return errno==EAGAIN || errno==EWOULDBLOCK || errno==EINPROGRESS;}
  ~DeviceTransport(){close();}
  // Read once, immediately before discarding a failed connection.
  int takeError(int& tlsCode) {
    tlsCode=0;
#if defined(ARDUINO_ARCH_ESP32)
    esp_tls_error_handle_t handle=nullptr;
    if(tls && esp_tls_get_error_handle(tls,&handle)==ESP_OK && handle)
      return esp_tls_get_and_clear_last_error(handle,&tlsCode,nullptr);
#endif
    return 0;
  }
  template<class Logger>
  void logFailure(Logger& log,const char* source,const char* stage) {
    int tlsCode=0;
    const int espCode=takeError(tlsCode);
    unsigned freeRam=0,largest=0;
#if defined(ARDUINO_ARCH_ESP32)
    constexpr uint32_t caps=MALLOC_CAP_INTERNAL|MALLOC_CAP_8BIT;
    freeRam=heap_caps_get_free_size(caps);
    largest=heap_caps_get_largest_free_block(caps);
#endif
    log.printf("[%s] stage=%s clock=%s esp=0x%x tls=%d io=%d free=%u largest=%u\n",
      source,stage,time(nullptr)>=am1app::kValidClock?"ready":"waiting",
      unsigned(espCode),tlsCode,lastIO,freeRam,largest);
  }
  void close(){if(tls){esp_tls_conn_destroy(tls);tls=nullptr;}}
  bool begin(const char* hostname,int targetPort){
    close();lastIO=0;
    if(targetPort!=443 || !hostname[0] || strlen(hostname)>=sizeof(host) || time(nullptr)<am1app::kValidClock)return false;
    strcpy(host,hostname);port=targetPort;config={};config.non_block=true;config.timeout_ms=15000;
    config.crt_bundle_attach=esp_crt_bundle_attach; // Full trusted-root bundle from ESP32 core.
    // Hostname/SNI and certificate verification remain enabled.
    tls=esp_tls_init();return tls!=nullptr;
  }
  int connect(){return tls?esp_tls_conn_new_async(host,strlen(host),port,&config,tls):-1;}
  int write(const void* data,size_t n){if(!tls){errno=EIO;return -1;}return result(esp_tls_conn_write(tls,data,n));}
  int read(void* data,size_t n){if(!tls){errno=EIO;return -1;}return result(esp_tls_conn_read(tls,data,n));}
};
