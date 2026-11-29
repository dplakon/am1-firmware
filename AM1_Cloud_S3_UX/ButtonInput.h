#pragma once
#include <stdint.h>
struct Button {
  bool raw=false,down=false;uint32_t since=0;
  bool pressed(bool value,uint32_t now){
    if(value!=raw){raw=value;since=now;}
    if(down!=raw && now-since>=30){down=raw;return down;}return false;
  }
};
