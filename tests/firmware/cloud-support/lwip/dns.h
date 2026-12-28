#pragma once
#include <cstring>
struct ip_addr_t {};
constexpr int ERR_OK=0,ERR_INPROGRESS=-5,LWIP_DNS_ADDRTYPE_IPV4=0;
namespace fakeDns {
inline void (*pending)(const char*,const ip_addr_t*,void*)=nullptr;
inline void* token=nullptr;
inline bool defer=false;
inline int calls=0;
}
inline int dns_gethostbyname_addrtype(const char*,ip_addr_t*,decltype(fakeDns::pending) callback,void* token,int){
  ++fakeDns::calls;
  if(!fakeDns::defer)return ERR_OK;
  fakeDns::pending=callback;
  fakeDns::token=token;
  return ERR_INPROGRESS;
}
inline char* ipaddr_ntoa_r(const ip_addr_t*,char* output,int){return strcpy(output,"192.0.2.1");}
