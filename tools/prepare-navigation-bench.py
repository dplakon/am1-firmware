"""Stage the same navigation probes in a fresh sketch copy of r13 or PR A.

Usage: python3 tools/prepare-navigation-bench.py SOURCE NEW_DIRECTORY
Compile NEW_DIRECTORY/am1-firmware with the README bench build settings.
One input per trial. Wait for the [NAV] line before the next input.
"""
import argparse
from pathlib import Path

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("source", type=Path)
parser.add_argument("destination", type=Path)
args = parser.parse_args()
sketch = args.destination / "am1-firmware"
sketch.mkdir(parents=True, exist_ok=False)

# Measure from control input through the last band of the first new frame,
# or through I2S enable. Keep all probes out of shipping builds.
probes = r'''#pragma once
#include <SD.h>
namespace nav {
inline unsigned opens,stats;
inline uint32_t start;
inline const char* action;
inline bool frame;
inline void begin(const char* name){
  action=name;start=millis();opens=stats=0;frame=false;
}
inline void finish(){
  if(!action)return;
  Serial.printf("[NAV] action=%s elapsed_ms=%lu opens=%u stats=%u min_heap=%u\n",
                action,(unsigned long)(millis()-start),opens,stats,ESP.getMinFreeHeap());
  action=nullptr;
}
template<class... Args> inline File open(Args... args){
  if(action)++opens;
  return SD.open(args...);
}
inline bool exists(const char* path){
  if(action)++stats;
  return SD.exists(path);
}
}
'''
(sketch / "NavigationBench.h").write_text(probes)

hooks = {
    "am1-firmware.ino": {
        "void control(char input,int delta,uint32_t now){": """
  if(input=='b')nav::begin(device.view==am1::History?"history":"dial");
  if(input=='p')nav::begin("play");""",
        "void drawScreen(uint32_t now){": """
  nav::frame=nav::action && strcmp(nav::action,"play");""",
        "displayRow+=DisplayCanvas::bandRows;": """
  if(nav::frame && displayRow>=240)nav::finish();""",
    },
    "Catalog.h": {"struct stat entry;": "\n  if(nav::action)++nav::stats;"},
    "SdPlayer.h": {"running=true;": '\n      if(nav::action && !strcmp(nav::action,"play"))nav::finish();'},
}
for name in hooks:
    if not (args.source / name).is_file():
        parser.error(f"Missing {name}")
for path in args.source.iterdir():
    if path.suffix not in {".ino", ".cpp", ".h"}:
        continue
    source = path.read_text()
    for marker, probe in hooks.get(path.name, {}).items():
        if source.count(marker) != 1:
            parser.error(f"Review probe location in {path.name} for {marker}")
        source = source.replace(marker, marker + probe)
    if path.name in {"Catalog.h", "GroupBook.h", "GroupCatalog.h", "GroupHistory.h",
                      "LegacyStorage.h", "Storage.h", "SdPlayer.h"}:
        source = '#include "NavigationBench.h"\n' + source
        source = source.replace("SD.open(", "nav::open(").replace("SD.exists(", "nav::exists(")
    (sketch / path.name).write_text(source)
print(sketch)
