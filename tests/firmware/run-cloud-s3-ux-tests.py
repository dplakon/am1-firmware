"""Test UX and existing SD/identity recovery against the separate S3 UX variant."""
from pathlib import Path
import argparse, subprocess, tempfile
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
 for name in ['box-reset-test', 'nvs-startup-test', 'firmware-manifest-test', 'firmware-signature-test', 'firmware-updater-test', 'firmware-update-decision-test', 'firmware-release-test', 'app-allowlist-test', 'box-message-test', 'app-link-test', 'cloud-s3-ux-test', 'cloud-s3-ux-display-test', 'cloud-state-test', 'cloud-delete-test', 'cloud-s3-dates-test', 'usb-blocks-test', 'usb-drive-test', 'card-storage-test', 'history-performance-test', 'long-audio-test', 'contact-storage-test', 'contact-display-test', 'control-sound-test', 'mic-filter-test', 'mic-recorder-test', 'playback-filter-test', 'firmware-trial-boot-test', 'firmware-trial-runtime-test']:
  source=Path(tmp)/(name+'.cpp')
  source.write_text((tests/(name+'.cpp')).read_text().replace('#include "../../', '#include "'+str(fw)+'/'))
  binary=Path(tmp)/name
  cmd=['clang++','-std=c++17','-fsanitize=undefined','-DARDUINO=10819']
  if name in ('box-reset-test','nvs-startup-test'):cmd+=['-I',str(tests/'nvs-support')]
  if name in ('firmware-trial-runtime-test','firmware-updater-test'):cmd+=['-I',str(tests/'ota-support'),'-I',str(tests/'app-support')]
  if name=='firmware-release-test':cmd+=['-DARDUINO_ADAFRUIT_FEATHER_ESP32S3']
  if name in ('app-link-test','box-message-test'):cmd+=['-I',str(tests/'app-support')]
  if name in ('control-sound-test','playback-filter-test'):
   cmd+=['-DARDUINO_ADAFRUIT_FEATHER_ESP32S3_NOPSRAM','-I',str(tests/'v2-i2s-support')]
  if name=='mic-recorder-test':
   cmd+=['-DARDUINO_ADAFRUIT_FEATHER_ESP32S3_NOPSRAM','-pthread','-I',str(tests/'s3-audio-support'),'-I',str(tests/'v2-i2s-support')]
  if name=='usb-drive-test':cmd+=['-I',str(tests/'usb-support')]
  for inc in [tests/'cloud-support',tests/'v2-support',tests/'v2-gfx-support',gfx]:cmd+=['-I',str(inc)]
  cmd += [str(source)]
  if 'display' in name or name=='app-link-test':cmd += [str(gfx/'Adafruit_GFX.cpp')]
  arguments = []
  if name in ('firmware-signature-test','firmware-updater-test'):
   openssl = Path('/opt/homebrew/opt/openssl@3')
   cmd += ['-iquote', str(tests), '-I', str(openssl/'include'), '-L', str(openssl/'lib'), '-lcrypto']
   arguments = [str(tests/'fixtures/TEST-ONLY-firmware-release')]
  subprocess.run(cmd+['-o',str(binary)],check=True)
  subprocess.run([str(binary), *arguments],check=True)
