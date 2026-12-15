#include "../../NvsStartup.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

static esp_err_t injected;
extern "C" int __real_nvs_flash_init(){return injected;}
int main(){
  assert(!nvsStarted());
  for(auto error:{ESP_OK,ESP_ERR_NVS_NO_FREE_PAGES,ESP_ERR_NVS_NEW_VERSION_FOUND,ESP_FAIL}){
    injected=error;
    const int result=__wrap_nvs_flash_init();
    assert(result!=ESP_ERR_NVS_NO_FREE_PAGES && result!=ESP_ERR_NVS_NEW_VERSION_FOUND);
    assert(am1::nvsStartupStatus==error);
    assert((result==ESP_OK)==(error==ESP_OK));
    assert(nvsStarted()==(error==ESP_OK));
  }
  puts("NVS startup: normal boot and three failures without automatic format passed");
}
