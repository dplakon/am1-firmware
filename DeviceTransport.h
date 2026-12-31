#pragma once
#include "AppEndpoint.h"
#include "NetworkMemory.h"
#if defined(ARDUINO_ARCH_ESP32)
#include <esp_heap_caps.h>
#endif
#include <atomic>
#include <lwip/dns.h>
#include <lwip/tcpip.h>
#include <esp_tls.h>
#if defined(ARDUINO_ARCH_ESP32)
#include <private_include/esp_tls_private.h>
#endif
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
  // One transport at a time. Never give lwIP a pointer to a connection.
  // The core lock serializes cancellation with callbacks. Publishing zero
  // makes the completed address visible to the main loop without polling a lock.
  inline static uintptr_t generation=0;
  inline static std::atomic<uintptr_t> pending{0};
  inline static char address[16]={};
  uint32_t lookupStarted=0;
  uintptr_t lookup=0;
  int dnsResult=0;

  static void diagnostic(const char* line){
    static uint32_t window=0;
    static unsigned count=0;
    const uint32_t now=millis();
    if(now-window>=1000){window=now;count=0;}
    if(count>=4 || Serial.availableForWrite()<24)return;
    ++count;
    Serial.printf("%s\n",line);
  }
  static void resolved(const char*,const ip_addr_t* ip,void* token){
    if(!token || pending!=reinterpret_cast<uintptr_t>(token))return;
    if(!ip || !ipaddr_ntoa_r(ip,address,sizeof(address)))address[0]=0;
    pending=0;
  }
  bool cancelLookup(){
    if(!lookup || pending!=lookup)return false;
    LOCK_TCPIP_CORE();
    const bool cancelled=pending==lookup;
    if(cancelled)pending=0;
    UNLOCK_TCPIP_CORE();
    return cancelled;
  }
  void startLookup(){
    memory.beginStep("dns");
    diagnostic("[DNS] start");
    lookupStarted=millis();
    if(++generation==0)++generation;
    lookup=generation;
    void* token=reinterpret_cast<void*>(lookup);
    ip_addr_t ip{};
    LOCK_TCPIP_CORE();
    pending=lookup;
    const auto status=dns_gethostbyname_addrtype(host,&ip,resolved,token,LWIP_DNS_ADDRTYPE_IPV4);
    if(status!=ERR_INPROGRESS)resolved(host,status==ERR_OK?&ip:nullptr,token);
    UNLOCK_TCPIP_CORE();
  }
  int resolve(){
    if(dnsResult)return dnsResult;
    if(!lookup)startLookup();
    if(pending){
      if(uint32_t(millis()-lookupStarted)<10000)return 0;
      if(cancelLookup()){
        memory.endStep("dns_timeout");
        diagnostic("[DNS] timeout");
        return dnsResult=-1;
      }
    }
    if(!address[0]){
      memory.endStep("dns_empty");
      diagnostic("[DNS] failed");
      return dnsResult=-1;
    }
    memory.endStep();
    char line[24];
    snprintf(line,sizeof(line),"[DNS] %s",address);
    diagnostic(line);
    return dnsResult=1;
  }
  int lastIO=0;
  int result(ssize_t n){
    lastIO=int(n);
    if(n==ESP_TLS_ERR_SSL_WANT_READ || n==ESP_TLS_ERR_SSL_WANT_WRITE){errno=EAGAIN;return -1;}
    if(n<0)errno=EIO;return int(n);
  }
public:
  networkMemory::Exchange memory;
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
  void close(){
    if(tls)memory.beforeClose();
    if(cancelLookup())diagnostic("[DNS] reset");
    lookup=0;
    lookupStarted=0;
    dnsResult=0;
    if(tls){
      const int result=esp_tls_conn_destroy(tls);
      tls=nullptr;
      memory.endStep(result ? "close_failed" : "",result);
    }
  }
  bool begin(const char* hostname,int targetPort,const char* route="device"){
    close();lastIO=0;
    memory.beginExchange(route);
    if(targetPort!=443 || !hostname[0] || strlen(hostname)>=sizeof(host)){
      memory.endStep("invalid_endpoint");return false;
    }
    if(time(nullptr)<am1app::kValidClock){memory.endStep("clock_invalid");return false;}
    strcpy(host,hostname);port=targetPort;config={};config.non_block=true;
    // Bound each async TCP select(). The clients own overall deadlines.
    config.timeout_ms=10;
    config.common_name=host; // mbedTLS uses this for both SNI and CN/SAN checks.
    config.crt_bundle_attach=esp_crt_bundle_attach; // Full trusted-root bundle from ESP32 core.
    tls=esp_tls_init();
    memory.endStep(tls ? "" : "tls_init");
    if(!tls)diagnostic("[TLS] init failed");
    return tls!=nullptr;
  }
  int connect(){
    if(!tls)return -1;
    const int ready=resolve();
    if(ready<0)lastIO=EHOSTUNREACH;
    if(ready<=0)return ready;
    // IDF 5.5.5 initializes these only in INIT. select clears both on
    // timeout, so CONNECTING would otherwise keep polling empty sets.
    if(tls->conn_state==ESP_TLS_CONNECTING){
      FD_SET(tls->sockfd,&tls->rset);
      FD_SET(tls->sockfd,&tls->wset);
    }
    memory.beforeHandshakePoll();
    const int connected=esp_tls_conn_new_async(address,strlen(address),port,&config,tls);
    memory.afterHandshakePoll(connected);
    if(connected>0)memory.beginStep("request");
    if(connected<0)diagnostic("[TLS] connect failed");
    return connected;
  }
  int write(const void* data,size_t n){
    if(!tls){errno=EIO;return -1;}
    const auto before=networkMemory::sample();
    const int count=result(esp_tls_conn_write(tls,data,n));
    const int savedError=errno;
    memory.transfer(before,false,count,count<0 && waiting());
    errno=savedError;
    return count;
  }
  int read(void* data,size_t n){
    if(!tls){errno=EIO;return -1;}
    const auto before=networkMemory::sample();
    const int count=result(esp_tls_conn_read(tls,data,n));
    const int savedError=errno;
    memory.transfer(before,true,count,count<0 && waiting());
    errno=savedError;
    return count;
  }
};
