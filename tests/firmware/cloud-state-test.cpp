#include "../../Storage.h"
#include "../../DeviceIdentity.h"
#include <cassert>
#include <iostream>
int main(){
 const char* id="11111111-1111-4111-8111-111111111111";
 assert(validUUID(id) && !validUUID("001122334455") && !validUUID("11111111-1111-1111-8111-111111111111"));
 Preferences::namespaces["am1-relay"]["identity2"]="retired relay record";
 DeviceIdentity first;assert(first.begin("001122334455") && validUUID(first.uuid));
 DeviceIdentity reboot;assert(reboot.begin("001122334455") && !strcmp(first.uuid,reboot.uuid));
 DeviceIdentity wrong;assert(!wrong.begin("aabbccddeeff") && !*wrong.uuid);
 Preferences::namespaces["am1-box"]["identity"]="damaged";assert(!wrong.begin("001122334455"));
 Preferences::namespaces["am1-box"].clear();Preferences::writeOK=false;
 assert(!wrong.begin("001122334455") && !*wrong.uuid);Preferences::writeOK=true;
 // Demo filesystem is kept intact and never imported into the new conversation.
 auto old=std::make_shared<FakeFileData>();old->bytes={1,2,3};SD.files["/am1-v2/state0.bin"]=old;SD.files["/grandma.wav"]=old;
 am1::Experience d;Storage store;assert(store.begin(d));assert(d.count==0 && d.contactCount==1);
 d.browse(1,10);assert(d.selected.slot==1 && !d.isContact());d.click(11);assert(d.view==am1::SettingsMenu);
 d.settingsItem=0;d.click(12);d.browse(1,13);assert(d.volumePercent==55);d.click(14);d.settingsItem=d.lastSetting();d.click(15);d.browse(-1,16);
 d.record(20);assert(d.recording());int16_t pcm[16000]={};char file[64];assert(store.writeRecording(100,pcm,16000,32000,file,sizeof(file)));
 assert(d.finishRecording(500,file,21) && store.save(d));
 am1::Experience restored;Storage boot;assert(boot.begin(restored));assert(restored.drafts[0].state==am1::DraftReady && restored.volumePercent==55 && restored.count==0);
 restored.play(30);assert(restored.playback==am1::Playing);restored.click(31);assert(restored.sendRequested);
 // A network failure does not call completeSend, so reboot still restores draft.
 assert(boot.save(restored));Storage retry;am1::Experience r;assert(retry.begin(r) && r.drafts[0].state==am1::DraftReady);
 assert(r.completeSend(0,100,32) && retry.save(r));assert(r.count==1 && r.drafts[0].state==am1::None);
 r.click(33);assert(r.view==am1::History);r.record(34);assert(r.view==am1::Contacts && !r.recording());
 uint8_t encoded[4096];am1::Experience legacy=r;legacy.history=nullptr;legacy.count=0;auto n=am1store::encode(legacy,1,encoded);assert(n);encoded[n-1]^=1;uint32_t gen;am1::Experience corrupt;assert(!am1store::decode(encoded,n,corrupt,gen));
 am1::Message invalid=(*r.historyAt(0,0));invalid.contact=am1::Experience::contactCapacity;assert(!am1store::validMessage(invalid));
 assert(SD.files["/am1-v2/state0.bin"]==old && old->bytes==std::vector<uint8_t>({1,2,3}));
 std::cout<<"Single real contact, settings, persistent drafts/history, namespace isolation, corrupt-state rejection and stable UUID tests passed\n";
}
