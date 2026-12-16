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
  // A directory name alone says nothing about ownership. Never replace
  // another pairing's complete staged binding, even before publication.
  if (!checkLegacy()) return ArchiveAccess::Legacy;
  if (SD.exists(staging)) {
    File pending=SD.open(staging,FILE_READ);
    if (!pending || pending.size()>sizeof(expected)) return ArchiveAccess::Locked;
    size_t size=pending.size();
    if (size && (pending.read(actual,size)!=size || memcmp(expected,actual,size))) return ArchiveAccess::Locked;
    pending.close();
    if (size==sizeof(expected))
      return SD.rename(staging,marker) && matches(marker) ? ArchiveAccess::Ready : ArchiveAccess::Locked;
  }
  File f=SD.open(staging,FILE_WRITE);
  if(!f)return ArchiveAccess::Locked;
  bool wrote=f.write(expected,sizeof(expected))==sizeof(expected);
  f.flush();f.close();
  if(!wrote || !matches(staging) || SD.exists(marker) || !SD.rename(staging,marker) || !matches(marker))
    return ArchiveAccess::Locked;
  return ArchiveAccess::Ready;
}
}
