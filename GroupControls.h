#pragma once
#include "GroupHistory.h"

class GroupControls {
  GroupBook& book;
  GroupHistory& history;
  am1::Experience& device;
  bool outgoing(const GroupEntry& e)const{return book.available && e.active && e.canSend;}
  int next(int index,int step){
    for(index+=step;index>=0 && index<book.count;index+=step){
      auto e=book.get(index);if(e && outgoing(*e))return index;
    }
    return -1;
  }
  int menuIndex(){
    int row=device.groupRow;
    for(int i=0;i<book.count;i++){
      auto e=book.get(i);
      if(e && (device.view==am1::GroupSettings?e->active:!outgoing(*e)) && row--==0)return i;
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
    if(!book.ready && (device.inGroup() || device.groupMenu())){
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
    if(device.view!=am1::Contacts)return false;
    if(device.inGroup() && !device.groupSend && input=='c'){
      device.notify("Read-only group",now);return true;
    }
    if(input!='b' || !book.count)return false;
    device.wake(now);device.stop();
    const int step=delta>0?1:-1;
    for(int n=0;n<std::abs(delta);++n){
      if(device.inGroup() || (step<0 && !device.isContact())){
        const int index=next(device.inGroup()?device.groupIndex:book.count,step);
        if(index>=0){
          if(!history.select(index)){device.notify("Cannot read group",now);break;}
          continue;
        }
        device.exitGroup();device.selectedContact=device.contactCount;
        if(step<0)device.browse(-1,now);
      }else{
        const bool wasDirect=device.isContact();
        device.browse(step,now);
        if(wasDirect && !device.isContact()){
          const int index=next(-1,1);
          if(index>=0 && !history.select(index)){device.notify("Cannot read group",now);break;}
        }
      }
    }
    return true;
  }
};
