#pragma once
#include "nvs_flash.h"
#include <Preferences.h>
using nvs_handle_t=std::map<std::string,std::string>*;
constexpr int NVS_READONLY=0, ESP_ERR_NVS_NOT_FOUND=4;
inline esp_err_t nvs_open(const char* space,int,nvs_handle_t* handle){
  if (!Preferences::beginOK || !Preferences::readBackOK) return ESP_FAIL;
  auto found=Preferences::namespaces.find(space);
  if (found==Preferences::namespaces.end()) return ESP_ERR_NVS_NOT_FOUND;
  *handle=&found->second;
  return ESP_OK;
}
inline esp_err_t nvs_get_str(nvs_handle_t handle,const char* key,char* out,size_t* size){
  auto found=handle->find(key);
  if (found==handle->end()) return ESP_ERR_NVS_NOT_FOUND;
  if (found->second.size()+1>*size) return ESP_FAIL;
  *size=found->second.size()+1;
  memcpy(out,found->second.c_str(),*size);
  return ESP_OK;
}
inline void nvs_close(nvs_handle_t){}
