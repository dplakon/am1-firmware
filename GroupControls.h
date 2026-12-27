#pragma once
#include "GroupHistory.h"

class GroupControls {
  GroupBook& book;
  GroupHistory& history;
  am1::Experience& device;
  int menuIndex(){
    int row=device.groupRow;
    for(int i=0;i<book.count;i++){
      auto e=book.get(i);
      if(e && (device.view==am1::GroupSettings?e->active:!history.canSend(i)) && row--==0)return i;
    }
    return -1;
  }
  void back(){
    device.view=am1::SettingsMenu;device.settingsItem=std::min(device.settingsItem,device.lastSetting());
  }
public:
  GroupControls(GroupBook& b,GroupHistory& h,am1::Experience& d):book(b),history(h),device(d){}
  void menuLabel(){
    if(!device.groupMenu())return;
    auto e=book.get(menuIndex());
    if(!e){back();return;}
    strcpy(device.groupName,e->name);strcpy(device.groupId,e->groupId);device.muted=e->muted;
  }
  bool route(char input,int delta,uint32_t now){
    if(!device.groups || !device.awake || device.recording())return false;
    if(!book.ready && (device.selected.group() || device.groupMenu())){
      device.selectFirst();device.view=am1::Contacts;device.notify("Check group storage",now);return true;
    }
    if(device.groupMenu()){
      device.wake(now);
      const bool settings=device.view==am1::GroupSettings;
      const int count=settings?history.active:history.archives;
      if(input=='c' || !count){back();return true;}
      if(input=='b')device.groupRow=std::clamp(device.groupRow+delta,0,count-1);
      if(input=='k'){
        const int index=menuIndex();
        if(settings){
          if(!book.toggle(index,device) || !history.refresh())device.notify("Mute save failed",now);
        }else if(history.select(index))device.view=am1::History;
        else device.notify("Cannot read group",now);
      }
      menuLabel();return true;
    }
    return false;
  }
};
