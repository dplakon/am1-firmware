#include <CapturedSerial.h>
#include "../../AppLinkUI.h"
#include "../../ContactsUI.h"
#include "../../ContactSettingsUI.h"
#include "../../DisplayCanvas.h"
#include "../../WiFiUI.h"
#include <cassert>
#include <iostream>

constexpr uint64_t rolloverMs = uint64_t{1} << 32;

void checkPulse() {
  // Include the fade on both sides of the rollover (phase 5296 at millis() == 0).
  const uint64_t straddlingCycle = rolloverMs - rolloverMs % 7000;
  for (uint32_t t = 0; t <= 7001; ++t) {
    const auto colors = messageScreenColors(true, true, t);
    for (auto origin : {uint64_t{7000}, straddlingCycle}) {
      const auto repeat = messageScreenColors(true, true, origin + t);
      assert(repeat.background == colors.background && repeat.darkInk == colors.darkInk);
    }
    for (bool asleep : {false, true}) for (bool waiting : {false, true}) {
      if (asleep && waiting) continue;
      const auto plain = messageScreenColors(asleep, waiting, t);
      assert(plain.background == 0 && !plain.darkInk && plain.textInk(ScreenStyle::yellow) == ScreenStyle::yellow);
    }

    if (t <= 5000 || t >= 7000) {
      assert(colors.background == 0 && !colors.darkInk);
    } else if (t >= 5500 && t <= 6500) {
      assert(colors.background == 0xffff && colors.darkInk);
    } else {
      const int level = t < 5500 ? t - 5000 : 7000 - t;
      const int red = colors.background >> 11, green = (colors.background >> 5) & 63;
      assert(red == (colors.background & 31));
      // Each channel must be within half a step of the ideal linear gray ramp.
      assert(std::abs(red * 500 - 31 * level) <= 250);
      assert(std::abs(green * 500 - 63 * level) <= 250);
      assert(colors.darkInk == (level >= 250));
      const auto previous = messageScreenColors(true, true, t - 1).background;
      assert(t < 5500 ? previous <= colors.background : previous >= colors.background);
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

void drawContacts(am1::Experience device, uint64_t time, bool online, uint16_t background) {
  device.freeze();
  checkBands(background, [&](Adafruit_GFX& canvas, int top, int bottom) {
    ContactsUI(canvas).draw(device, time, true, true, online ? "Wi-Fi connected" : "", "", "", top, bottom);
  });
}

// Reference pixels use the pre-#15 sleep layout (e7323c7), including the blink
// and empty animation. Draw directly so a missing ink or background in ScreenStyle fails.
void checkSleep(am1::Experience& device, uint64_t time, bool online, uint16_t bg, bool darkInk) {
  drawContacts(device, time, online, bg);
  GFXcanvas16 expected(320, 240);
  expected.fillScreen(bg);
  auto text = [&](const char* label, int x, int y, int size, uint16_t ink) {
    SmoothFont::draw(expected, label, x, y, size, darkInk ? 0 : ink, bg);
  };
  text("AM-1", 16, 12, 2, ScreenStyle::muted);
  expected.fillCircle(302, 18, 3, online ? ScreenStyle::green : ScreenStyle::muted);
  if (!online) text("WI-FI OFF", 184, 14, 2, ScreenStyle::muted);
  if (device.unread()) {
    const bool countVisible = uint32_t(time) % 1600 < 1100;
    if (device.unread() == 1) {
      // Sample the solid stem of the "1", away from its antialiased edges.
      const uint16_t countInk = darkInk ? 0 : ScreenStyle::white;
      assert(full.getPixel(32, 75) == (countVisible ? countInk : bg));
    }
    if (countVisible) {
      char count[12];
      snprintf(count, sizeof(count), "%d", device.unread());
      text(count, 16, 52, 5, ScreenStyle::white);
    }
    text(device.unread() == 1 ? "New message" : "New messages", 16, 112, 2, ScreenStyle::muted);
  } else {
    IdleShapes::draw(expected, uint32_t(time));
    text("No new messages", 70, 180, 2, ScreenStyle::muted);
  }
  for (int radius : {6, 7}) expected.drawCircle(22, 222, radius, ScreenStyle::blue);
  text("WAKE", 35, 215, 2, ScreenStyle::white);
  assert(!memcmp(full.getBuffer(), expected.getBuffer(), 320 * 240 * sizeof(uint16_t)));
}

// Full-frame fingerprints from the same GFX fixtures rendered at e7323c7.
// Hash RGB565 words in screen order so the checks are independent of host byte order.
void checkPre15Pixels(uint64_t expected) {
  uint64_t hash = 14695981039346656037ULL;
  for (int i = 0; i < 320 * 240; ++i) hash = (hash ^ full.getBuffer()[i]) * 1099511628211ULL;
  assert(hash == expected);
}

void checkScreens() {
  am1::Experience device;
  device.sleep();
  for (auto t : {uint64_t{0}, uint64_t{2000}, uint64_t{6000}, rolloverMs}) {
    checkSleep(device, t, true, 0, false);
  }
  device.wake(0);
  drawContacts(device, 6000, true, 0);
  checkPre15Pixels(0xd968e38f3d01bbf4ULL);
  am1::Message incoming;
  incoming.duration = 1000;
  assert(device.append(incoming));
  device.tick(60000);
  assert(!device.awake);

  struct Sample { uint64_t time; uint16_t bg; bool darkInk; };
  const Sample samples[] = {
    {2000, 0, false}, {5249, 0x7bef, false}, {5250, 0x8410, true}, {5251, 0x8410, true},
    {5600, 0xffff, true}, {6000, 0xffff, true}, // count visible, then blank
    {6749, 0x8410, true}, {6750, 0x8410, true}, {6751, 0x7bef, false},
    {7000, 0, false}, {rolloverMs, 0x94b2, true}
  };
  for (const auto& sample : samples) for (bool online : {true, false})
    checkSleep(device, sample.time, online, sample.bg, sample.darkInk);
  // Wake during white and render the next frame with the same unread message.
  device.wake(6000);
  for (auto t : {uint64_t{6000}, uint64_t{0}, uint64_t{5250}, rolloverMs}) {
    device.view = am1::Contacts;
    drawContacts(device, t, true, 0);
    checkPre15Pixels(0x2152636e4de90b74ULL);
    device.view = am1::History;
    drawContacts(device, t, true, 0);
    checkPre15Pixels(0xf2ea06628ebb3041ULL);
    device.view = am1::SettingsMenu;
    drawContacts(device, t, true, 0);
    checkPre15Pixels(0x75183f1cf8582b90ULL);
  }
  device.sleep();
  assert(device.append(incoming));
  checkSleep(device, 5600, false, 0xffff, true);
  for (int i = 0; i < device.count; ++i) device.messages[i].listened = true;
  checkSleep(device, 5600, false, 0, false);

  am1wifi::Model wifi;
  wifi.page = am1wifi::Password;
  checkBands(0, [&](Adafruit_GFX& canvas, int top, int bottom) {
    WiFiUI(canvas).draw(wifi, 6000, top, bottom);
  });
  checkPre15Pixels(0x8db82f6b0a789897ULL);
  ContactBook book;
  checkBands(0, [&](Adafruit_GFX& canvas, int top, int bottom) {
    ContactSettingsUI(canvas).draw(0, book, top, bottom, true);
  });
  checkPre15Pixels(0xbd3b2beeec7906f6ULL);
  am1app::Frame link{};
  link.state = am1app::LinkState::showing_code;
  strcpy(link.challenge.code, "B-TEST-CODE");
  checkBands(0, [&](Adafruit_GFX& canvas, int top, int bottom) {
    am1app::AppLinkUI(canvas).draw(link, true, true, top, bottom);
  });
  checkPre15Pixels(0x4b367f8580a737bcULL);
}

int main() {
  checkPulse();
  checkScreens();
  std::cout << "Sleep unread cycle, rollover, foreground colors, band parity and pre-#15 pixels passed\n";
}
