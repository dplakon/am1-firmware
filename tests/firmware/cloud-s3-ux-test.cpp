#include "../../Experience.h"
#include "../../ButtonInput.h"
#include "../../tests/firmware/app-support/CapturedSerial.h"
#include <cassert>
#include <iostream>
void buttonTrace(){
 Button play;
 assert(!play.poll(false,0,"PLAY",Serial));
 assert(!play.poll(true,10,"PLAY",Serial));
 assert(!play.poll(false,25,"PLAY",Serial));
 assert(!play.poll(false,70,"PLAY",Serial));
 assert(!play.poll(true,100,"PLAY",Serial));
 assert(!play.poll(true,129,"PLAY",Serial));
 assert(play.poll(true,130,"PLAY",Serial));
 assert(!play.poll(true,700,"PLAY",Serial));
 assert(!play.poll(false,720,"PLAY",Serial));
 assert(!play.poll(false,750,"PLAY",Serial));
 assert(!play.down);
 assert(Serial.lines=="[BTN] 10 PLAY raw=LOW\n[BTN] 25 PLAY raw=HIGH\n"
                     "[BTN] 100 PLAY raw=LOW\n[BTN] 130 PLAY PRESS\n"
                     "[BTN] 720 PLAY raw=HIGH\n[BTN] 750 PLAY RELEASE\n");
}
void recordingFailureTiming(){
  for(uint32_t start:{10000u,0xfffffff0u}){
    am1::Experience box{};
    box.reset(0,am1::Ready,start);
    const uint32_t done=start+1184;
    am1::Draft previous{};
    previous.state=am1::DraftReady;previous.message.id=42;
    box.record(start);
    assert(box.recording());
    box.recordingFailed(previous,"SD too slow",done);
    assert(box.draft()->state==am1::DraftReady && box.draft()->message.id==42);
    box.tick(done+1);
    assert(box.awake && !strcmp(box.notice,"SD too slow"));
    box.tick(done+59999);assert(box.awake);
    box.tick(done+60000);assert(!box.awake);
  }
}
int main(){
 recordingFailureTiming();
 buttonTrace();
 Button button;assert(!button.pressed(true,0));assert(!button.pressed(false,10));assert(!button.pressed(true,20));assert(button.pressed(true,50));assert(button.down);
 assert(!button.pressed(false,100));assert(button.down);assert(!button.pressed(false,130));assert(!button.down);
 am1::Experience d;d.reset(0,am1::Ready,0);
 for(int i=0;i<3;i++){am1::Message m;m.id=i;m.duration=1000;d.append(m);}
 d.play(10);assert(d.playbackId==0);d.audioProgress(1000,1010,true);assert(d.playbackId==1 && d.playback==am1::Playing);
 d.play(1100);assert(d.playback==am1::Paused);d.play(1200);assert(d.playback==am1::Playing);
 d.audioProgress(1000,2200,true);assert(d.playbackId==2);d.audioProgress(1000,3200,true);assert(d.playback==am1::Idle && d.unread()==0);
 d.click(3300);assert(d.view==am1::History);d.play(3400);d.audioProgress(1000,4400,true);assert(d.playback==am1::Idle);
 d.record(4500);assert(d.view==am1::Contacts && !d.recording());
 d.record(4600);assert(d.recording());assert(d.finishRecording(1000,"/test.wav",5600));d.play(5700);d.audioProgress(1000,6700,true);assert(d.playback==am1::Idle && d.draft()->state==am1::DraftReady);
 d.click(6800);assert(d.sendRequested);
 d.view=am1::VolumeEdit;d.record(7000);assert(d.view==am1::SettingsMenu);d.record(7100);assert(d.view==am1::Contacts);
 d.view=am1::SettingsMenu;d.settingsItem=2;d.click(7200);assert(d.view==am1::DiskMenu);d.browse(1,7201);d.click(7202);assert(d.view==am1::ClearConfirm && d.confirmChoice==0);d.record(7300);assert(!d.deleteRequested);
 std::cout<<"UX playback queue, pause, history, draft, settings and deletion checks passed\n";
}
