#pragma once
#include <SD.h>
#include "DeviceUuid.h"

// This is an ownership check for ordinary use, not encryption of removable media.
// Publish before creating the archive. Never replace a damaged or foreign marker.
namespace am1 {
enum class ArchiveAccess { Locked, Legacy, Ready };
template<typename CheckLegacy>
inline ArchiveAccess openArchive(const char* box,const char* epoch,CheckLegacy checkLegacy) {
  constexpr auto marker="/am1-owner.bin";
  constexpr auto staging="/am1-owner.tmp";
  if(!validUUID(box) || !validUUID(epoch))return ArchiveAccess::Locked;
  uint8_t expected[80],actual[80];
  memcpy(expected,"AM1OWN01",8);
  memcpy(expected+8,box,36);
  memcpy(expected+44,epoch,36);
  auto matches=[&](const char* path){
    File f=SD.open(path,FILE_READ);
    return f && f.size()==sizeof(actual) && f.read(actual,sizeof(actual))==sizeof(actual)
        && !memcmp(actual,expected,sizeof(actual));
  };
  if(SD.exists("/am1-revoked.bin"))return ArchiveAccess::Locked;
  if(SD.exists(marker))return matches(marker)?ArchiveAccess::Ready:ArchiveAccess::Locked;
  // Older layouts have no assignment evidence. Only the paired snapshot format
  // in /am1-box can identify a pre-marker archive.
  if (SD.exists("/am1-net") || SD.exists("/am1-v2")) return ArchiveAccess::Legacy;
  if (SD.exists("/am1-box") && !checkLegacy()) return ArchiveAccess::Legacy;
  File f=SD.open(staging,FILE_WRITE);
  if(!f)return ArchiveAccess::Locked;
  bool wrote=f.write(expected,sizeof(expected))==sizeof(expected);
  f.flush();f.close();
  if(!wrote || !matches(staging) || SD.exists(marker) || !SD.rename(staging,marker) || !matches(marker))
    return ArchiveAccess::Locked;
  return ArchiveAccess::Ready;
}
}
