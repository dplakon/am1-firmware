"""Test UX and existing SD/identity recovery against the separate S3 UX variant."""
from pathlib import Path
import subprocess, tempfile
root=Path(__file__).resolve().parents[2]
tests=root/'tests/firmware'
fw=root
gfx=Path.home()/'Maker/libraries/Adafruit_GFX_Library'
if not (gfx/'Adafruit_GFX.cpp').exists():gfx=gfx/'src'
with tempfile.TemporaryDirectory() as tmp:
 for name in ['cloud-s3-ux-test','cloud-s3-ux-display-test','cloud-state-test','cloud-delete-test','cloud-s3-dates-test','usb-blocks-test','usb-drive-test']:
  source=Path(tmp)/(name+'.cpp')
  source.write_text((tests/(name+'.cpp')).read_text().replace('#include "../../', '#include "'+str(fw)+'/'))
  binary=Path(tmp)/name
  cmd=['clang++','-std=c++17','-fsanitize=undefined','-DARDUINO=10819']
  if name=='usb-drive-test':cmd+=['-I',str(tests/'usb-support')]
  for inc in [tests/'cloud-support',tests/'v2-support',tests/'v2-gfx-support',gfx]:cmd+=['-I',str(inc)]
  cmd += [str(source)]
  if 'display' in name:cmd += [str(gfx/'Adafruit_GFX.cpp')]
  subprocess.run(cmd+['-o',str(binary)],check=True)
  subprocess.run([str(binary)],check=True)
