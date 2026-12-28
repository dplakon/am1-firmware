#pragma once
// Scripted byte transport. Uses the production DeviceTransport and both HTTP
// clients without opening sockets. Split headers, bodies and writes across ticks.
#include <algorithm>
#include <cassert>
#include <cstring>
#include <string>
#include <vector>
#include <sys/types.h>
#include <sys/select.h>
#include <SD.h>

constexpr int ESP_TLS_ERR_SSL_WANT_READ=-0x6900, ESP_TLS_ERR_SSL_WANT_WRITE=-0x6880;
struct esp_tls_cfg_t {const char* common_name=nullptr; bool non_block=false; int timeout_ms=0; int (*crt_bundle_attach)(void*)=nullptr; };
constexpr int ESP_TLS_CONNECTING=1;
struct esp_tls_t {
  int conn_state=0,sockfd=3;
  fd_set rset{},wset{};
  std::string request,host; size_t read=0; };
namespace scripted {
inline int open=0,selectTimeouts=0;
inline std::vector<std::string> requests,hosts;
inline std::string response;
inline bool stall=false,earlyReply=false,failConnect=false;
inline bool limitUploads=false;
inline std::vector<int> at6144;
inline const void* pendingWrite=nullptr;
inline size_t pendingLength=0;
}
inline esp_tls_t* esp_tls_init() {
  assert(++scripted::open==1);
  return new esp_tls_t;
}
inline int esp_tls_conn_new_async(const char* host,int,int port,const esp_tls_cfg_t* cfg,esp_tls_t* t) {
  assert(port==443 && cfg->non_block && cfg->crt_bundle_attach);
  assert(!strcmp(host,"192.0.2.1") && cfg->common_name && cfg->timeout_ms==10);
  if(t->conn_state==ESP_TLS_CONNECTING){
    assert(FD_ISSET(t->sockfd,&t->rset) && FD_ISSET(t->sockfd,&t->wset));
  }
  if(scripted::selectTimeouts){
    --scripted::selectTimeouts;
    t->conn_state=ESP_TLS_CONNECTING;
    FD_ZERO(&t->rset);
    FD_ZERO(&t->wset);
    return 0;
  }
  t->host=cfg->common_name; return scripted::failConnect?-1:1;
}
inline ssize_t esp_tls_conn_write(esp_tls_t* t,const void* data,size_t size) {
  if (scripted::limitUploads) {
    const size_t end=t->request.find("\r\n\r\n");
    if (end!=std::string::npos) {
      assert(size<=1024);
      if (scripted::pendingWrite) {
        assert(data==scripted::pendingWrite && size==scripted::pendingLength);
        scripted::pendingWrite=nullptr;
      }
      if (t->request.size()-end-4==6144 && !scripted::at6144.empty()) {
        int result=scripted::at6144.back();
        scripted::at6144.pop_back();
        if (result==ESP_TLS_ERR_SSL_WANT_WRITE || result==ESP_TLS_ERR_SSL_WANT_READ) {
          scripted::pendingWrite=data;
          scripted::pendingLength=size;
        }
        return result;
      }
      t->request.append(static_cast<const char*>(data),size);
      return size;
    }
  }
  size=std::min(size,size_t(71)); t->request.append(static_cast<const char*>(data),size); return size;
}
inline ssize_t esp_tls_conn_read(esp_tls_t* t,void* data,size_t size) {
  if (scripted::stall) return ESP_TLS_ERR_SSL_WANT_READ;
  if (!scripted::earlyReply && (t->request.find("POST /api/device/box/messages HTTP")==0 || t->request.find("POST /api/device/box/groups/send HTTP")==0)) {
    auto headerEnd=t->request.find("\r\n\r\n");
    auto length=t->request.find("\r\nContent-Length: ");
    if (headerEnd==std::string::npos || length==std::string::npos
        || t->request.size()<headerEnd+4+std::stoul(t->request.substr(length+sizeof("\r\nContent-Length: ")-1)))
      return ESP_TLS_ERR_SSL_WANT_READ;
  }
  size=std::min({size,scripted::response.size()-t->read,size_t(89)});
  memcpy(data,scripted::response.data()+t->read,size); t->read+=size; return size;
}
inline int esp_tls_conn_destroy(esp_tls_t* t) {
  scripted::requests.push_back(t->request); scripted::hosts.push_back(t->host);
  --scripted::open; delete t; return 0;
}
