#pragma once
#include "AppLink.h"
#include "ScreenStyle.h"

namespace am1app {
// The home preview uses the existing controls. Interaction immediately restores
// the ordinary contact or Settings tile, including its recording/playback UI.
inline bool showAppLinkFrame(const am1::Experience& home,bool operational,uint32_t now) {
  if (home.view==am1::AppLinkSettings) return home.awake;
  if (operational || home.view!=am1::Contacts || home.playback!=am1::Idle || home.sending
      || home.recording() || *home.notice || (!home.awake && home.unread())) return false;
  if (home.selected.group())return false;
  if (home.isContact() && home.drafts[home.selected.slot].state!=am1::None) return false;
  return now-home.lastInteraction>=8000;
}

class AppLinkUI {
  ScreenStyle s;
public:
  explicit AppLinkUI(Adafruit_GFX& canvas):s(canvas){}
  void draw(const Frame& frame,bool online,bool settings,int top=0,int bottom=240) {
    s.clipTop=top; s.clipBottom=bottom; s.start("AM-1 APP",online);
    switch (frame.state) {
      case LinkState::needs_wifi:
        s.title("Connect to Wi-Fi");
        s.sub("Settings > Wi-Fi",112);
        s.sub("Choose Find network",140);
        break;
      case LinkState::waiting_for_time: s.title("Syncing clock"); break;
      case LinkState::waiting_for_code: s.title("Waiting for link code"); break;
      case LinkState::showing_code: {
        s.text(frame.challenge.code,16,48,3,ScreenStyle::yellow);
        s.text(frame.challenge.box,16,86,2);
        char remaining[24];
        snprintf(remaining,sizeof(remaining),"%u min left",frame.minutesLeft);
        s.text(remaining,16,111,2,ScreenStyle::muted);
        s.sub("Enter this code in the AM-1 app",154,ScreenStyle::white);
        break;
      }
      case LinkState::requesting_code: s.title("Requesting link code"); break;
      case LinkState::waiting_for_app: s.title("Waiting for app"); break;
      case LinkState::already_linked:
        s.title("Already linked"); s.sub("Remove this Box in the app"); break;
      case LinkState::retired:   s.title("Box retired"); break;
      case LinkState::linked:    s.title("Linked"); break;
      case LinkState::connected: s.title("Connected"); break;
      case LinkState::attention: s.title(frame.notice); break;
    }
    if (settings) s.footer("BACK","BACK","");
    else s.text("Use dial for controls",16,215,2,ScreenStyle::muted);
  }
};
}
