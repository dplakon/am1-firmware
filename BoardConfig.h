#pragma once
#include <stdint.h>
#include "AudioLimits.h"
#if !defined(ARDUINO_ADAFRUIT_FEATHER_ESP32S3_NOPSRAM) && !defined(ARDUINO_ADAFRUIT_FEATHER_ESP32S3)
#error "Select the matching Adafruit Feather ESP32-S3 board: No PSRAM (8MB flash) or 2MB PSRAM (4MB flash)."
#endif
namespace board {
constexpr int tftCS=9,tftDC=10,tftReset=-1,sdCS=5,touchIRQ=6;
constexpr int spiClock=36,spiMISO=37,spiMOSI=35;
constexpr int bclk=18,lrclk=17,speakerData=8,micData=16; // A0, A1, A5, A2
constexpr int play=39,record=38,led=13,sda=3,scl=4,qtPower=7; // Play TX, Record RX
constexpr int rotation=3,encoderAddress=0x37;
constexpr uint32_t captureRate=am1audio::sampleRate,captureSeconds=am1audio::maxSeconds;
constexpr float micGain=4.0f;
// Standard S3 Philips receiver; no classic ESP32 register timing tweaks.
}
