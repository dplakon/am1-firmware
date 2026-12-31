#pragma once
#include <WiFi.h>
#include <Preferences.h>
#include <esp_wifi.h>
#include "WiFiModel.h"
#include "NetworkMemory.h"

// Only called from the Arduino loop. No app state is modified from Wi-Fi events.
// Scans and association are asynchronous; no wait-for-connection loops.
class WiFiSettings {
  networkMemory::Operation association, scan;
  Preferences preferences;
  am1wifi::Credentials saved,attempt;
  bool preferencesOK=false,radioStarted=false,autoEnabled=true;
  bool manual=false,launched=false;
  uint32_t attemptStart=0,lastRetry=0,lastPoll=0,scanStart=0;
  static constexpr uint32_t connectTimeout=20000,retryInterval=60000;

  bool startRadio(){
    if(radioStarted)return true;
    networkMemory::Operation radio;
    radio.start("wifi");
    radio.record("radio","before");
    WiFi.persistent(false); // The SDK must not save unsuccessful credentials.
    WiFi.useStaticBuffers(false);
    WiFi.setHostname("am1-feather-s3");
    WiFi.setAutoReconnect(false); // Reconnect only when audio is idle.
    radioStarted=WiFi.mode(WIFI_STA);
    if(radioStarted){WiFi.setAutoReconnect(false);WiFi.setScanTimeout(12000);}
    else model.notice="Restart for Wi-Fi";
    radio.record("radio","after",radioStarted ? "" : "radio_failed");
    return radioStarted;
  }
  void stopScan(const char* reason="cancelled"){
    if(!model.scanning)return;
    esp_wifi_scan_stop();WiFi.scanDelete();model.scanning=false;
    scan.record("scan","after",reason);
  }
  void disconnect(uint32_t now,const char* reason="cancelled"){
    stopScan();
    if(launched && model.connecting)association.record("join","after",reason);
    if(radioStarted){
      networkMemory::Operation radio;
      radio.start("wifi");
      radio.record("disconnect","before");
      bool disconnected=WiFi.disconnect(false,true,0); // Clear SDK RAM credentials, not app NVS.
      radio.record("disconnect","after",disconnected ? "" : "disconnect_failed");
    }
    model.connected=model.connecting=false;model.ip[0]=0;launched=false;lastRetry=now;
    am1wifi::wipe(attempt);
  }
  void beginAttempt(const am1wifi::Credentials& credentials,bool userRequest,uint32_t now){
    if(!credentials.valid()){model.notice="Re-enter Wi-Fi";model.page=am1wifi::Home;return;}
    disconnect(now);
    if(!startRadio()){model.page=am1wifi::Home;return;}
    attempt=credentials;manual=userRequest;attemptStart=now;launched=false;
    model.connecting=true;am1wifi::copy(model.activeSSID,attempt.ssid);model.notice="";
  }
  bool saveConnected(){
    if(model.hasSaved && !memcmp(&saved,&attempt,sizeof(saved)))return true;
    if(!preferencesOK || preferences.putBytes("network",&attempt,sizeof(attempt))!=sizeof(attempt))return false;
    am1wifi::Credentials check;
    bool valid=preferences.getBytes("network",&check,sizeof(check))==sizeof(check) && !memcmp(&attempt,&check,sizeof(check));
    am1wifi::wipe(check);
    if(!valid)return false;
    saved=attempt;model.hasSaved=true;am1wifi::copy(model.savedSSID,saved.ssid);return true;
  }
  void failed(uint32_t now){
    disconnect(now,"join_timeout");
    model.notice="Check Wi-Fi setup";
    if(manual)model.page=am1wifi::JoinError;
    Serial.println("Wi-Fi connection failed or timed out; previous saved network retained.");
  }
  static am1wifi::Security security(wifi_auth_mode_t auth){
    switch(auth){
      case WIFI_AUTH_OPEN:return am1wifi::Open;
      case WIFI_AUTH_WPA2_PSK:case WIFI_AUTH_WPA_WPA2_PSK:
      case WIFI_AUTH_WPA3_PSK:case WIFI_AUTH_WPA2_WPA3_PSK:return am1wifi::Personal;
      default:return am1wifi::Unsupported;
    }
  }
public:
  am1wifi::Model model;
  void begin(uint32_t now){
    preferencesOK=preferences.begin("am1-wifi",false);
    if(preferencesOK && preferences.getBytesLength("network")==sizeof(saved) &&
       preferences.getBytes("network",&saved,sizeof(saved))==sizeof(saved) && saved.valid()){
      model.hasSaved=true;am1wifi::copy(model.savedSSID,saved.ssid);
    }else am1wifi::wipe(saved);
    startRadio();lastRetry=now;
    if(model.hasSaved)beginAttempt(saved,false,now);
    if(!preferencesOK)model.notice="Wi-Fi save error";
  }
  const char* label() const {return model.connected?"Wi-Fi connected":model.connecting?"Wi-Fi joining":"Wi-Fi offline";}
  // If audio starts while a boot/retry attempt is pending, suspend that attempt.
  // Already-established connections stay up; no new network work starts in audio.
  void prepareAudio(uint32_t now){
    stopScan();
    if(model.connecting)disconnect(now);
  }
  void service(uint32_t now,bool audioBusy,bool menuOpen){
    if(audioBusy)return; // In particular, never commit NVS flash during I2S capture.
    using namespace am1wifi;
    Request request=model.request;model.request=None;
    if(request==Scan){
      if(model.connecting)disconnect(now);
      stopScan();model.scanning=true;scanStart=now;
      scan.start("wifi");
      scan.record("scan","before");
      if(!startRadio() || WiFi.scanNetworks(true,false,false,120)==WIFI_SCAN_FAILED){
        scan.record("scan","after","scan_failed");
        model.scanning=false;model.notice="Scan failed; retry";
      }
    }else if(request==Join){beginAttempt(model.candidate,true,now);}
    else if(request==Reconnect){model.candidate=saved;beginAttempt(saved,true,now);}
    else if(request==Disconnect || request==CancelJoin){
      disconnect(now);autoEnabled=false;model.page=Home;wipe(model.candidate);
      model.notice=request==Disconnect?"Wi-Fi disconnected":"Connection canceled";
    }else if(request==CancelScan){stopScan();}
    else if(request==Forget){
      if(!preferencesOK || (preferences.isKey("network") && !preferences.remove("network"))){
        model.notice="Forget failed";
      }else{
        disconnect(now);autoEnabled=false;model.hasSaved=false;model.savedSSID[0]=model.activeSSID[0]=0;
        wipe(saved);wipe(model.candidate);model.notice="Network forgotten";
      }
    }
    if(model.scanning){
      int n=WiFi.scanComplete();
      if(n>=0){
        model.count=model.row=0;
        // Arduino's scan accessors take uint8_t indexes.
        for(int i=0;i<std::min(n,256);i++)model.addNetwork(WiFi.SSID(i).c_str(),WiFi.RSSI(i),security(WiFi.encryptionType(i)));
        WiFi.scanDelete();model.scanning=false;
        scan.record("scan","after","",n);
        model.notice=model.count?"Turn dial to choose":"No networks found";
      }else if(n==WIFI_SCAN_FAILED || now-scanStart>=12000){stopScan(n==WIFI_SCAN_FAILED ? "scan_failed" : "scan_timeout");model.notice="Scan failed; retry";}
    }
    if(model.connecting){
      // Allow the old AP to disconnect before changing credentials; avoid the
      // library's synchronous disconnect wait when switching networks.
      if(!launched && now-attemptStart>=100 && WiFi.status()!=WL_CONNECTED){
        WiFi.setMinSecurity(WIFI_AUTH_WPA2_PSK);
        association.start("wifi");
        association.record("join","before");
        WiFi.begin(attempt.ssid,attempt.security==Open?nullptr:attempt.password);launched=true;
      }
      if(launched && WiFi.status()==WL_CONNECTED && WiFi.SSID()==attempt.ssid){
        association.record("join","after");
        model.connecting=false;model.connected=true;autoEnabled=true;
        am1wifi::copy(model.ip,WiFi.localIP().toString().c_str());model.rssi=WiFi.RSSI();
        bool stored=saveConnected();model.notice=stored?"Wi-Fi saved":"Online; save failed";
        if(manual)model.page=Home;
        wipe(attempt);wipe(model.candidate);lastRetry=now;
        Serial.printf("Wi-Fi connected. IP: %s. %s\n",model.ip,stored?"Network saved.":"Credential save failed.");
      }else if(now-attemptStart>=connectTimeout){failed(now);}
    }else if(now-lastPoll>=1000){
      lastPoll=now;
      if(model.connected){
        if(WiFi.status()!=WL_CONNECTED){association.record("link","lost","wifi_lost");model.connected=false;model.ip[0]=0;lastRetry=now;model.notice="Wi-Fi lost; retrying";}
        else{model.rssi=WiFi.RSSI();am1wifi::copy(model.ip,WiFi.localIP().toString().c_str());}
      }
    }
    if(!model.connected && !model.connecting && !model.scanning && !menuOpen &&
       autoEnabled && model.hasSaved && now-lastRetry>=retryInterval)beginAttempt(saved,false,now);
  }
};
