#include <CapturedSerial.h>
#include "../../AppLinkUI.h"
#include "../../ContactsUI.h"
#include "../../ContactSettingsUI.h"
#include "../../DisplayCanvas.h"
#include "../../WiFiUI.h"
#include <cassert>
#include <iostream>

void checkPulse() {
  constexpr uint16_t low = 0xe6f7, high = 0xffbb;
  assert(messageScreenColors(true, 0).background == low);
  assert(messageScreenColors(true, 1024).background == high);
  for (uint32_t time = 0; time < 2048; ++time) {
    const auto dark = messageScreenColors(false, time);
    assert(dark.background == 0 && !dark.invertText && dark.textColor() == 0xffff);
    const auto light = messageScreenColors(true, time);
    assert(light.invertText && light.textColor() == 0);
    assert(light.background == messageScreenColors(true, time + 2048).background);
    // Cross millis() rollover halfway through this comparison.
    const uint32_t nearRollover = UINT32_MAX - 1023u + time;
    assert(messageScreenColors(true, nearRollover).background == messageScreenColors(true, 1024 + time).background);
    const uint16_t nextFrame = messageScreenColors(true, time + 150).background;
    for (int shift : {11, 5, 0}) {
      const int mask = shift == 5 ? 63 : 31;
      const int channel = (light.background >> shift) & mask;
      assert(channel >= ((low >> shift) & mask) && channel <= ((high >> shift) & mask));
      assert(std::abs(channel - ((nextFrame >> shift) & mask)) <= 1);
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

void checkBlackText(const char* label, int x, int y, int size, uint16_t background) {
  GFXcanvas16 expected(strlen(label)*6*size, 9*size);
  expected.fillScreen(background);
  SmoothFont::draw(expected, label, 0, 0, size, 0, background);
  for (int row = 0; row < expected.height(); ++row)
    for (int column = 0; column < expected.width(); ++column)
      assert(full.getPixel(x+column, y+row) == expected.getPixel(column, row));
}

void checkScreens(uint32_t time) {
  am1::Experience device;
  am1::Message incoming;
  incoming.duration = 1000;
  assert(device.append(incoming));
  const auto colors = messageScreenColors(device.unread() > 0, time);
  auto contacts = [&](Adafruit_GFX& canvas, int top, int bottom) {
    ContactsUI(canvas, colors).draw(device, time, true, true, "", "", "", top, bottom);
  };
  checkBands(colors.background, contacts);
  checkBlackText("CONTACTS", 16, 12, 2, colors.background);
  checkBlackText("1 new", 20, 113, 2, ScreenStyle::yellow);
  checkBlackText("REC", 139, 215, 2, colors.background);
  assert(full.getPixel(232, 222) == 0);

  device.view = am1::History;
  checkBands(colors.background, contacts);
  checkBlackText("1 of 1  /  NEW", 16, 110, 2, colors.background);
  device.view = am1::SettingsMenu;
  device.notify("Recording saved", time);
  checkBands(colors.background, contacts);
  checkBlackText("Recording saved", 16, 12, 2, colors.background);
  checkBlackText("Volume", 16, 52, 3, colors.background);

  am1wifi::Model wifi;
  wifi.page = am1wifi::Password;
  checkBands(colors.background, [&](Adafruit_GFX& canvas, int top, int bottom) {
    WiFiUI(canvas, colors).draw(wifi, time, top, bottom);
  });
  checkBlackText("Password", 16, 52, 2, colors.background);
  ContactBook book;
  checkBands(colors.background, [&](Adafruit_GFX& canvas, int top, int bottom) {
    ContactSettingsUI(canvas, colors).draw(0, book, top, bottom, true);
  });
  checkBlackText("CONVERSATIONS", 16, 12, 2, colors.background);
  am1app::Frame link{};
  link.state = am1app::LinkState::showing_code;
  strcpy(link.challenge.code, "B-TEST-CODE");
  checkBands(colors.background, [&](Adafruit_GFX& canvas, int top, int bottom) {
    am1app::AppLinkUI(canvas, colors).draw(link, true, true, top, bottom);
  });
  checkBlackText(link.challenge.code, 16, 48, 3, colors.background);
}

int main() {
  checkPulse();
  checkScreens(0);
  checkScreens(1024);
  std::cout << "Unread pulse timing, RGB565 steps, rollover and all awake renderers passed\n";
}
