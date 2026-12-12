// AM-1 S3 FeatherWing (no PSRAM): recording, SD playback, and private box-to-box HTTPS messaging.
#include <SPI.h>
#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ILI9341.h>
#include <Adafruit_seesaw.h>
#include "DeviceIdentity.h"
#include <time.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#include "BoardConfig.h"
#include "Experience.h"
#include "SdPlayer.h"
#include "MicRecorder.h"
#include "Storage.h"
#include "ContactsUI.h"
#include "DisplayCanvas.h"
#include "WiFiSettings.h"
#include "WiFiUI.h"
#include "MessageUploader.h"
#include "MessageReceiver.h"
#include "NotificationSound.h"
#include "USBDrive.h"
#include "ContactSettingsUI.h"
#include "RelayEndpoint.h"
#include "AppLinkUI.h"
#include "FirstRunUI.h"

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
MessageUploader uploader;
MessageReceiver inbox(am1app::logDiscardedRelayAudio);
ContactManager contacts;ContactSettingsUI contactUI(canvas);
am1contacts::Model screenContacts;ContactBook screenBook;
DeviceIdentity identity;
am1app::AppLink appLink;
am1app::AppLinkUI appLinkUI(canvas);
am1app::Frame screenLink; bool showLink=false;
FirstRun firstRun(identity,contacts.setupTransport(),contacts.model.keyboard);
FirstRunUI firstRunUI(canvas);FirstRun::Frame screenSetup;bool screenFirstRun=false;
bool identityAttached=false;
char deviceIdentity[37]={};
am1::Draft previousDraft;
int displayRow=240;
am1::Experience screenDevice;
am1wifi::Model screenWiFi;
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
void hushAlert(uint32_t now){
  if(alertSound.active()){alertSound.stop();alerts.attempted(now);}
  alerts.interact(now);
}
bool routeContacts(char input,int delta,uint32_t now){
  if(device.view!=am1::ContactSettings)return false;
  bool asleep=!device.awake;device.wake(now);if(asleep)return true;
  contacts.input(input,delta,now,device);
  if(contacts.model.exit){contacts.model.exit=false;device.view=am1::SettingsMenu;device.settingsItem=3;}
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
    device.view=am1::SettingsMenu;device.settingsItem=1;
  }
  return true;
}
void browseAction(int delta,uint32_t now){
  hushAlert(now);
  if(uploader.busy()){device.wake(now);return;}
  if(!routeContacts('b',delta,now) && !routeWiFi('b',delta,now))device.browse(delta,now);
  if(device.view==am1::SettingsMenu && device.settingsItem==2 && player.cardOK)storage.space(device);
}
void playPressAction(uint32_t now){
  hushAlert(now);
  if(uploader.busy()){device.wake(now);return;}
  if(routeContacts('p',0,now) || routeWiFi('p',0,now))return;
  contacts.suspend();
  inbox.suspend(now);
  if(device.current() && !device.recording())wifi.prepareAudio(now);
  device.play(now);
}
void drawScreen(uint32_t now){
  static const char* wifiNotice="";static uint32_t wifiNoticeSince=0;
  if(strcmp(wifiNotice,wifi.model.notice)){wifiNotice=wifi.model.notice;wifiNoticeSince=now;}
  if(wifi.model.notice[0] && now-wifiNoticeSince>=2200){wifi.model.notice="";wifiNotice="";}
  screenFirstRun=firstRun.active();if(screenFirstRun)screenSetup=firstRun.frame(wifi.model.connected);
  screenDevice=device;screenDevice.freeze();screenContacts=contacts.model;screenBook=contacts.book;screenWiFi=wifi.model;screenTime=now;
  showLink=!screenFirstRun && am1app::showAppLinkFrame(screenDevice,appLink.operational(),now);
  if(showLink)screenLink=appLink.frame(now,time(nullptr));
  snprintf(screenNetwork,sizeof(screenNetwork),"%s",wifi.label());
  screenEncoder=encoderOK;screenCard=player.cardOK && storage.ready;displayRow=0;
  screenSDStatus=player.cardOK?"SD state error":"SD mount failed";
  screenSDDetail=player.cardOK?storage.error:"Restart with SD card";
}
void drawBand(){
  canvas.beginBand(displayRow);
  if(screenDevice.view==am1::WiFiSettings && screenDevice.awake)wifiUI.draw(screenWiFi,screenTime,displayRow,displayRow+DisplayCanvas::bandRows);
  else if(screenFirstRun)firstRunUI.draw(screenSetup,displayRow,displayRow+DisplayCanvas::bandRows);
  else if(showLink)appLinkUI.draw(screenLink,screenWiFi.connected,screenDevice.view==am1::AppLinkSettings,displayRow,displayRow+DisplayCanvas::bandRows);
  else if(screenDevice.view==am1::ContactSettings && screenDevice.awake)contactUI.draw(screenContacts,screenBook,screenTime,displayRow,displayRow+DisplayCanvas::bandRows,strstr(screenNetwork,"connected") && !strstr(screenNetwork,"disconnected"));
  else ui.draw(screenDevice,screenTime,screenEncoder,screenCard,screenNetwork,screenSDStatus,screenSDDetail,displayRow,displayRow+DisplayCanvas::bandRows);
  tft.drawRGBBitmap(0,displayRow,canvas.getBuffer(),320,DisplayCanvas::bandRows);
  displayRow+=DisplayCanvas::bandRows;
}
void showSaving(){
  drawScreen(millis());while(displayRow<240){drawBand();yield();}
}
void restoreDraft(const char* reason){
  recorder.release();device.drafts[device.selectedContact]=previousDraft;
  device.finishRequested=false;device.saving=false;device.lastInteraction=millis();
  device.notify(reason,millis());Serial.println(reason);displayRow=240;
}
void finishCapture(){
  recorder.stop();
  if(recorder.lostAudio()){restoreDraft(recorder.error);return;}
  if(recorder.duration()<500){restoreDraft("Too short; try again");return;}
  device.saving=true;showSaving();
  char path[64];
  if(!recorder.finalize(path,sizeof(path))){restoreDraft(recorder.error);return;}
  if(!device.finishRecording(recorder.duration(),path,millis())){restoreDraft("Recording error");return;}
  if(!storage.save(device)){restoreDraft("Index save failed");return;}
  Serial.printf("Saved %s (%lu ms); peak clipping: %s\n",path,(unsigned long)recorder.duration(),recorder.clipped?"YES":"no");
  bool quiet=recorder.peakLevel==0;recorder.release();storage.space(device);
  device.notify(quiet?"Saved; check mic":"Recording saved",millis());displayRow=240;
}
void recordPressAction(uint32_t now){
  hushAlert(now);
  if(uploader.busy()){uploader.cancel();return;}
  if(routeContacts('c',0,now) || routeWiFi('c',0,now))return;
  contacts.suspend();
  inbox.suspend(now);
  if(device.view==am1::History || device.view==am1::DiskMenu || device.view==am1::SettingsMenu || device.view==am1::VolumeEdit || device.view==am1::AppLinkSettings || device.confirmingDeletion()){device.record(now);player.stop();return;}
  if(device.view!=am1::Contacts || !device.isContact() || !device.contactActive[device.selectedContact])return;
  if(device.recording()){device.record(now);return;}
  player.stop();device.stop();
  if(!player.cardOK || !storage.ready){device.notify("SD unavailable",now);return;}
  if(!contacts.book.ready){device.notify("Contacts unavailable",now);return;}
  if(!storage.canFit(Storage::recordingAdmissionBytes)){device.notify("SD full; free space",now);return;}
  int id=storage.unusedId(device.nextId);
  if(id<0){device.notify("Audio IDs exhausted",now);return;}
  previousDraft=*device.draft();
  wifi.prepareAudio(now);
  if(!recorder.begin(id)){
    device.notify(recorder.error,millis());Serial.println(recorder.error);
    Serial.printf("[MIC] free internal RAM=%u; largest block=%u bytes\n",
      unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)),unsigned(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
    return;
  }
  device.nextId=id;device.record(millis());
  if(!device.recording())recorder.release();
}
void mountUSB(uint32_t now){
  device.usbRequested=false;
  if(!usbReady || !player.cardOK){device.notify("Check USB / SD",now);return;}
  if(recorder.active() || device.recording() || uploader.busy()){device.notify("Finish current task",now);return;}
  player.stop();device.stop();hushAlert(now);inbox.suspend(now);contacts.suspend();
  // Save and close all app files before exposing a stable, read-only card snapshot.
  if(storage.ready && !storage.save(device)){device.notify(storage.error,now);return;}
  wifi.prepareAudio(now);
  device.view=am1::USBExport;device.wake(now);showSaving(); // Last TFT SPI access before export.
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
  bool done=knobKey.pressed(encoderOK && !encoder.digitalRead(24),now);
  playKey.pressed(digitalRead(board::play)==LOW,now);
  recordKey.pressed(digitalRead(board::record)==LOW,now);
  if(Serial.available()){char c=Serial.read();if(c=='k')done=true;}
  if(done)leaveUSB();
}
void dialPressAction(uint32_t now){
  hushAlert(now);
  if(uploader.busy()){device.wake(now);return;}
  if(routeContacts('k',0,now) || routeWiFi('k',0,now))return;
  contacts.suspend();
  inbox.suspend(now);
  device.click(now);
  if(device.usbRequested){mountUSB(now);return;}
  if(device.view==am1::WiFiSettings)wifi.model.open();
  if(device.view==am1::ContactSettings)contacts.model.open();
  if(device.playback!=am1::Playing)player.stop();
  if(device.deleteRequested){
    device.deleteRequested=false;player.stop();
    bool all=device.view==am1::ClearConfirm;
    if(storage.eraseHistory(device,all,device.deleteId,now)){
      device.cancelDeletion();device.notify(storage.error[0]?storage.error:all?"History cleared":"Message deleted",millis());
    }else{device.confirmChoice=0;device.notify(storage.error,millis());}
    Serial.println(device.notice);return;
  }
  if(device.sendRequested){
    device.sendRequested=false;
    if(!player.cardOK || !storage.ready){device.notify("SD unavailable",now);return;}
  if(!contacts.book.ready){device.notify("Contacts unavailable",now);return;}
    if(WiFi.status()!=WL_CONNECTED){device.notify("Connect Wi-Fi first",now);return;}
    if(!storage.save(device)){device.notify("Save failed",now);return;}
    if(!identity.ready){device.notify("Device ID missing",now);return;}
    wifi.prepareAudio(now); // Keep scans/reconnects out of this transfer as well.
    if(!uploader.begin(device.draft()->message,relay::host,relay::port,identity.token,deviceIdentity,contacts.book.items[device.selectedContact].uuid,millis())){
      device.notify(uploader.error(),millis());uploader.reset();return;
    }
    device.sending=true;device.sendPercent=0;device.sendPhase=uploader.phase();device.wake(millis());
  }
}
void finishControl(uint32_t now){
  bool released=false;char input=pendingControl.take(released);
  if(!input)return;
  alertSound.stop(); // Release I2S0 before the microphone or WAV player claims it.
  if(input=='p')playPressAction(now);
  else if(input=='c')recordPressAction(now);
  else if(input=='k')dialPressAction(now);
  if(input=='c' && released && device.recording())device.finishRequested=true;
}
void control(char input,int delta,uint32_t now){
  appLink.suspend(now); // Release TLS before any explicit contact/send/audio/USB action.
  if(firstRun.active()){
    device.wake(now);
    if(device.view==am1::WiFiSettings){routeWiFi(input,delta,now);if(device.view!=am1::WiFiSettings)device.view=am1::Contacts;}
    else{firstRun.input(input,delta);if(firstRun.openWiFi){firstRun.openWiFi=false;device.view=am1::WiFiSettings;wifi.model.open();}}
    return;
  }
  finishControl(now);
  if(usbMode)return;
  hushAlert(now);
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
    if(device.playback==am1::Playing || uploader.busy() || contacts.busy() || inbox.busy())return;
    player.stop();
    alertSound.begin(device.volumePercent,now,am1sound::Kind::Dial);
    return;
  }
  // Freeze WAV output during the short cue; preserve the current position and
  // Playing/Paused state so the eventual action still toggles correctly.
  player.stop();contacts.suspend();inbox.suspend(now);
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
    int contact=uploader.contact();am1::Draft draftBefore=device.drafts[contact];
    storage.stamp(device.drafts[contact].message,uint32_t(time(nullptr)));
    if(device.completeSend(contact,uploader.id(),now)){
      if(!storage.save(device)){device.drafts[contact]=draftBefore;device.notify("Queued; sync failed",millis());}
      storage.space(device);
    }else device.notify(storage.error[0]?storage.error:"Queued; draft kept",millis());
    Serial.printf("Relay acknowledged queue receipt %s\n",uploader.receipt());
  }else{device.notify(uploader.error(),now);Serial.println(uploader.error());}
  uploader.reset();
}
void printReceiver(){
  Serial.printf("Relay: https://%s/api/messages\n",relay::host);
  Serial.printf("Box UUID: %s; name: %s\n",deviceIdentity,identity.name);
  Serial.println("Record, preview with Play, click dial to send. Failed sends keep the draft.");
  Serial.println("Queued means stored on the relay; it does not mean received or heard yet.");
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
  if(!storage.ready)Serial.println("[SD] Keep /am1-net and its WAV files. Back up the card before repairing saved state.");
}
void help(){
  Serial.println("AM-1 S3 FeatherWing: voice recording, WAV playback, and private HTTPS relay.");
  Serial.println("[ / ] scroll, p play/pause, c record/finish/back, k dial click, z sleep, w wake, s SD status, ? help.");
  Serial.println("Hold Record to capture; release to finish. Limit 60 seconds. Hold again to retry.");
  Serial.println("Settings > Wi-Fi: scan, enter password with dial, Play to connect. Record changes keyboard case/group.");
  Serial.println("Unread received messages: soft bleep on arrival and every minute while idle. Volume 0 mutes it.");
  Serial.println("Settings > Contacts: six-digit invitations, requests, nicknames, and removal. No PIN required.");
  Serial.println("Settings > Disk > Mount USB exports read-only SD. Eject on computer, then dial Done (serial k). Audio/messaging pause during export.");
  printReceiver();
}
void command(char c,uint32_t now){
  switch(c){
    case '[':control('b',-1,now);break;case ']':control('b',1,now);break;
    case 'p':control('p',0,now);break;case 'c':control('c',0,now);break;case 'k':control('k',0,now);break;
    case 's':
      if(device.recording() || device.playback==am1::Playing || alertSound.active() || uploader.busy() || inbox.busy())Serial.println("[SD] Stop audio/transfer, then send s again.");
      else printSDStatus();
      break;
    case 'z':pendingControl=am1sound::Pending{};hushAlert(now);if(!uploader.busy())device.sleep();break;case 'w':hushAlert(now);device.wake(now);break;case '?':if(!device.recording())help();break;
  }
}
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
void updateAppContacts(){
  if(!appLink.takeAllowlistChange())return;
  int skipped=contacts.setAppAllowlist(appLink.relayAllowlist(),device);
  if(skipped)Serial.printf("[AM1APP] {\"event\":\"contact_book_full\",\"skipped\":%d}\n",skipped);
}
void attachIndependentIdentity(){
  if(identityAttached || !identity.ready)return;
  snprintf(deviceIdentity,sizeof(deviceIdentity),"%s",identity.uuid);
  if(storage.ready){if(contacts.book.beginIndependent(deviceIdentity,identity.legacyUUID,identity.name))contacts.book.attach(device);else device.notify(contacts.book.error,millis());}
  contacts.configure(relay::host,identity.token,deviceIdentity);inbox.contactBook(contacts.book);
  inbox.configure(relay::host,relay::port,identity.token,deviceIdentity);identityAttached=true;
  Serial.printf("Box UUID: %s; first-run registration: %s\n",deviceIdentity,identity.registered?"saved":"pending");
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
  // Show progress before SD/I2C/Wi-Fi setup, so a later stall isn't a blank TFT.
  ScreenStyle bootScreen(tft);bootScreen.text("AM-1",12,16,2,ScreenStyle::yellow);
  bootScreen.text("Starting display, card and controls...",12,52,1,ScreenStyle::white,49);
  Serial.printf("AM-1 S3 FeatherWing UX r6 contact management. Flash: %u; free internal RAM: %u; largest block: %u\n",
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
  bootStage(BootHistory);
  if(player.cardOK){if(!storage.begin(device))device.notify(storage.error,millis());}
  else{device.health=am1::Missing;device.notify("SD mount failed",millis());}
  printSDStatus();
  Serial.printf("[BOOT] Reset reason=%d; previous boot reached: %s\n",int(esp_reset_reason()),bootLabel(previousBootStage));
  device.lastTick=device.lastInteraction=device.lightStart=millis();device.lightCount=device.unread();
  alerts.observe(device,millis());
  bootStage(BootWiFi);wifi.begin(millis());
  bootStage(BootIdentity);
  char hardwareID[13];snprintf(hardwareID,sizeof(hardwareID),"%012llx",(unsigned long long)ESP.getEfuseMac());
  if(!identity.begin(hardwareID)){Serial.println(identity.error);device.notify(identity.error,millis());}
  appLink.begin(hardwareID,identity.uuid,player.cardOK && storage.ready);
  firstRun.begin();
  bootStage(BootClock);
  configTzTime("CST6CDT,M3.2.0,M11.1.0","time.cloudflare.com","pool.ntp.org"); // Required for certificate validity checks.
  bootStage(BootContacts);
  attachIndependentIdentity();
  updateAppContacts();
  bootStage(BootReady);
  Serial.printf("Wi-Fi ready; free internal RAM: %u\n",unsigned(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
  help();
}
void loop(){
  uint32_t now=millis();
  if(usbMode){serviceUSB(now);delay(1);return;}
  if(recorder.active()){
    if(!recorder.service())restoreDraft(recorder.error);
    else{device.recordedMs=recorder.duration();device.micLevel=recorder.level;device.micClipped=recorder.clipped;}
  }
  player.progress(device);device.tick(now);
  if(playKey.pressed(digitalRead(board::play)==LOW,now))control('p',0,now);
  bool wasRecordDown=recordKey.down;
  if(recordKey.pressed(digitalRead(board::record)==LOW,now))control('c',0,now);
  if(wasRecordDown && !recordKey.down){
    pendingControl.recordReleased();
    if(device.recording())device.finishRequested=true;
  }
  static uint32_t lastEncoder=0;
  if(encoderOK && now-lastEncoder>=10){
    lastEncoder=now;int32_t next=encoder.getEncoderPosition();
    // Clockwise advances down the list; counterclockwise moves up.
    if(next!=encoderPosition){int64_t delta=int64_t(next)-encoderPosition;control('b',int(std::max(int64_t(-24),std::min(int64_t(24),delta))),now);encoderPosition=next;}
    if(knobKey.pressed(!encoder.digitalRead(24),now))control('k',0,now);
  }
  if(usbMode){delay(1);return;}
  // One command per loop prevents pasted serial input from starving audio capture.
  if(Serial.available())command(Serial.read(),now);
  if(usbMode){delay(1);return;}
  alertSound.service(millis());
  if(pendingControl.input && !alertSound.active())finishControl(millis());
  if(usbMode){delay(1);return;}
  if(recorder.active() && (device.finishRequested || recorder.full()))finishCapture();
  digitalWrite(board::led,device.light(millis())?HIGH:LOW);
  if(!device.recording() && !alertSound.active() && !pendingControl.input)player.service(device);
  serviceUpload(millis());
  attachIndependentIdentity();
  bool setupActive=firstRun.active();
  firstRun.service(relay::host,millis(),WiFi.status()==WL_CONNECTED,device.view!=am1::WiFiSettings);
  if(setupActive){device.wake(millis());if(!firstRun.active()){contacts.forceSync();device.selectFirst();device.notify("Setup complete",millis());}}
  bool audioBusy=device.recording() || device.playback==am1::Playing || alertSound.active() || pendingControl.input;
  bool backgroundQuiet=millis()-device.lastInteraction>=2000;
  if(!firstRun.active() && !appLink.busy())contacts.service(millis(),device,WiFi.status()==WL_CONNECTED,!uploader.busy() && !inbox.busy() && !audioBusy && device.view!=am1::WiFiSettings && !device.confirmingDeletion() && identity.ready,backgroundQuiet);
  inbox.service(millis(),device,storage,backgroundQuiet && !appLink.busy() && !firstRun.active() && !contacts.busy() && contacts.book.ready && !uploader.busy() && !audioBusy && device.view!=am1::WiFiSettings && !device.confirmingDeletion() && identity.ready && WiFi.status()==WL_CONNECTED,appLink.relayAllowlist());
  bool appAllowed=backgroundQuiet && !firstRun.active() && identity.ready && WiFi.status()==WL_CONNECTED
      && !audioBusy && !recorder.active() && !uploader.busy() && !contacts.busy() && !inbox.busy()
      && device.view!=am1::WiFiSettings && !device.confirmingDeletion();
  appLink.service(millis(),time(nullptr),appAllowed,player.cardOK,storage.ready);
  updateAppContacts();
  static const char* lastReceiveError="";
  if(strcmp(lastReceiveError,inbox.error())){
    lastReceiveError=inbox.error();if(lastReceiveError[0])Serial.printf("Incoming: %s\n",lastReceiveError);
  }
  alerts.observe(device,millis());
  if(alerts.due(device,millis(),firstRun.active() || !storage.ready || !player.cardOK || device.confirmingDeletion() || device.view==am1::ContactSettings || contacts.busy() || recorder.active() || uploader.busy() || inbox.busy() || alertSound.active())){
    player.stop();wifi.prepareAudio(millis());inbox.suspend(millis());
    appLink.suspend(millis());
    alerts.attempted(millis());alertSound.begin(device.volumePercent,millis());
  }
  alertSound.service(millis());
  audioBusy=device.recording() || device.playback==am1::Playing || alertSound.active() || pendingControl.input;
  wifi.service(millis(),appLink.busy() || contacts.busy() || uploader.busy() || inbox.busy() || audioBusy,device.view==am1::WiFiSettings);
  static uint32_t lastPersist=0;
  if(!contacts.busy() && !uploader.busy() && !inbox.busy() && !audioBusy && storage.ready && millis()-lastPersist>=3000){
    lastPersist=millis();if(!storage.save(device))device.notify(storage.error,millis());
  }
  static uint32_t lastFrame=0;
  if(displayRow>=240 && millis()-lastFrame>=150){drawScreen(millis());lastFrame=millis();}
  if(displayRow<240){
    drawBand();
    if(!device.recording() && !alertSound.active() && !pendingControl.input)player.service(device);
    alertSound.service(millis());
  }
  delay(1);
}
