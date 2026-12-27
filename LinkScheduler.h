#pragma once
#include "DeviceTransport.h"
#include "MessageProtocol.h"

// Main-loop only. An exchange keeps the workspace through SD verification.
// Between group requests the higher-priority clients get another turn.
class LinkScheduler {
  bool firstInboxFinished=false;
public:
  DeviceTransport transport;
  am1message::TransferBuffers buffers{};
  // AppHTTP's existing snapshot space also covers legal large group pages.
  char snapshot[am1app::kSnapshotBytes+1]{};

  static bool backgroundAllowed(bool online,bool audioBusy,uint32_t idleMs) {
    return online && !audioBusy && idleMs>=2000;
  }

  enum class Turn { Upload, Pause, Inbox, App, Group, CheckApp };
  static Turn next(bool uploading,bool allowed,bool inboxDue,bool appBusy,bool groupActive) {
    if (uploading) return Turn::Upload;
    if (!allowed) return Turn::Pause;
    if (groupActive) return Turn::Group;
    if (appBusy) return Turn::App;
    return inboxDue ? Turn::Inbox : Turn::CheckApp;
  }

  // The app chooses its own work (including enrollment). Only fall through
  // when it was idle and did not start a request on this tick.
  template<class Inbox,class App,class Group>
  void service(Turn turn,Inbox inbox,App app,Group group) {
    const bool receiving=inbox(turn==Turn::Inbox);
    if (turn==Turn::Inbox && !receiving) firstInboxFinished=true;
    const bool linking=app(turn==Turn::App || turn==Turn::CheckApp);
    if (turn==Turn::Group || (turn==Turn::CheckApp && !linking && firstInboxFinished))
      group(true);
    else if (turn==Turn::Pause || turn==Turn::Upload)
      group(false);
  }
};
