#include "../../BoxReset.h"
#include "../../Experience.h"
#include <cassert>
#include <iostream>

int main() {
  using namespace am1;
  Experience device;
  device.view=DiskMenu;
  device.browse(2,1);
  device.click(2);
  assert(device.view==ResetWarning);
  ResetConfirmation buttons;
  assert(!buttons.confirmed(true,10) && !buttons.confirmed(true,10000));
  assert(!buttons.confirmed(false,10001) && !buttons.confirmed(true,10002));
  assert(!buttons.confirmed(true,13001) && !buttons.confirmed(false,13002));
  assert(!buttons.confirmed(true,14000) && buttons.confirmed(true,17000));

  auto& spaces=Preferences::namespaces;
  spaces["am1-box"]={{"identity","old"},{"operational","secret"},{"pickup","pending"}};
  spaces["am1-wifi"]["network"]="saved";
  spaces["am1-ota"]["record"]="retained";
  assert(BoxReset::stage()==ResetStage::Idle);
  assert(!BoxReset::finishSetup());
  // Failure before the journal commit cannot touch the card.
  Preferences::writeOK=false;
  assert(!BoxReset::eraseCard([]{ assert(false); return true; }));
  Preferences::writeOK=true;
  assert(!BoxReset::eraseCard([]{ return false; }));
  assert(BoxReset::stage()==ResetStage::ErasingCard);
  assert(spaces["am1-box"].count("operational") && spaces["am1-wifi"].count("network"));
  // Card operation succeeded but power or NVS failed before the next stage.
  assert(!BoxReset::eraseCard([]{ Preferences::writeOK=false; return true; }));
  Preferences::writeOK=true;
  assert(BoxReset::stage()==ResetStage::ErasingCard && !BoxReset::finishSetup());
  assert(BoxReset::eraseCard([]{ return true; }));
  assert(BoxReset::stage()==ResetStage::ClearingSetup);
  Preferences::removeOK=false;
  assert(!BoxReset::finishSetup());
  Preferences::removeOK=true;
  assert(BoxReset::stage()==ResetStage::ClearingSetup && BoxReset::finishSetup());
  assert(BoxReset::stage()==ResetStage::Idle);
  assert(spaces["am1-box"].empty() && spaces["am1-wifi"].empty());
  assert(spaces["am1-ota"]["record"]=="retained");
  Preferences::readBackOK=false;
  assert(BoxReset::stage()==ResetStage::Unavailable);
  Preferences::readBackOK=true;
  spaces["am1-reset"]["stage"]="broken";
  assert(BoxReset::stage()==ResetStage::Unavailable);
  std::cout<<"Physical reset confirmation, interrupted erase and fresh setup passed\n";
}
