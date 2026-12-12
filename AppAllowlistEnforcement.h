#pragma once
#include "AppAllowlist.h"
#include "ContactBook.h"

namespace am1app {
// A null policy means the Box still uses manual relay pairing. A non-null
// policy may contain zero approved Boxes.
inline bool dialPairingActionsAreReadOnly(const Allowlist* policy) { return policy!=nullptr; }
inline bool shouldDiscardIncomingRelayAudio(const Allowlist* policy,const char* sender) {
  return policy && !policy->findBox(sender);
}
enum class PairingDecision { Manual, Accept, Ignore };
inline PairingDecision decideIncomingPairingRequest(const Allowlist* policy,const char* requester) {
  if (!policy) return PairingDecision::Manual;
  return policy->findBox(requester) ? PairingDecision::Accept : PairingDecision::Ignore;
}

struct ContactReconciliation {
  struct Slot { const char* uuid=nullptr; const AllowlistEntry* owner=nullptr; };
  Slot slots[am1::Experience::contactCapacity]{};
  int count=0, skipped=0;
};

// Empty slots in the plan archive an existing conversation. Append new UUIDs
// only at the end so history and drafts keep their original slot forever.
inline ContactReconciliation reconcileContactsWithAppAllowlist(const ContactBook& book,const Allowlist& policy) {
  ContactReconciliation plan;
  plan.count=book.count;
  for (int i=0;i<policy.boxCount;++i) {
    const char* uuid=policy.boxIds[i];
    const auto* owner=policy.findBox(uuid);
    // F1 permits the same Box under two users. Use its first lookup match.
    if (!owner || i>=owner->firstBox+owner->boxCount || !strcmp(uuid,book.selfUUID)) continue;
    int slot=book.find(uuid);
    if (slot<0) {
      if (plan.count==am1::Experience::contactCapacity) { ++plan.skipped; continue; }
      slot=plan.count++;
    }
    plan.slots[slot]={uuid,owner};
  }
  return plan;
}
}
