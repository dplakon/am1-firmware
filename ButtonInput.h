#pragma once
#include <stdint.h>
struct Button {
  bool raw=false,down=false;uint32_t since=0;
  bool pressed(bool value,uint32_t now){
    if(value!=raw){raw=value;since=now;}
    if(down!=raw && now-since>=30){down=raw;return down;}return false;
  }
  bool finishAfterCue(bool released,bool held){
    if(!released)return false;
    // Adopt a re-press during the cue. Its next edge must be a release,
    // even if the new press hasn't yet passed the debounce interval.
    if(held)raw=down=true;
    return !held;
  }
  // All three switches are active low. Log only changes, using the same
  // sample as the debouncer so even a rejected short tap is visible.
  template<class Log>
  bool poll(bool active,uint32_t now,const char* name,Log& log){
    const bool previousRaw=raw,previousDown=down;
    const bool press=pressed(active,now);
    if(raw!=previousRaw)
      log.printf("[BTN] %lu %s raw=%s\n",(unsigned long)now,name,raw?"LOW":"HIGH");
    if(down!=previousDown)
      log.printf("[BTN] %lu %s %s\n",(unsigned long)now,name,down?"PRESS":"RELEASE");
    return press;
  }
};
