#pragma once
#include "AppJson.h"
#include "DeviceUuid.h"

namespace am1app {
constexpr size_t kSnapshotBytes = 8192;
constexpr size_t maxAllowlistEntries = 16, maxAllowlistedBoxIds = 16;
constexpr size_t maxDisplayNameBytes = 24; // ContactBook::Contact::name has 25 bytes including NUL.
constexpr size_t maxUserIdBytes = 64;      // Opaque server ID; current UUIDs occupy 36 bytes.

// The opaque user ID must survive HTTP field-value framing byte for byte.
inline bool validMessageUserId(const char* id,size_t size) {
  if (!size || size>maxUserIdBytes || id[0]==' ' || id[size-1]==' ') return false;
  for (size_t i=0;i<size;++i) if (uint8_t(id[i])<32 || uint8_t(id[i])==127) return false;
  return true;
}

struct AllowlistEntry {
  char userId[maxUserIdBytes+1], displayName[maxDisplayNameBytes+1];
  uint8_t userIdBytes, displayNameBytes, firstBox, boxCount;
};

struct Allowlist {
  AllowlistEntry entries[maxAllowlistEntries]{};
  char boxIds[maxAllowlistedBoxIds][37]{};
  uint8_t entryCount=0, boxCount=0;

  const AllowlistEntry* findBox(const char* uuid) const {
    if (!uuid) return nullptr;
    for (size_t i=0;i<entryCount;++i) {
      const auto& entry=entries[i];
      for (size_t j=entry.firstBox;j<entry.firstBox+entry.boxCount;++j)
        if (!strcmp(boxIds[j],uuid)) return &entry;
    }
    return nullptr;
  }
};

enum class AllowlistError {
  None, MalformedJson, SnapshotTooLarge, InvalidEnvelope, InvalidAllowlist, InvalidEntry,
  InvalidUserId, UserIdTooLong, InvalidDisplayName, DisplayNameTooLong, InvalidPhoneNumbers,
  MissingBoxDeviceIds, InvalidBoxDeviceIds, InvalidBoxUuid, UppercaseBoxUuid, DuplicateBoxUuid,
  UnsortedBoxUuids, TooManyEntries, TooManyBoxUuids
};

inline const char* allowlistErrorName(AllowlistError error) {
  switch (error) {
    case AllowlistError::None: return "allowlist_ok";
    case AllowlistError::MalformedJson: return "malformed_json";
    case AllowlistError::SnapshotTooLarge: return "snapshot_too_large";
    case AllowlistError::InvalidEnvelope: return "invalid_snapshot_envelope";
    case AllowlistError::InvalidAllowlist: return "invalid_allowlist";
    case AllowlistError::InvalidEntry: return "invalid_allowlist_entry";
    case AllowlistError::InvalidUserId: return "invalid_user_id";
    case AllowlistError::UserIdTooLong: return "user_id_too_long";
    case AllowlistError::InvalidDisplayName: return "invalid_display_name";
    case AllowlistError::DisplayNameTooLong: return "display_name_too_long";
    case AllowlistError::InvalidPhoneNumbers: return "invalid_phone_numbers";
    case AllowlistError::MissingBoxDeviceIds: return "missing_box_device_ids";
    case AllowlistError::InvalidBoxDeviceIds: return "invalid_box_device_ids";
    case AllowlistError::InvalidBoxUuid: return "invalid_box_uuid";
    case AllowlistError::UppercaseBoxUuid: return "uppercase_box_uuid";
    case AllowlistError::DuplicateBoxUuid: return "duplicate_box_uuid";
    case AllowlistError::UnsortedBoxUuids: return "unsorted_box_uuids";
    case AllowlistError::TooManyEntries: return "too_many_allowlist_entries";
    case AllowlistError::TooManyBoxUuids: return "too_many_box_uuids";
  }
  return "unknown_allowlist_error";
}

inline AllowlistError appendBoxUuid(Slice json,AllowlistEntry& entry,Allowlist& list) {
  char uuid[37];
  if (!JsonReader::ascii(json,uuid,sizeof(uuid))) return AllowlistError::InvalidBoxUuid;
  if (strpbrk(uuid,"ABCDEF")) return AllowlistError::UppercaseBoxUuid;
  if (!validUUID(uuid)) return AllowlistError::InvalidBoxUuid;
  for (size_t i=entry.firstBox;i<list.boxCount;++i)
    if (!strcmp(uuid,list.boxIds[i])) return AllowlistError::DuplicateBoxUuid;
  if (entry.boxCount && strcmp(uuid,list.boxIds[list.boxCount-1])<0) return AllowlistError::UnsortedBoxUuids;
  if (list.boxCount==maxAllowlistedBoxIds) return AllowlistError::TooManyBoxUuids;
  strcpy(list.boxIds[list.boxCount++],uuid);
  ++entry.boxCount;
  return AllowlistError::None;
}

inline AllowlistError parseAllowlistEntry(Slice json,Allowlist& list) {
  if (list.entryCount==maxAllowlistEntries) return AllowlistError::TooManyEntries;
  Field fields[]={{"userId"},{"displayName"},{"phoneNumbers"},{"boxDeviceIds"}};
  if (!JsonReader(json).fields(fields)) return AllowlistError::InvalidEntry;
  auto& entry=list.entries[list.entryCount];
  auto user=JsonReader::utf8(fields[0].value,entry.userId,sizeof(entry.userId),entry.userIdBytes);
  if (user==JsonReader::TextResult::TooLong) return AllowlistError::UserIdTooLong;
  if (user!=JsonReader::TextResult::Ok || !entry.userIdBytes) return AllowlistError::InvalidUserId;
  auto name=JsonReader::utf8(fields[1].value,entry.displayName,sizeof(entry.displayName),entry.displayNameBytes);
  if (name==JsonReader::TextResult::TooLong) return AllowlistError::DisplayNameTooLong;
  if (name!=JsonReader::TextResult::Ok || !entry.displayNameBytes) return AllowlistError::InvalidDisplayName;

  if (!JsonReader(fields[2].value).forEachArrayElement([](Slice phone) {
    return *phone.first=='"' && phone.end-phone.first>2;
  })) return AllowlistError::InvalidPhoneNumbers;
  if (!fields[3].value.first) return AllowlistError::MissingBoxDeviceIds;

  entry.firstBox=list.boxCount;
  entry.boxCount=0;
  AllowlistError error=AllowlistError::None;
  if (!JsonReader(fields[3].value).forEachArrayElement([&](Slice box) {
    error=appendBoxUuid(box,entry,list);
    return error==AllowlistError::None;
  })) return error==AllowlistError::None ? AllowlistError::InvalidBoxDeviceIds : error;
  ++list.entryCount;
  return AllowlistError::None;
}

// Writes only caller-owned staging storage. Publish it after the whole parse
// and durable snapshot save succeed. No pointers into the HTTP buffer escape.
inline AllowlistError parseAllowlistPayload(Slice json,Allowlist& candidate) {
  candidate.entryCount=candidate.boxCount=0;
  if (json.first && size_t(json.end-json.first)>kSnapshotBytes) return AllowlistError::SnapshotTooLarge;
  Field fields[]={{"allowlist"}};
  if (!JsonReader(json).fields(fields)) return AllowlistError::MalformedJson;
  AllowlistError error=AllowlistError::None;
  if (!JsonReader(fields[0].value).forEachArrayElement([&](Slice entry) {
    error=parseAllowlistEntry(entry,candidate);
    return error==AllowlistError::None;
  })) return error==AllowlistError::None ? AllowlistError::InvalidAllowlist : error;
  return AllowlistError::None;
}
}
