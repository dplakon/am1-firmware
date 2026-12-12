#include "../../AppAllowlist.h"
#include <cassert>
#include <cstdio>
#include <string>

using namespace am1app;
using std::string;
using Error = AllowlistError;

const string user="5602d6d1-5aa7-4870-8305-a68cb61b0e7c";
const string bensBox="2318caa1-d22f-4c37-ad7f-5d12e5dc5d20";
const string secondBox="3318caa1-d22f-4c37-ad7f-5d12e5dc5d20";

string quoted(const string& text) { return "\""+text+"\""; }
string entry(const string& boxes,const string& displayName="Ben",const string& userId=user) {
  return "{\"boxDeviceIds\":["+boxes+"],\"userId\":"+quoted(userId)+",\"displayName\":"+quoted(displayName)+
      ",\"phoneNumbers\":[\"+13125550106\"]}";
}
string payload(const string& entries) { return "{\"allowlist\":["+entries+"]}"; }
Error parse(const string& json,Allowlist& list) {
  return parseAllowlistPayload({json.data(),json.data()+json.size()},list);
}
void rejects(const string& raw,Error expected) {
  Allowlist candidate;
  auto actual=parse(raw,candidate);
  if (actual!=expected) std::fprintf(stderr,"expected %s, got %s\n",allowlistErrorName(expected),allowlistErrorName(actual));
  assert(actual==expected);
}

void lookupAndForwardCompatibility() {
  Allowlist list;
  string ben=entry(quoted(bensBox)+","+quoted(secondBox));
  ben.insert(1,R"("future":{"boxDeviceIds":["invalid"],"nested":[[],null]} ,)");
  string json=payload(entry("","No Box","opaque-id")+","+ben);
  json.insert(1,R"("other":[{"allowlist":false}],)");
  assert(parse(json,list)==Error::None && list.entryCount==2 && list.boxCount==2);
  assert(list.entries[0].boxCount==0 && string(list.entries[0].userId)=="opaque-id");
  const auto* owner=list.findBox(bensBox.c_str());
  assert(owner==&list.entries[1] && owner==list.findBox(secondBox.c_str()));
  assert(string(owner->userId,owner->userIdBytes)==user && string(owner->displayName,owner->displayNameBytes)=="Ben");
  assert(!list.findBox(user.c_str()) && !list.findBox("") && !list.findBox(nullptr));
  assert(parse(payload(""),list)==Error::None && !list.findBox(bensBox.c_str()));

  string escapedBox=quoted(bensBox);
  escapedBox.replace(1,1,"\\u0032");
  string escaped=entry(escapedBox,R"(A\u0000\"é\u2603\ud83d\ude00)");
  escaped.replace(escaped.find("boxDeviceIds"),12,R"(boxDevice\u0049ds)");
  assert(parse(payload(escaped),list)==Error::None);
  owner=list.findBox(bensBox.c_str());
  assert(owner && string(owner->displayName,owner->displayNameBytes)==string("A\0\"é☃😀",12));
}

void rejectInvalidEntries() {
  for (const string& json:{string("{"),payload(entry(""))+"x",string(R"({"allowlist":[{},]})"),
                           string(R"({"allowlist":[],"\u0061llowlist":[]})"),
                           payload(entry("",R"(\udc00)"))}) rejects(json,Error::MalformedJson);
  rejects("{}",Error::InvalidAllowlist);
  rejects(R"({"allowlist":null})",Error::InvalidAllowlist);
  rejects(payload("1"),Error::InvalidEntry);
  for (string field:{"userId","displayName","phoneNumbers","boxDeviceIds"}) {
    string item=entry(quoted(bensBox));
    item.replace(item.find(field),field.size(),"futureField");
    auto expected=field=="userId" ? Error::InvalidUserId : field=="displayName" ? Error::InvalidDisplayName :
                  field=="phoneNumbers" ? Error::InvalidPhoneNumbers : Error::MissingBoxDeviceIds;
    rejects(payload(item),expected);
  }
  rejects(payload(entry("","Ben","")),Error::InvalidUserId);
  rejects(payload(entry("","")),Error::InvalidDisplayName);
  for (string bad:{"false","[1]",R"([""])"}) {
    string item=entry("");
    string phones=R"(["+13125550106"])";
    item.replace(item.find(phones),phones.size(),bad);
    rejects(payload(item),Error::InvalidPhoneNumbers);
  }
  string item=entry("");
  item.replace(item.find("[]"),2,"null");
  rejects(payload(item),Error::InvalidBoxDeviceIds);
  for (string bad:{bensBox.substr(1),string(bensBox).replace(8,1,"0"),string(bensBox).replace(14,1,"5"),
                   string(bensBox).replace(19,1,"7"),string(bensBox).replace(35,1,"g")})
    rejects(payload(entry(quoted(bad))),Error::InvalidBoxUuid);
  rejects(payload(entry("42")),Error::InvalidBoxUuid);
  rejects(payload(entry(quoted(string(bensBox).replace(4,1,"C")))),Error::UppercaseBoxUuid);
  rejects(payload(entry(quoted(bensBox)+","+quoted(bensBox))),Error::DuplicateBoxUuid);
  rejects(payload(entry(quoted(secondBox)+","+quoted(bensBox))),Error::UnsortedBoxUuids);
}

void exactCapacityAndOverflow() {
  Allowlist list;
  string entries,boxes;
  for (unsigned i=0;i<17;++i) {
    char id[37];
    std::snprintf(id,sizeof(id),"%08x-0000-4000-8000-000000000000",i);
    if (i) { entries+=","; boxes+=","; }
    entries+=entry(quoted(id),"Ben",std::to_string(i));
    boxes+=quoted(id);
    if (i==15) {
      assert(parse(payload(entries),list)==Error::None && list.entryCount==16 && list.boxCount==16);
      assert(list.findBox(id)==&list.entries[15]);
      assert(parse(payload(entry(boxes)),list)==Error::None && list.entries[0].boxCount==16);
      // Seventeenth UUID belongs to another entry.
      rejects(payload(entry(boxes)+","+entry(quoted(bensBox))),Error::TooManyBoxUuids);
    }
  }
  rejects(payload(entries),Error::TooManyEntries);
  rejects(payload(entry(boxes)),Error::TooManyBoxUuids);
  string name=string(20,'n')+R"(\ud83d\ude00)";
  string id(maxUserIdBytes,'u');
  assert(parse(payload(entry("",name,id)),list)==Error::None);
  assert(list.entries[0].displayNameBytes==24 && list.entries[0].userIdBytes==64);
  rejects(payload(entry("",name+"!")),Error::DisplayNameTooLong);
  rejects(payload(entry("",name,id+"!")),Error::UserIdTooLong);
  string exact=payload("");
  exact.resize(kSnapshotBytes,' ');
  assert(parse(exact,list)==Error::None);
  rejects(exact+" ",Error::SnapshotTooLarge);
}

int main() {
  lookupAndForwardCompatibility();
  rejectInvalidEntries();
  exactCapacityAndOverflow();
  std::puts("Allowlist parser: UUID lookup, UTF-8, forward fields, typed rejections and exact bounds passed");
}
