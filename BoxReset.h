#pragma once

#include <stdint.h>
#include <string.h>
#include <Preferences.h>
#include <nvs.h>

namespace am1 {
enum class ResetStage { Idle, ErasingCard, ClearingSetup, Unavailable };

// Separate from the pairing and Wi-Fi namespaces. An interrupted reset must
// stay out of normal boot, even after the old FAT directory has disappeared.
class BoxReset {
  static bool setStage(const char* value) {
    Preferences journal;
    char verified[8]{};
    return journal.begin("am1-reset",false) && journal.putString("stage",value)==strlen(value)
        && journal.getString("stage",verified,sizeof(verified))==strlen(value)+1
        && !strcmp(verified,value);
  }
  static bool clearNamespace(const char* name) {
    Preferences prefs;
    return prefs.begin(name,false) && prefs.clear();
  }
public:
  static ResetStage stage() {
    // An absent key is a normal boot. A failed NVS read must keep the archive closed.
    nvs_handle_t handle;
    esp_err_t result=nvs_open("am1-reset",NVS_READONLY,&handle);
    if (result==ESP_ERR_NVS_NOT_FOUND) return ResetStage::Idle;
    if (result!=ESP_OK) return ResetStage::Unavailable;
    char value[8]{};
    size_t size=sizeof(value);
    result=nvs_get_str(handle,"stage",value,&size);
    nvs_close(handle);
    if (result==ESP_ERR_NVS_NOT_FOUND) return ResetStage::Idle;
    if (result!=ESP_OK) return ResetStage::Unavailable;
    if (!strcmp(value,"card")) return ResetStage::ErasingCard;
    if (!strcmp(value,"setup")) return ResetStage::ClearingSetup;
    return ResetStage::Unavailable;
  }

  // Called only after a local confirmation, including retries after power loss.
  static bool eraseCard(bool (*eraseAndFormat)()) {
    return setStage("card") && eraseAndFormat() && setStage("setup");
  }
  static bool finishSetup() {
    Preferences journal;
    return stage()==ResetStage::ClearingSetup && journal.begin("am1-reset",false)
        && clearNamespace("am1-wifi") && clearNamespace("am1-box")
        && journal.remove("stage") && !journal.isKey("stage");
  }
};

// The dial opens the warning. A button already held as it appears cannot confirm.
class ResetConfirmation {
  bool released=false, holding=false;
  uint32_t since=0;
public:
  bool confirmed(bool recordDown,uint32_t now) {
    if (!recordDown) { released=true; holding=false; return false; }
    if (!released) return false;
    if (!holding) { holding=true; since=now; }
    return now-since>=3000;
  }
};
}
