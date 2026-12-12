"""Test UX and existing SD/identity recovery against the separate S3 UX variant."""
from pathlib import Path
import argparse, subprocess, tempfile, os
root=Path(__file__).resolve().parents[2]
tests=root/'tests/firmware'
fw=root
parser=argparse.ArgumentParser(description=__doc__)
parser.add_argument('--libraries',type=Path,default=Path.home()/'Maker/libraries',help='Arduino sketchbook libraries directory')
args=parser.parse_args()
gfx=args.libraries/'Adafruit_GFX_Library'
if not (gfx/'Adafruit_GFX.cpp').exists():gfx=gfx/'src'
if not (gfx/'Adafruit_GFX.cpp').exists():parser.error('Adafruit GFX source not found; pass --libraries pointing to your Arduino libraries directory')
with tempfile.TemporaryDirectory() as tmp:
 for name in ['app-allowlist-test','app-allowlist-enforcement-test','app-link-test','cloud-s3-ux-test','cloud-s3-ux-display-test','cloud-state-test','cloud-delete-test','cloud-s3-dates-test','usb-blocks-test','usb-drive-test','card-storage-test','history-performance-test','long-audio-test','contact-storage-test','contact-display-test','first-run-display-test','control-sound-test','mic-filter-test','mic-recorder-test','playback-filter-test']:
  source=Path(tmp)/(name+'.cpp')
  source.write_text((tests/(name+'.cpp')).read_text().replace('#include "../../', '#include "'+str(fw)+'/'))
  binary=Path(tmp)/name
  cmd=['clang++','-std=c++17','-fsanitize=undefined','-DARDUINO=10819']
  if name in ('app-link-test','app-allowlist-enforcement-test'):cmd+=['-I',str(tests/'app-support')]
  if name in ('control-sound-test','playback-filter-test'):
   cmd+=['-DARDUINO_ADAFRUIT_FEATHER_ESP32S3_NOPSRAM','-I',str(tests/'v2-i2s-support')]
  if name=='mic-recorder-test':
   cmd+=['-DARDUINO_ADAFRUIT_FEATHER_ESP32S3_NOPSRAM','-pthread','-I',str(tests/'s3-audio-support'),'-I',str(tests/'v2-i2s-support')]
  if name in ('contact-display-test','first-run-display-test'):
   ssl=Path(os.environ.get('OPENSSL_PREFIX','/opt/homebrew/opt/openssl'));cmd+=['-I',str(ssl/'include'),'-L',str(ssl/'lib'),'-lssl','-lcrypto']
  if name=='usb-drive-test':cmd+=['-I',str(tests/'usb-support')]
  for inc in [tests/'cloud-support',tests/'v2-support',tests/'v2-gfx-support',gfx]:cmd+=['-I',str(inc)]
  cmd += [str(source)]
  if 'display' in name or name in ('app-link-test','app-allowlist-enforcement-test'):cmd += [str(gfx/'Adafruit_GFX.cpp')]
  subprocess.run(cmd+['-o',str(binary)],check=True)
  subprocess.run([str(binary)],check=True)
