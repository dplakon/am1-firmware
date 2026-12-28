#pragma once
// Test-only ESP-TLS API shim using OpenSSL and a local CA. This exercises the
// actual firmware state machines over TLS; it does not emulate ESP heap usage.
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>
#include <cassert>
#include <cstdlib>
#include <cerrno>
constexpr int ESP_TLS_ERR_SSL_WANT_READ=-0x6900,ESP_TLS_ERR_SSL_WANT_WRITE=-0x6880;
struct esp_tls_cfg_t {const char* common_name=nullptr;bool non_block=false;int timeout_ms=0;int (*crt_bundle_attach)(void*)=nullptr;};
constexpr int ESP_TLS_CONNECTING=1;
struct esp_tls_t {
 int conn_state=0,sockfd=-1;
 fd_set rset{},wset{};
 SSL_CTX* ctx=nullptr;SSL* ssl=nullptr;int fd=-1;bool connected=false;};
inline esp_tls_t* esp_tls_init(){return new esp_tls_t;}
inline int esp_tls_conn_new_async(const char* hostname,int,int port,const esp_tls_cfg_t* config,esp_tls_t* t){
 assert(port==443 && config->non_block && config->crt_bundle_attach);
 if(!t->ssl){
  t->ctx=SSL_CTX_new(TLS_client_method());SSL_CTX_set_verify(t->ctx,SSL_VERIFY_PEER,nullptr);
  assert(SSL_CTX_load_verify_locations(t->ctx,getenv("AM1_TEST_CA"),nullptr)==1);
  t->ssl=SSL_new(t->ctx);SSL_set_tlsext_host_name(t->ssl,config->common_name);SSL_set1_host(t->ssl,config->common_name);
  t->fd=socket(AF_INET,SOCK_STREAM,0);assert(t->fd>=0);fcntl(t->fd,F_SETFL,O_NONBLOCK);
#ifdef SO_NOSIGPIPE
  int on=1;setsockopt(t->fd,SOL_SOCKET,SO_NOSIGPIPE,&on,sizeof(on));
#endif
  SSL_set_fd(t->ssl,t->fd);sockaddr_in addr={};addr.sin_family=AF_INET;addr.sin_port=htons(atoi(getenv("AM1_TEST_PORT")));addr.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
  int r=connect(t->fd,reinterpret_cast<sockaddr*>(&addr),sizeof(addr));if(r<0 && errno!=EINPROGRESS)return -1;return 0;
 }
 if(!t->connected){
  fd_set fds;FD_ZERO(&fds);FD_SET(t->fd,&fds);timeval timeout={0,0};if(select(t->fd+1,nullptr,&fds,nullptr,&timeout)<=0)return 0;
  int e=0;socklen_t n=sizeof(e);getsockopt(t->fd,SOL_SOCKET,SO_ERROR,&e,&n);if(e)return -1;t->connected=true;
 }
 int r=SSL_connect(t->ssl);if(r==1)return 1;int e=SSL_get_error(t->ssl,r);return e==SSL_ERROR_WANT_READ || e==SSL_ERROR_WANT_WRITE?0:-1;
}
inline ssize_t tlsResult(esp_tls_t* t,int r){if(r>0)return r;int e=SSL_get_error(t->ssl,r);if(e==SSL_ERROR_ZERO_RETURN)return 0;if(e==SSL_ERROR_WANT_READ)return ESP_TLS_ERR_SSL_WANT_READ;if(e==SSL_ERROR_WANT_WRITE)return ESP_TLS_ERR_SSL_WANT_WRITE;return -1;}
inline ssize_t esp_tls_conn_write(esp_tls_t* t,const void* bytes,size_t n){return tlsResult(t,SSL_write(t->ssl,bytes,int(n)));}
inline ssize_t esp_tls_conn_read(esp_tls_t* t,void* bytes,size_t n){return tlsResult(t,SSL_read(t->ssl,bytes,int(n)));}
inline int esp_tls_conn_destroy(esp_tls_t* t){if(t->ssl)SSL_free(t->ssl);if(t->ctx)SSL_CTX_free(t->ctx);if(t->fd>=0)close(t->fd);delete t;return 0;}
