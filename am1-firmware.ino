// AM-1 S3 FeatherWing (no PSRAM): recording, SD playback, and private box-to-box HTTPS messaging.
#ifndef AM1_BENCH_CONTROLS
#define AM1_BENCH_CONTROLS 0
#endif
#include <SPI.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <Adafruit_seesaw.h>
#include "DeviceIdentity.h"
#include "BoxReset.h"
#include "NvsStartup.h"
#include <time.h>
#include <esp_heap_caps.h>
#include <esp_timer.h>
#include "FirmwareTrialRuntime.h"
#include "FirmwareInstaller.h"
#include <esp_system.h>
#include "BoardConfig.h"
#include "FirmwareRelease.h"
#include "Experience.h"
#include "SdPlayer.h"
#include "MicRecorder.h"
#include "Storage.h"
#include "ContactsUI.h"
#include "DisplayCanvas.h"
#include "LoopWatchdog.h"
#include "WiFiSettings.h"
#include "WiFiUI.h"
#include "MessageUploader.h"
#include "MessageReceiver.h"
#include "GroupHistory.h"
#include "GroupService.h"
#include "NotificationSound.h"
#include "USBDrive.h"
#include "ContactSettingsUI.h"
#include "AppLinkUI.h"

// ILI9341's SPIClass overload takes DC, CS; ST7789 took CS, DC.
Adafruit_ILI9341 tft(&SPI,board::tftDC,board::tftCS,board::tftReset);
Adafruit_seesaw encoder;
DisplayCanvas canvas; // Eight-row buffer: 5120 bytes, no PSRAM.
am1::Experience device;
// ISR callback contexts must live in internal memory, never in PSRAM.
DRAM_ATTR SdPlayer player;
DRAM_ATTR MicRecorder recorder;
DRAM_ATTR NotificationSound alertSound;
am1alert::Schedule alerts;
Storage storage;
USBDrive usbDrive;
bool usbReady=false,usbMode=false;
ContactsUI ui(canvas);
WiFiSettings wifi;
WiFiUI wifiUI(canvas);
LinkScheduler links;
MessageUploader uploader(links);
MessageReceiver inbox(links);
GroupBook groups;
GroupHistory groupHistory;
GroupService groupService(links);
ContactBook contacts;
ContactSettingsUI contactUI(canvas);
DeviceIdentity identity;
void serviceFirmwareTrial(am1::TrialSyncObservation observation);
am1::FirmwareTrialRuntime firmwareTrial;
am1firmware::FirmwareInstallDevice firmwareFlash;
am1firmware::DeviceFirmwareUpdater firmwareUpdater(firmwareTrial.updates, firmwareFlash, am1firmware::runningFirmware());
bool applyContacts(const am1app::Allowlist& list);
am1app::AppLink appLink(links,firmwareTrial.updates.record(),serviceFirmwareTrial,applyContacts);
am1app::AppLinkUI appLinkUI(canvas);
am1app::Frame screenLink; bool showLink=false;
am1::Draft previousDraft;
int displayRow=240;
uint32_t lastFrame=0;
am1::Experience screenDevice;
am1wifi::Model screenWiFi;
am1wifi::NetworkPrompt networkPrompt;
bool showNetworkPrompt=false, findingNetwork=false;
uint32_t screenTime=0;
char screenNetwork[32]={};
bool screenEncoder=false,screenCard=false;
const char* screenSDStatus="";
const char* screenSDDetail="";
uint32_t sdFrequency=0;
bool encoderOK=false;
int32_t encoderPosition=0;
#include "ButtonInput.h"
Button playKey,recordKey,knobKey;
am1sound::Pending pendingControl;
bool recordPendingOrActive(){
  return pendingControl.recordPendingOrActive(recorder.active() || device.recording());
}
struct LoopStage {
  const char* name;
  uint32_t start=millis();
  void finish() const{
    const uint32_t elapsed=millis()-start;
    if(elapsed>250)Serial.printf("[LOOP] stall_ms=%lu stage=%s\n",(unsigned long)elapsed,name);
  }
  void next(const char* stage){finish();name=stage;start=millis();}
  ~LoopStage(){finish();}
};
void hushAlert(uint32_t now){
  if(alertSound.active()){alertSound.stop();alerts.attempted(now);}
  alerts.interact(now);
}
bool groupStorageFailed(uint32_t now){
  if(!device.groups || !device.awake || device.recording() || groups.ready ||
     (!device.selected.group() && device.view!=am1::GroupSettings))return false;
  device.fromGroups=false;
  device.selectFirst();device.view=am1::Contacts;device.notify("Check group storage",now);
  return true;
}
bool routeWiFi(char input,int delta,uint32_t now){
  if(device.view!=am1::WiFiSettings)return false;
  bool asleep=!device.awake;device.wake(now);if(asleep)return true;
  if(input=='b')wifi.model.browse(delta);
  else if(input=='k')wifi.model.click();
  else if(input=='p')wifi.model.play();
  else if(input=='c')wifi.model.record();
  if(wifi.model.exit){
    am1wifi::wipe(wifi.model.candidate);wifi.model.exit=false;
    device.view=findingNetwork?am1::Contacts:am1::SettingsMenu;
    findingNetwork=false;device.settingsItem=1;
  }
  return true;
}
void browseAction(int delta,uint32_t now){
  hushAlert(now);
  if(uploader.busy()){device.wake(now);return;}
  if(!groupStorageFailed(now) && !routeWiFi('b',delta,now))device.browse(delta,now);
  if(!device.recording() && !storage.saveDiscardedDrafts(device))device.notify(storage.error,now);
  if(device.view==am1::SettingsMenu && device.settingsItem==2 && player.cardOK)storage.space(device);
}
void playPressAction(uint32_t now){
  hushAlert(now);
  if(uploader.busy()){device.wake(now);Serial.println("[PLAY] upload busy");return;}
  if(groupStorageFailed(now))return;
  if(device.threadList()){device.play(now);return;}
  if(routeWiFi('p',0,now)){Serial.println("[PLAY] Wi-Fi menu");return;}
  inbox.suspend(now);
  if(device.current() && !device.recording())wifi.prepareAudio(now);
  const auto before=device.playback;
  device.play(now);
  const char* result=device.notice[0]?device.notice:
    device.playback==before?"no action here":device.playback==am1::Paused?"paused":"play requested";
  Serial.printf("[PLAY] %s\n",result);
}
void drawScreen(uint32_t now){
  static const char* wifiNotice="";static uint32_t wifiNoticeSince=0;
  if(strcmp(wifiNotice,wifi.model.notice)){wifiNotice=wifi.model.notice;wifiNoticeSince=now;}
  if(wifi.model.notice[0] && now-wifiNoticeSince>=2200){wifi.model.notice="";wifiNotice="";}
  screenDevice=device;screenDevice.freeze();
  if(screenDevice.threadList())contactUI.capture(screenDevice);
  screenWiFi=wifi.model;screenTime=now;
  showNetworkPrompt=networkPrompt.visible;
  showLink=am1app::showAppLinkFrame(screenDevice,appLink.operational(),now);
  if(showLink)screenLink=appLink.frame(now,time(nullptr),screenWiFi.connected);
  snprintf(screenNetwork,sizeof(screenNetwork),"%s",wifi.label());
  screenEncoder=encoderOK;screenCard=player.cardOK && storage.ready;displayRow=0;
  const bool busy = showNetworkPrompt || showLink || pendingControl.input || alertSound.active() ||
                    recorder.active() || uploader.busy() || playKey.raw || recordKey.raw || knobKey.raw;
  ui.captureDialNotice(screenDevice, now, storage.slowCards(), screenEncoder, screenCard, busy);
  screenSDStatus=player.cardOK?"SD state error":"SD mount failed";
  screenSDDetail=player.cardOK?storage.error:"Restart with SD card";
}
void drawBand(){
  canvas.beginBand(displayRow);
  if(showNetworkPrompt)wifiUI.prompt(displayRow,displayRow+DisplayCanvas::bandRows);
  else if(screenDevice.view==am1::WiFiSettings && screenDevice.awake)wifiUI.draw(screenWiFi,screenTime,displayRow,displayRow+DisplayCanvas::bandRows);
  else if(showLink)appLinkUI.draw(screenLink,screenWiFi.connected,screenDevice.view==am1::AppLinkSettings,displayRow,displayRow+DisplayCanvas::bandRows);
  else if(screenDevice.threadList() && screenDevice.awake)contactUI.draw(displayRow,displayRow+DisplayCanvas::bandRows,strstr(screenNetwork,"connected") && !strstr(screenNetwork,"disconnected"));
  else ui.draw(screenDevice,screenTime,screenEncoder,screenCard,screenNetwork,screenSDStatus,screenSDDetail,displayRow,displayRow+DisplayCanvas::bandRows);
  tft.drawRGBBitmap(0,displayRow,canvas.getBuffer(),320,DisplayCanvas::bandRows);
  displayRow+=DisplayCanvas::bandRows;
}
void showImmediateFrame(){
  drawScreen(millis());while(displayRow<240){drawBand();yield();}
}
void restoreDraft(const char* reason){
  recorder.release();
  Serial.println(reason);
  storage.space(device);
  device.recordingFailed(previousDraft,reason,millis());displayRow=240;
}
void finishCapture(){
  recorder.stop();
  if(recorder.lostAudio()){restoreDraft(recorder.error);return;}
  if(recorder.duration()<500){restoreDraft("Too short; try again");return;}
  // A cold probe may have skipped orphans. Commit its ID before either save path.
  device.draft()->message.id=recorder.recordingId();
  device.nextId=recorder.recordingId()+1;
  device.saving=true;showImmediateFrame();
  char path[64];
  // Reserve the ID and descriptor first. Only the final WAV makes it recoverable.
  if(device.selected.group()){
    am1store::pathFor(device.groupDraft.message.id,path,sizeof(path));
    if(!device.finishRecording(recorder.duration(),path,millis()) ||
       !storage.save(device) || !groupHistory.prepareDraft()){
      restoreDraft("Index save failed");return;
    }
  }
  if(!recorder.finalize(path,sizeof(path))){restoreDraft(recorder.error);return;}
  if(!device.selected.group() && !device.finishRecording(recorder.duration(),path,millis())){restoreDraft("Recording error");return;}
  if(device.selected.group())groupHistory.draftSaved();
  else if(!storage.save(device)){restoreDraft("Index save failed");return;}
  Serial.printf("Saved %s (%lu ms); peak clipping: %s\n",path,(unsigned long)recorder.duration(),recorder.clipped?"YES":"no");
  bool quiet=recorder.peakLevel==0;recorder.release();storage.space(device);
  device.notify(quiet?"Saved; check mic":"Recording saved",millis());displayRow=240;
}
void startPreparedRecording(){
  if(!recorder.startPrepared()){
    restoreDraft(recorder.error);
    return;
  }
  device.record(millis());
  if(!device.recording())recorder.release();
  else{displayRow=240;lastFrame=millis()-150;}
}
void recordPressAction(uint32_t now){
  LoopStage timing{"recordStart"};
  hushAlert(now);
  if(uploader.busy()){uploader.cancel();return;}
  if(groupStorageFailed(now) || routeWiFi('c',0,now))return;
  if(device.threadList()){device.record(now);return;}
  inbox.suspend(now);
  if(device.view==am1::History || device.view==am1::DiskMenu || device.view==am1::SettingsMenu || device.view==am1::VolumeEdit || device.view==am1::AppLinkSettings || device.confirmingDeletion()){device.record(now);player.stop();return;}
  if(device.view!=am1::Contacts || !device.isContact())return;
  if(!device.canSend()){device.record(now);return;}
  if(device.recording()){device.record(now);return;}
  player.stop();device.stop();
  if(!player.cardOK || !storage.ready){device.notify("SD unavailable",now);return;}
  if(!contacts.ready){device.notify("Contacts unavailable",now);return;}
  if(!storage.canFit(Storage::recordingAdmissionBytes)){device.notify("SD full; free space",now);return;}
  if(storage.idsExhausted() || device.nextId>=2000000000){device.notify("Audio IDs exhausted",now);return;}
  previousDraft=*device.draft();
  wifi.prepareAudio(now);
  if(firmwareTrial.blocksNewCapture(esp_timer_get_time()/1000)){
    device.notify("Restart pending",millis());return;
  }
  firmwareUpdater.releaseForRecording(millis());
  device.wake(millis());
  device.notify("Hold to record...",millis());
  showImmediateFrame();
  if(!recorder.prepare(device.nextId,[](int start){return storage.unusedId(start);})){
    restoreDraft(recorder.error);return;
  }
  // A release while FAT was busy must never start a late recording.
  if(recordKey.down && digitalRead(board::record)!=LOW){
    restoreDraft("Too short; try again");return;
  }
  if(alertSound.begin(device.volumePercent,millis(),am1sound::Kind::Record))pendingControl.queue('c');
  else startPreparedRecording();
}
void mountUSB(uint32_t now){
  device.usbRequested=false;
  if(!storage.ready || !appLink.operational()){device.notify("Archive locked",now);return;}
  if(!usbReady || !player.cardOK){device.notify("Check USB / SD",now);return;}
  if(recorder.active() || device.recording() || uploader.busy()){device.notify("Finish current task",now);return;}
  player.stop();device.stop();hushAlert(now);inbox.suspend(now);
  // Save and close all app files before exposing a stable, read-only card snapshot.
  if(storage.ready && !storage.save(device)){device.notify(storage.error,now);return;}
  wifi.prepareAudio(now);
  device.view=am1::USBExport;device.wake(now);showImmediateFrame(); // Last TFT SPI access before export.
  if(!usbDrive.mount()){device.view=am1::DiskMenu;device.notify("USB mount failed",millis());displayRow=240;return;}
  usbMode=true;
}
void leaveUSB(){
  usbDrive.unmount(); // Drains the USB read before any shared-bus or app I/O resumes.
  usbMode=false;device.view=am1::DiskMenu;device.usbRequested=false;device.wake(millis());
  device.lastTick=millis();alerts.interact(millis());displayRow=240;
  if(encoderOK)encoderPosition=encoder.getEncoderPosition();
}
void serviceUSB(uint32_t now){
  // No network polling, SD writes, TFT drawing, audio, notifications or sleep here.
  // Eject alone leaves the box paused, so stale host requests cannot race app writes.
  bool done=knobKey.poll(encoderOK && !encoder.digitalRead(24),now,"DIAL",Serial);
  if(playKey.poll(digitalRead(board::play)==LOW,now,"PLAY",Serial))Serial.println("[PLAY] USB export active");
  recordKey.poll(digitalRead(board::record)==LOW,now,"REC",Serial);
#if AM1_BENCH_CONTROLS
  if(Serial.available()){char c=Serial.read();if(c=='k')done=true;}
#endif
  if(done)leaveUSB();
}
bool eraseInstalledCard();

void confirmBoxReset(bool interrupted){
  ScreenStyle screen(tft);
  screen.start("FACTORY RESET",false);
  screen.sub(interrupted ? "Reset incomplete" : "Erase entire SD card?",48);
  screen.sub("All files, Wi-Fi and pairing will be lost.",91);
  screen.sub("Hold Record 3 seconds to erase.",146);
  if(!interrupted)screen.footer("","","CANCEL");
  am1::ResetConfirmation confirmation;
  const uint32_t opened=millis();
  while(!confirmation.confirmed(digitalRead(board::record)==LOW,millis())){
    if(!interrupted && (digitalRead(board::play)==LOW || millis()-opened>=30000))return;
    am1::loopProgress();
    delay(10);
  }
  screen.start("FACTORY RESET",false);
  screen.sub("Erasing. Keep power on.",86);
  if(!am1::allowCardFormat()){Serial.println("[RESET] watchdog extension failed");ESP.restart();return;}
  if(!am1::BoxReset::eraseCard(eraseInstalledCard)){
    Serial.println("[RESET] Card reset incomplete");
  }else if(!am1::BoxReset::finishSetup()){
    Serial.println("[RESET] Setup cleanup incomplete");
  }
  ESP.restart(); // A failed or interrupted erase prompts again before any archive or network access.
}

void dialPressAction(uint32_t now){
  hushAlert(now);
  if(uploader.busy()){device.wake(now);return;}
  if(groupStorageFailed(now) || routeWiFi('k',0,now))return;
  if(device.threadList()){
    device.click(now);
    if(!storage.saveDiscardedDrafts(device))device.notify(storage.error,now);
    return;
  }
  inbox.suspend(now);
  device.click(now);
  if(device.view==am1::ResetWarning){
    device.view=am1::DiskMenu;
    if(firmwareTrial.pendingVerification() || recorder.active() || inbox.busy() || usbDrive.mounted()){
      device.notify("Try reset when idle",now);
      return;
    }
    confirmBoxReset(false);
    device.wake(millis());
    displayRow=240;
    return;
  }
  if(device.usbRequested){mountUSB(now);return;}
  if(device.view==am1::WiFiSettings)wifi.model.open();
  if(device.playback!=am1::Playing)player.stop();
  if(device.deleteRequested){
    player.stop();
    bool all=device.view==am1::ClearConfirm;
    bool erased=storage.ready && appLink.operational();
    if(erased && (device.selected.group() || all))erased=groupHistory.erase(all,device.deleteId);
    if(erased && !device.selected.group() && device.count)erased=storage.eraseHistory(device,all,device.deleteId,now);
    device.deleteRequested=false;
    if(erased){
      device.cancelDeletion();device.notify(storage.error[0]?storage.error:all?"History cleared":"Message deleted",millis());
    }else{device.confirmChoice=0;device.notify(storage.error,millis());}
    Serial.println(device.notice);return;
  }
  if(device.sendRequested){
    device.sendRequested=false;
    if(!player.cardOK || !storage.ready){device.notify("SD unavailable",now);return;}
    if(!contacts.ready){device.notify("Contacts unavailable",now);return;}
    if(appLink.checkingLink()){device.notify("Checking app link",now);return;}
    const bool connected=WiFi.status()==WL_CONNECTED;
    if(!am1app::networkReady(connected,time(nullptr))){
      device.notify(connected?"Syncing clock":"Connect Wi-Fi first",now);return;
    }
    if(!device.canSend()){device.notify(device.selected.group()?"Group unavailable":"Could not deliver",now);return;}
    const auto group=device.selected.group()?groups.get(device.selected.slot):nullptr;
    if(device.selected.group() && (!group || !groupHistory.matches(*group))){device.notify("Group unavailable",now);return;}
    if(!storage.save(device)){device.notify("Save failed",now);return;}
    wifi.prepareAudio(now); // Keep scans/reconnects out of this transfer as well.
    inbox.suspend(now); // Hand off the shared message buffers until the send finishes.
    bool started=group?uploader.beginGroup(device.draft()->message,identity.uuid,appLink.messageCredential(),
        group->groupId,group->membershipId,millis()):
        uploader.begin(device.draft()->message,identity.uuid,appLink.messageCredential(),contacts.items[device.selected.slot].userId,millis());
    if(!started){
      uploader.notifyFailure(device,millis());uploader.reset();return;
    }
    device.sending=true;device.sendPercent=0;device.sendPhase=uploader.phase();device.wake(millis());
  }
}
void finishControl(uint32_t now){
  LoopStage timing{"finishControl"};
  bool released=false;char input=pendingControl.take(released);
  if(!input)return;
  alertSound.stop(); // Release I2S0 before the microphone or WAV player claims it.
  if(input=='p')playPressAction(now);
  else if(input=='c' && recorder.readyToStart())startPreparedRecording();
  else if(input=='c')recordPressAction(now);
  else if(input=='k')dialPressAction(now);
  if(input=='c' && device.recording() && recordKey.finishAfterCue(released,digitalRead(board::record)==LOW))
    device.finishRequested=true;
}
void control(char input,int delta,uint32_t now){
  LoopStage timing{"control"};
  if (ui.dismissDialNotice()) displayRow = 240; // Drop any remaining bands before handling the input.
  firmwareUpdater.suspend();groupService.suspend();
  appLink.suspend(now); // Release TLS before any explicit contact/send/audio/USB action.
  finishControl(now);
  if(usbMode)return;
  hushAlert(now);
  if(networkPrompt.visible){
    device.wake(now);
    displayRow=240;
    if(networkPrompt.control(wifi.model,input)){
      findingNetwork=true;
      device.view=am1::WiFiSettings;
      Serial.println("[WIFI] prompt=scan");
      return;
    }
    Serial.println("[WIFI] prompt=dismissed");
    if(input!='p')return;
  }
  // Never emit speaker feedback into a live microphone capture.
  if(recorder.active() || device.recording()){
    if(input=='b')browseAction(delta,now);
    else if(input=='p')playPressAction(now);
    else if(input=='c')recordPressAction(now);
    else if(input=='k')dialPressAction(now);
    return;
  }
  if(input=='b'){
    browseAction(delta,now);
    if(device.playback==am1::Playing || uploader.busy() || inbox.busy())return;
    player.stop();
    alertSound.begin(device.volumePercent,now,am1sound::Kind::Dial);
    return;
  }
  // Freeze WAV output during the short cue; preserve the current position and
  // Playing/Paused state so the eventual action still toggles correctly.
  player.stop();inbox.suspend(now);
  // Only actual captures defer the ready cue until the file exists.
  if(input=='c' && !uploader.busy() && device.view==am1::Contacts && device.isContact() && device.canSend()){
    recordPressAction(now);return;
  }
  pendingControl.queue(input);
  auto kind=input=='c'?am1sound::Kind::Record:input=='p'?am1sound::Kind::Play:am1sound::Kind::Select;
  if(!alertSound.begin(device.volumePercent,now,kind))finishControl(now);
}
void serviceUpload(uint32_t now){
  uploader.service(now);
  if(uploader.busy()){device.sendPercent=uploader.percent();device.sendPhase=uploader.phase();return;}
  if(!uploader.finished())return;
  device.sending=false;device.lastInteraction=now;
  if(uploader.delivered()){
    const int contact=uploader.contact();
    if(uploader.groupUpload()){
      if(!device.selected.group() || device.groupDraft.message.id!=uploader.id()){
        device.notify("Queued; check draft",now);uploader.reset();return;
      }
      storage.stamp(device.groupDraft.message,uint32_t(time(nullptr)));
      if(!groupHistory.sent(uploader.id(),now))device.notify("Queued; draft kept",now);
      uploader.reset();return;
    }
    if(contact<0 || contact>=am1::Experience::contactCapacity || device.drafts[contact].message.id!=uploader.id()){
      device.notify("Queued; check draft",now);uploader.reset();return;
    }
    am1::Draft draftBefore=device.drafts[contact];
    storage.stamp(device.drafts[contact].message,uint32_t(time(nullptr)));
    if(device.completeSend(contact,uploader.id(),now)){
      if(!storage.save(device)){device.drafts[contact]=draftBefore;device.notify("Queued; sync failed",millis());}
      storage.space(device);
    }else device.notify(storage.error[0]?storage.error:"Queued; draft kept",millis());
    Serial.println("Message queued");
  }else{if(uploader.unauthorized())appLink.checkMessageCredential();uploader.notifyFailure(device,now);Serial.println(uploader.error());}
  uploader.reset();
}
void printReceiver(){
  Serial.printf("Messaging host %s, Box UUID %s\n",am1app::host,identity.uuid);
  Serial.println("Record, preview with Play, click dial to send. Failed sends keep the draft.");
  Serial.println("Queued means accepted by the device server.");
  Serial.println("Incoming messages poll every 15 seconds while idle and are acknowledged only after SD save.");
}

bool mountCard(){
  // The TFT shares SPI with the card. Keep its CS inactive throughout mounting.
  // Retry only mounting, never an unreadable AM-1 state file; never auto-format.
  for(uint32_t frequency:{4000000u,1000000u}){
    digitalWrite(board::tftCS,HIGH);digitalWrite(board::sdCS,HIGH);
    Serial.printf("[SD] Mount attempt: CS=%d SCK=%d MOSI=%d MISO=%d at %lu Hz\n",
                  board::sdCS,board::spiClock,board::spiMOSI,board::spiMISO,(unsigned long)frequency);
    if(SD.begin(board::sdCS,SPI,frequency,"/sd",5,false) && SD.cardType()!=CARD_NONE){
      sdFrequency=frequency;return true;
    }
    Serial.println("[SD] Mount failed (card connection or filesystem; not proof the slot is empty).");
    SD.end();delay(100);
  }
  return false;
}
void printSDStatus(){
  Serial.println("--- AM-1 SD status (revision 4) ---");
  if(!player.cardOK){
    Serial.println("[SD] NOT MOUNTED at 4 MHz or 1 MHz. Power off, reseat card, then restart.");
    Serial.println("[SD] Use the FeatherWing slot. Check FAT16/FAT32 format and stacked header contacts (especially MI and 5).");
    Serial.println("[SD] Do not erase the card to diagnose this. Back it up on a computer first.");
    return;
  }
  auto type=SD.cardType();
  Serial.printf("[SD] MOUNTED: %s, %llu MiB, %lu Hz\n",
                type==CARD_SDHC?"SDHC/SDXC":type==CARD_SD?"SD":type==CARD_MMC?"MMC":"unknown",
                (unsigned long long)(SD.cardSize()/(1024*1024)),(unsigned long)sdFrequency);
  Serial.printf("[SD] AM-1 saved state: %s\n",storage.ready?"READY":"NOT READY");
  if(storage.error[0])Serial.printf("[SD] State detail: %s\n",storage.error);
  if(!storage.ready)Serial.println("[SD] Keep /am1-box and its WAV files. Back up the card before repairing saved state.");
}
void help(){
  Serial.println("AM-1 S3 FeatherWing: voice recording, WAV playback, and device-server messaging.");
#if AM1_BENCH_CONTROLS
  Serial.println("[ / ] scroll, p play/pause, c record/finish/back, k dial click, z sleep, w wake, s SD status, ? help.");
#endif
  Serial.println("Hold Record to capture; release to finish. Limit 60 seconds. Hold again to retry.");
  Serial.println("Settings > Wi-Fi: scan, enter password with dial, Play to connect. Record changes keyboard case/group.");
  Serial.println("Unread received messages: soft bleep on arrival and every minute while idle. Volume 0 mutes it.");
  Serial.println("Settings > Contacts: history for contacts managed in the AM-1 app.");
  Serial.println("Settings > Disk > Mount USB exports read-only SD. Eject on computer, then dial Done. Audio/messaging pause during export.");
  printReceiver();
}
#if AM1_BENCH_CONTROLS
void command(char c,uint32_t now){
  switch(c){
    case '[':control('b',-1,now);break;case ']':control('b',1,now);break;
    case 'p':control('p',0,now);break;case 'c':control('c',0,now);break;case 'k':control('k',0,now);break;
    case 's':
      if(device.recording() || device.playback==am1::Playing || alertSound.active() || uploader.busy() || inbox.busy())Serial.println("[SD] Stop audio/transfer, then send s again.");
      else printSDStatus();
      break;
    case 'W':
      if(!firmwareTrial.pendingVerification() && !recorder.active() && !uploader.busy() &&
         !inbox.busy() && !groupService.busy() && !firmwareUpdater.ownsConnection()){
        Serial.println("[BENCH] loop_stall_ms=65000");
        delay(65000);
      }
      break;
    case 'z':if(recorder.readyToStart())recorder.release();pendingControl=am1sound::Pending{};hushAlert(now);if(!uploader.busy())device.sleep();break;case 'w':hushAlert(now);device.wake(now);break;case '?':if(!device.recording())help();break;
  }
}
#endif
void startupError(const char* title,const char* detail){
  // Draw directly on the TFT: this works even when no framebuffer exists.
  ScreenStyle errorScreen(tft);tft.fillScreen(ILI9341_BLACK);
  errorScreen.text(title,12,16,2,ScreenStyle::red,24,2);
  errorScreen.text(detail,12,64,1,ScreenStyle::white,49,12);
  Serial.println(title);Serial.println(detail);
  while(true)delay(1000);
}
// RTC memory survives a software/watchdog reset, even if native USB disconnects
// before the panic text reaches Serial Monitor. No SD/NVS writes are needed.
enum BootStage { BootUnknown, BootUSB, BootDisplay, BootEncoder, BootCard,
                 BootHistory, BootWiFi, BootIdentity, BootClock, BootContacts, BootReady };
RTC_NOINIT_ATTR uint32_t bootTrace[2];
uint32_t previousBootStage=BootUnknown;
const char* bootLabel(uint32_t stage){
  static const char* const labels[]={"unknown","USB","display","encoder","SD mount",
    "saved history","Wi-Fi","identity","clock","contacts","ready"};
  return stage<=BootReady?labels[stage]:labels[0];
}
void bootStage(uint32_t stage){
  bootTrace[0]=0x414d3142;bootTrace[1]=stage;
  Serial.printf("[BOOT] %s; free RAM=%u; largest=%u; stack low-water=%u bytes\n",bootLabel(stage),
    unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
    unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)),
    unsigned(uxTaskGetStackHighWaterMark(nullptr)));
}
const char* runningPartitionState(esp_ota_img_states_t state){
  switch(state){
    case ESP_OTA_IMG_NEW:return "NEW";
    case ESP_OTA_IMG_PENDING_VERIFY:return "PENDING_VERIFY";
    case ESP_OTA_IMG_VALID:return "VALID";
    case ESP_OTA_IMG_INVALID:return "INVALID";
    case ESP_OTA_IMG_ABORTED:return "ABORTED";
    case ESP_OTA_IMG_UNDEFINED:return "UNDEFINED";
  }
  return "UNKNOWN";
}
void beginFirmwareTrial(){
  const esp_partition_t* partition=esp_ota_get_running_partition();
  esp_ota_img_states_t state = ESP_OTA_IMG_UNDEFINED;
  const auto result = partition ? esp_ota_get_state_partition(partition,&state) : ESP_ERR_INVALID_ARG;
  am1::RunningImageState image = am1::RunningImageState::Other;
  if (result == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY) image = am1::RunningImageState::PendingVerification;
  if (result == ESP_OK && state == ESP_OTA_IMG_VALID) image = am1::RunningImageState::Valid;
  if ((result == ESP_OK && state == ESP_OTA_IMG_UNDEFINED) || result == ESP_ERR_NOT_FOUND)
    image = am1::RunningImageState::Undefined;
  // Both supported layouts have two OTA slots. IDF marks an explicit rollback INVALID;
  // the bootloader marks an interrupted pending trial ABORTED.
  const auto* otherSlot = partition ? esp_ota_get_next_update_partition(partition) : nullptr;
  esp_ota_img_states_t otherState;
  const auto slotResult=otherSlot?esp_ota_get_state_partition(otherSlot,&otherState):ESP_FAIL;
  const bool invalidated=slotResult==ESP_OK && otherState==ESP_OTA_IMG_INVALID;
  const bool preparedOnly=slotResult==ESP_ERR_NOT_FOUND ||
      (slotResult==ESP_OK && (otherState==ESP_OTA_IMG_VALID || otherState==ESP_OTA_IMG_UNDEFINED));
  firmwareTrial.begin(image,invalidated,preparedOnly);
  storage.reportDamagedSlot = [](uint32_t slot) {
    Serial.printf("[SD] Skipping damaged history.bin slot %u (first occurrence)\n",unsigned(slot));
  };
  storage.betweenCardRecords = [] { am1::loopProgress(); serviceFirmwareTrial({}); };
  char line[am1::firmwareBootLineBytes];
  am1::formatFirmwareBootLine(line,am1::firmwareReleaseTarget,partition?partition->label:"UNKNOWN",
                              result == ESP_OK ? runningPartitionState(state) : "UNKNOWN");
  Serial.println(line);
  Serial.println(am1::firmwareImageStamp);
}
void serviceFirmwareTrial(am1::TrialSyncObservation observation){
  if (!firmwareTrial.pendingVerification()) return;
  // Only the main loop may finish a recording. Card callbacks must never
  // reboot midway through draining audio or committing the draft.
  if(recordPendingOrActive() || device.saving)return;
  // SD writes run on this task. Long card walks also call here between records,
  // so clearing a large history cannot hold rollback past the whole grace period.
  const bool busy = device.deleteRequested
                 || inbox.savingMessage() || uploader.delivered() || device.playback == am1::Playing || alertSound.active();
  const bool wifiConnected = WiFi.status() == WL_CONNECTED;
  if (observation.evidence == am1::TrialSyncEvidence::NoNetwork)
    observation.evidence = am1::trialNetworkEvidence(wifiConnected, time(nullptr) >= am1app::kValidClock);
  firmwareTrial.service(esp_timer_get_time()/1000, wifiConnected, observation,
                        busy, usbDrive.mounted());
}
bool applyContacts(const am1app::Allowlist& list){
  int skipped=contacts.apply(&list,device);
  if(!contacts.ready || skipped)device.notify("Check contacts",millis());
  return contacts.ready && skipped==0;
}
void openAssignedStorage(){
  if(!player.cardOK){device.health=am1::Missing;device.notify("SD mount failed",millis());return;}
  if(!appLink.operational()){storage.error="Link Box first";return;}
  const bool bound=SD.exists("/am1-owner.bin");
  if(appLink.openAssignedArchive()!=am1::ArchiveAccess::Ready){
    Serial.println("[SD] archive=locked");
    storage.error="SD locked. See Disk";
    device.notify(storage.error,millis());
    return;
  }
  Serial.printf("[SD] archive=%s\n",bound?"matched":"bound");
  if(!storage.begin(device)){device.notify(storage.error,millis());return;}
  if(!contacts.begin(identity.uuid)){device.notify("Contacts unavailable",millis());return;}
  appLink.restoreArchive();
  if(!groups.begin(identity.uuid) || !groupHistory.begin(groups,device,storage))device.notify("Check group storage",millis());
}
void setup(){
  previousBootStage=bootTrace[0]==0x414d3142 && esp_reset_reason()!=ESP_RST_POWERON?bootTrace[1]:BootUnknown;
  Serial.begin(115200);
  bootStage(BootUSB);
  usbReady=usbDrive.begin();
  pinMode(board::play,INPUT_PULLUP);pinMode(board::record,INPUT_PULLUP);pinMode(board::led,OUTPUT);
  pinMode(board::speakerData,OUTPUT);digitalWrite(board::speakerData,LOW);
  pinMode(board::sdCS,OUTPUT);digitalWrite(board::sdCS,HIGH);
  pinMode(board::tftCS,OUTPUT);digitalWrite(board::tftCS,HIGH);
  SPI.begin(board::spiClock,board::spiMISO,board::spiMOSI);
  delay(100); // Allow the FeatherWing display to settle after a cold power-up.
  bootStage(BootDisplay);
  tft.begin(16000000);tft.invertDisplay(false);tft.setRotation(board::rotation);
  tft.fillScreen(ILI9341_BLACK);
#if AM1_BENCH_CONTROLS
  Serial.println("AM1-PROFILE-v1|test-only");
#else
  Serial.println("AM1-PROFILE-v1|family");
#endif
  if(!nvsStarted()){
    Serial.printf("[BOOT] NVS unavailable (%d)\n",int(am1::nvsStartupStatus));
    const auto* running=esp_ota_get_running_partition();
    esp_ota_img_states_t state;
    if(running && esp_ota_get_state_partition(running,&state)==ESP_OK && state==ESP_OTA_IMG_PENDING_VERIFY)
      esp_ota_mark_app_invalid_rollback_and_reboot();
    startupError("Storage error","Check NVS. Service required. Do not erase flash.");
  }
  if(!am1::startLoopWatchdog())startupError("Watchdog error","Restart Box.");
  Serial.println("[BOOT] loop_watchdog_ms=30000");
  const auto resetStage=am1::BoxReset::stage();
  if(resetStage==am1::ResetStage::Unavailable) startupError("Reset state error","Check internal storage.");
  if(resetStage==am1::ResetStage::ErasingCard) confirmBoxReset(true);
  if(resetStage==am1::ResetStage::ClearingSetup){
    if(!am1::BoxReset::finishSetup()) startupError("Reset incomplete","Restart to retry setup cleanup.");
    ESP.restart();
  }
  beginFirmwareTrial();
  firmwareUpdater.begin(millis());
  // Show progress before SD/I2C/Wi-Fi setup, so a later stall isn't a blank TFT.
  ScreenStyle bootScreen(tft);bootScreen.text("AM-1",12,16,2,ScreenStyle::yellow);
  bootScreen.text("Starting display, card and controls...",12,52,1,ScreenStyle::white,49);
  Serial.printf("AM-1 S3 FeatherWing. Flash: %u; free internal RAM: %u; largest block: %u\n",
                ESP.getFlashChipSize(),unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),
                unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
  pinMode(board::qtPower,OUTPUT);digitalWrite(board::qtPower,HIGH);delay(100);
  bootStage(BootEncoder);
  Wire.begin(board::sda,board::scl);Wire.setClock(100000);Wire.setTimeOut(10);
  encoderOK=encoder.begin(board::encoderAddress);
  if(encoderOK){encoder.pinMode(24,INPUT_PULLUP);encoderPosition=encoder.getEncoderPosition();}
  else Serial.println("Encoder missing: QT cable and encoder A0 bridge -> 0x37.");
  device.reset(0,am1::Ready,millis());
  bootStage(BootCard);
  player.cardOK=mountCard();
  bootStage(BootIdentity);
  char hardwareID[13];snprintf(hardwareID,sizeof(hardwareID),"%012llx",(unsigned long long)ESP.getEfuseMac());
  if(!identity.begin(hardwareID))startupError("Identity error","Service required. Do not erase flash.");
  appLink.begin(hardwareID,identity.uuid,false);
  bootStage(BootHistory);
  const unsigned long storageStart=millis();
  openAssignedStorage();
  Serial.printf("[BOOT] storage_open_ms=%lu\n",millis()-storageStart);
  printSDStatus();
  Serial.printf("[BOOT] reset_reason=%d previous_stage=%s\n",int(esp_reset_reason()),bootLabel(previousBootStage));
  contacts.attach(device);
  device.lastTick=device.lastInteraction=device.lightStart=millis();device.lightCount=device.unread();
  alerts.observe(device,millis());
  bootStage(BootWiFi);wifi.begin(millis());
  bootStage(BootClock);
  configTzTime("CST6CDT,M3.2.0,M11.1.0","time.cloudflare.com","pool.ntp.org"); // Required for certificate validity checks.
  bootStage(BootContacts);
  bootStage(BootReady);
  Serial.printf("[BTN] PLAY GPIO%d=%s REC GPIO%d=%s DIAL=%s\n",
    board::play,digitalRead(board::play)?"HIGH":"LOW",board::record,digitalRead(board::record)?"HIGH":"LOW",
    !encoderOK?"missing":encoder.digitalRead(24)?"HIGH":"LOW");
  Serial.printf("Wi-Fi ready; free internal RAM: %u\n",unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
  help();
}
void loop(){
  LoopStage timing{"loop"};
  am1::loopProgress();
  serviceFirmwareTrial({});
  uint32_t now=millis();
  if(usbMode){serviceUSB(now);delay(1);return;}
  if(recorder.active()){
    if(!recorder.service())restoreDraft(recorder.error);
    else{device.recordedMs=recorder.duration();device.micLevel=recorder.level;device.micClipped=recorder.clipped;}
  }
  player.progress(device);
  // Recorder cleanup can update lastInteraction and noticeStart after loop entry.
  now=millis();
  device.tick(now);
  if(playKey.poll(digitalRead(board::play)==LOW,now,"PLAY",Serial))control('p',0,now);
  bool wasRecordDown=recordKey.down;
  if(recordKey.poll(digitalRead(board::record)==LOW,now,"REC",Serial) && !recordPendingOrActive())control('c',0,now);
  if(wasRecordDown && !recordKey.down){
    pendingControl.recordReleased();
    if(device.recording())device.finishRequested=true;
  }
  static uint32_t lastEncoder=0;
  if(encoderOK && now-lastEncoder>=10){
    lastEncoder=now;int32_t next=encoder.getEncoderPosition();
    // Clockwise advances down the list; counterclockwise moves up.
    if(next!=encoderPosition){int64_t delta=int64_t(next)-encoderPosition;control('b',int(std::max(int64_t(-24),std::min(int64_t(24),delta))),now);encoderPosition=next;}
    if(knobKey.poll(!encoder.digitalRead(24),now,"DIAL",Serial))control('k',0,now);
  }
  if(usbMode){delay(1);return;}
  // One command per loop prevents pasted serial input from starving audio capture.
#if AM1_BENCH_CONTROLS
  if(Serial.available())command(Serial.read(),now);
#endif
  if(usbMode){delay(1);return;}
  alertSound.service(millis());
  if(pendingControl.input && !alertSound.active())finishControl(millis());
  if(usbMode){delay(1);return;}
  if(recorder.active() && (device.finishRequested || recorder.full() ||
      firmwareTrial.mustFinishCapture(esp_timer_get_time()/1000)))finishCapture();
  digitalWrite(board::led,device.light(millis())?HIGH:LOW);
  // Also protect the 30 ms before the press debounces.
  if(!recordPendingOrActive() && !(recordKey.raw && !recordKey.down))serviceBackground();
  if(pendingControl.input!='c')serviceDisplay();
  delay(1);
}
void serviceBackground(){
  if(!alertSound.active() && !pendingControl.input)player.service(device);
  LoopStage timing{"network"};
  const bool uploading=uploader.busy();
  serviceUpload(millis());
  bool audioBusy=device.recording() || device.playback==am1::Playing || alertSound.active() || pendingControl.input;
  const time_t wallTime=time(nullptr);
  const bool connected=WiFi.status()==WL_CONNECTED;
  const bool online=am1app::networkReady(connected,wallTime);
  static bool waitingForClock=false;
  if(connected && !online && !waitingForClock)Serial.println("[NET] waiting for clock");
  if(online && waitingForClock)Serial.println("[NET] clock ready");
  waitingForClock=connected && !online;
  const uint32_t linkNow=millis();
  const bool networkAllowed=LinkScheduler::backgroundAllowed(online,audioBusy || recorder.active(),linkNow-device.lastInteraction)
      && !uploader.busy() && device.view!=am1::WiFiSettings && !device.confirmingDeletion();
  const bool linkedBefore=appLink.operational();
  const bool inboxReady=storage.ready && contacts.ready && appLink.messageAllowlist() && *appLink.messageCredential();
  const auto turn=links.next(uploading,networkAllowed && !firmwareUpdater.ownsConnection(),
      inboxReady && inbox.due(linkNow),appLink.busy(),groupService.inExchange());
  links.service(turn,[&](bool allowed){
    inbox.service(linkNow,device,storage,contacts,allowed,identity.uuid,appLink.messageCredential());
    if(inbox.savingMessage())storage.invalidateId();
    if(inbox.takeCredentialCheck())appLink.checkMessageCredential();
    return inbox.busy();
  },[&](bool allowed){
    if(!firmwareUpdater.ownsConnection())appLink.service(linkNow,wallTime,allowed,player.cardOK,storage.ready);
    return appLink.busy();
  },[&](bool allowed){
    groupService.service(linkNow,groups,device,groupHistory,allowed && storage.ready && appLink.operational(),
        identity.uuid,appLink.messageCredential());
    if(groupService.savingMessage())storage.invalidateId();
  });
  static bool checkingLink=false;
  if(checkingLink!=appLink.checkingLink()){
    checkingLink=appLink.checkingLink();
    if(checkingLink)device.notify("Checking app link",millis());
  }
  if(linkedBefore && !appLink.operational()){
    // No more input, display frames, USB export or writes against this archive.
    groupService.clearAssignment();player.stop();inbox.clearAssignment(millis());tft.fillScreen(ILI9341_BLACK);
    if(storage.ready && !SD.rename("/am1-owner.bin","/am1-revoked.bin"))
      startupError("Archive locked","Remove SD card before restarting.");
    ESP.restart();
    return;
  }
  if(!linkedBefore && appLink.operational()){
    openAssignedStorage();
    contacts.attach(device);
    displayRow=240;
  }
  timing.next("groupRefresh");
  if(groups.ready && storage.ready && appLink.operational()){
    // A directory-level I/O failure can still prevent a complete scan.
    static bool retryHistory=false;
    static uint32_t failedAt=0;
    if(groupHistory.changed() && (!retryHistory || millis()-failedAt>=5000)){
      retryHistory=!groupHistory.refresh();
      if(retryHistory){
        failedAt=millis();
        device.notify("Group read failed",failedAt);
      }
    }
  }
  timing.next("network");
  static const char* lastReceiveError="";
  if(strcmp(lastReceiveError,inbox.error())){
    lastReceiveError=inbox.error();
    if(lastReceiveError[0])Serial.printf("Incoming: %s\n",lastReceiveError);
    if(!strcmp(lastReceiveError,"Messages unavailable"))device.notify(lastReceiveError,millis());
  }
  alerts.observe(device,millis());
  if(alerts.due(device,millis(),!storage.ready || !player.cardOK || device.confirmingDeletion() || device.threadList() || recorder.active() || uploader.busy() || inbox.busy() || groupService.busy() || alertSound.active())){
    player.stop();wifi.prepareAudio(millis());inbox.suspend(millis());
    firmwareUpdater.suspend();
    appLink.suspend(millis());
    alerts.attempted(millis());alertSound.begin(device.volumePercent,millis());
  }
  alertSound.service(millis());
  audioBusy=device.recording() || device.playback==am1::Playing || alertSound.active() || pendingControl.input;
  wifi.service(millis(),groupService.busy() || firmwareUpdater.ownsConnection() || appLink.busy() || (uploader.busy() && !uploader.waitingToRetry()) || inbox.busy() || audioBusy,device.view==am1::WiFiSettings);
  const bool canPrompt=!audioBusy && !uploader.busy() && device.playback==am1::Idle &&
      (device.view==am1::Contacts || (device.view==am1::SettingsMenu && !wifi.model.hasSaved));
  if(networkPrompt.update(wifi.model,millis(),appLink.operational(),canPrompt))
    Serial.printf("[WIFI] prompt=shown saved=%d\n",wifi.model.hasSaved);
  if(findingNetwork && wifi.model.connected){
    findingNetwork=false;
    device.view=am1::Contacts;
    device.wake(millis());
    device.notify(wifi.model.notice,millis());
  }
  timing.next("storage");
  static uint32_t lastPersist=0,lastSpace=0;
  if(!uploader.busy() && !inbox.busy() && !audioBusy && storage.ready && millis()-lastPersist>=3000){
    lastPersist=millis();
    if(!storage.save(device))device.notify(storage.error,millis());
    // Reconcile smaller metadata writes and interrupted transfers while idle.
    if(millis()-lastSpace>=30000){storage.space(device);lastSpace=millis();}
    if(!groupService.savingMessage())storage.prepareId(device.nextId);
  }
  timing.next("ota");
  // Existing services have first use of the TLS slot between firmware ranges.
  const am1::BoxActivity activity{
    recorder.active() || device.recording(), device.playback==am1::Playing || alertSound.active() || bool(pendingControl.input),
    uploader.busy() || inbox.busy() || groupService.busy(), device.saving || device.deleteRequested || inbox.savingMessage(),
    usbMode || usbDrive.mounted(), firmwareTrial.pendingVerification()
  };
  am1::loopProgress(); // Audio and network work completed. OTA advances one step.
  if(firmwareTrial.updates.readable())firmwareUpdater.service(millis(),activity,online,networkAllowed && !appLink.busy() && !groupService.busy(),identity.uuid,appLink.messageCredential());
  if (firmwareUpdater.currentState()==am1firmware::InstallerState::ReadyToReboot) ESP.restart();
}
void serviceDisplay(){
  LoopStage timing{"display"};
  if(displayRow>=240 && millis()-lastFrame>=150){drawScreen(millis());lastFrame=millis();}
  if(displayRow<240){
    drawBand();
    if(!recordPendingOrActive() && !alertSound.active() && !pendingControl.input)player.service(device);
    alertSound.service(millis());
  }
}
