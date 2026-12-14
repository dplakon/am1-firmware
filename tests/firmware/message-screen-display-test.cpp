#include <CapturedSerial.h>
#include "../../AppLinkUI.h"
#include "../../ContactsUI.h"
#include "../../ContactSettingsUI.h"
#include "../../DisplayCanvas.h"
#include "../../WiFiUI.h"
#include <cassert>
#include <iostream>
#include <utility>

void checkPulse() {
  constexpr uint16_t low = 0xcd2d, mid = 0xe674, high = 0xff9a;
  assert(messageScreenColors(true, 0).background == low);
  assert(messageScreenColors(true, 512).background == mid);
  assert(messageScreenColors(true, 1024).background == high);
  for (uint32_t time = 0; time < 2048; ++time) {
    const auto dark = messageScreenColors(false, time);
    assert(dark.background == 0 && !dark.invertText && dark.textColor() == 0xffff);
    const auto light = messageScreenColors(true, time);
    assert(light.invertText && light.textColor() == 0);
    assert(light.background == messageScreenColors(true, time + 2048).background);
    assert(light.background == messageScreenColors(true, 2048 - time).background);
    // Cross millis() rollover halfway through this comparison.
    const uint32_t nearRollover = UINT32_MAX - 1023u + time;
    assert(messageScreenColors(true, nearRollover).background == messageScreenColors(true, 1024 + time).background);
    const uint16_t nextTick = messageScreenColors(true, time + 1).background;
    const uint16_t nextFrame = messageScreenColors(true, time + 150).background;
    for (const auto [shift, maxStep] : {std::pair{11, 1}, {5, 3}, {0, 2}}) {
      const int mask = shift == 5 ? 63 : 31;
      const int channel = (light.background >> shift) & mask;
      assert(channel >= ((low >> shift) & mask) && channel <= ((high >> shift) & mask));
      const int next = (nextTick >> shift) & mask;
      assert(time < 1024 ? channel <= next : channel >= next);
      assert(std::abs(channel - ((nextFrame >> shift) & mask)) <= maxStep);
    }
  }
}

GFXcanvas16 full(320, 240);

template<class Draw>
void checkBands(uint16_t background, Draw draw) {
  DisplayCanvas band;
  draw(full, 0, 240);
  for (int y = 0; y < 240; y += DisplayCanvas::bandRows) {
    band.beginBand(y);
    draw(band, y, y + DisplayCanvas::bandRows);
    assert(!memcmp(full.getBuffer() + 320*y, band.getBuffer(), 320*DisplayCanvas::bandRows*sizeof(uint16_t)));
    assert(full.getPixel(319, y) == background);
  }
}

void checkText(const char* label, int x, int y, int size, uint16_t background, uint16_t ink = 0) {
  GFXcanvas16 expected(strlen(label)*6*size, 9*size);
  expected.fillScreen(background);
  SmoothFont::draw(expected, label, 0, 0, size, ink, background);
  for (int row = 0; row < expected.height(); ++row)
    for (int column = 0; column < expected.width(); ++column)
      assert(full.getPixel(x+column, y+row) == expected.getPixel(column, row));
}

void checkAwakeScreens(bool unplayed, uint32_t time) {
  am1::Experience device;
  am1::Message incoming;
  incoming.duration = 1000;
  incoming.listened = !unplayed;
  assert(device.append(incoming));
  const auto colors = messageScreenColors(device.unread() > 0, time);
  const auto ink = [unplayed](uint16_t original) -> uint16_t { return unplayed ? 0 : original; };
  auto contacts = [&](Adafruit_GFX& canvas, int top, int bottom) {
    ContactsUI(canvas, colors).draw(device, time, true, true, "", "", "", top, bottom);
  };
  checkBands(colors.background, contacts);
  checkText("CONTACTS", 16, 12, 2, colors.background, ink(ScreenStyle::muted));
  if (unplayed) checkText("1 new", 20, 113, 2, ScreenStyle::yellow);
  else checkText("1 heard", 16, 113, 2, 0, ScreenStyle::muted);
  checkText("REC", 139, 215, 2, colors.background, ink(ScreenStyle::white));
  assert(full.getPixel(232, 222) == ink(ScreenStyle::white));

  device.view = am1::History;
  checkBands(colors.background, contacts);
  if (unplayed) checkText("1 of 1  /  NEW", 16, 110, 2, colors.background);
  else checkText("1 of 1  /  HEARD", 16, 110, 2, 0, ScreenStyle::muted);
  device.view = am1::SettingsMenu;
  device.notify("Recording saved", time);
  checkBands(colors.background, contacts);
  checkText("Recording saved", 16, 12, 2, colors.background, ink(ScreenStyle::yellow));
  checkText("Volume", 16, 52, 3, colors.background, ink(ScreenStyle::white));

  am1wifi::Model wifi;
  wifi.page = am1wifi::Password;
  checkBands(colors.background, [&](Adafruit_GFX& canvas, int top, int bottom) {
    WiFiUI(canvas, colors).draw(wifi, time, top, bottom);
  });
  checkText("Password", 16, 52, 2, colors.background, ink(ScreenStyle::white));
  ContactBook book;
  checkBands(colors.background, [&](Adafruit_GFX& canvas, int top, int bottom) {
    ContactSettingsUI(canvas, colors).draw(0, book, top, bottom, true);
  });
  checkText("CONVERSATIONS", 16, 12, 2, colors.background, ink(ScreenStyle::muted));
  am1app::Frame link{};
  link.state = am1app::LinkState::showing_code;
  strcpy(link.challenge.code, "B-TEST-CODE");
  checkBands(colors.background, [&](Adafruit_GFX& canvas, int top, int bottom) {
    am1app::AppLinkUI(canvas, colors).draw(link, true, true, top, bottom);
  });
  checkText(link.challenge.code, 16, 48, 3, colors.background, ink(ScreenStyle::yellow));
}

void drawContactsFrame(const am1::Experience& device, uint32_t time) {
  auto snapshot = device;
  snapshot.freeze();
  const auto colors = messageScreenColors(snapshot.unread() > 0, time);
  checkBands(colors.background, [&](Adafruit_GFX& canvas, int top, int bottom) {
    ContactsUI(canvas, colors).draw(snapshot, time, true, true, "", "", "", top, bottom);
  });
}

void checkIdleAndPlayback() {
  am1::Experience device;
  am1::Message incoming;
  incoming.duration = 1000;
  assert(device.append(incoming));
  // 102400 is a trough and the start of a visible count blink.
  constexpr uint32_t idleTime = 102400;
  device.tick(idleTime);
  assert(!device.awake);
  for (uint32_t offset : {0u, 512u, 1024u, 1100u}) {
    const uint32_t now = idleTime + offset;
    const uint16_t background = messageScreenColors(true, now).background;
    assert(!am1app::showAppLinkFrame(device, false, now));
    drawContactsFrame(device, now);
    checkText("AM-1", 16, 12, 2, background);
    checkText(offset < 1100 ? "1" : " ", 16, 52, 5, background);
    checkText("New message", 16, 112, 2, background);
    checkText("WI-FI OFF", 184, 14, 2, background);
    checkText("WAKE", 35, 215, 2, background);
    assert(full.getPixel(319, 239) == background);
  }

  incoming.id = 1;
  assert(device.append(incoming));
  drawContactsFrame(device, idleTime + 1600);
  const uint16_t background = messageScreenColors(true, idleTime + 1600).background;
  checkText("2", 16, 52, 5, background);
  checkText("New messages", 16, 112, 2, background);
  device.play(idleTime + 1600);
  device.audioProgress(1000, idleTime + 2600);
  assert(device.unread() == 1);
  drawContactsFrame(device, idleTime + 2600);
  checkText("1 new", 20, 113, 2, ScreenStyle::yellow);
  device.audioProgress(1000, idleTime + 3600);
  assert(device.unread() == 0);
  drawContactsFrame(device, idleTime + 3600);
  checkText("Playback finished", 16, 12, 2, 0, ScreenStyle::yellow);
  checkText("2 heard", 16, 113, 2, 0, ScreenStyle::muted);
  checkText("PLAY", 247, 215, 2, 0, ScreenStyle::white);

  device.tick(idleTime + 63600);
  assert(!device.awake);
  for (uint32_t time : {idleTime + 63600, idleTime + 66000}) {
    drawContactsFrame(device, time);
    checkText("No new messages", 70, 180, 2, 0, ScreenStyle::muted);
    checkText("WAKE", 35, 215, 2, 0, ScreenStyle::white);
    GFXcanvas16 shapes(320, 240);
    shapes.fillScreen(0);
    IdleShapes::draw(shapes, time);
    assert(!memcmp(full.getBuffer() + 48*320, shapes.getBuffer() + 48*320,
                   (176-48)*320*sizeof(uint16_t)));
  }
}

int main() {
  checkPulse();
  checkAwakeScreens(true, 0);
  checkAwakeScreens(true, 1024);
  checkAwakeScreens(false, 512);
  checkIdleAndPlayback();
  std::cout << "Unread pulse timing, RGB565 steps, rollover, idle/awake rendering and playback reset passed\n";
}
