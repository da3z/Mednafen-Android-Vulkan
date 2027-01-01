from android_test_environment import required_serial, capture_display_args
"""Real display-0 touch/UI regression on the Retroid; uses existing private ROM fixtures."""
import importlib.util,json,time,re,hashlib
from pathlib import Path
from types import SimpleNamespace
ROOT=Path(__file__).resolve().parents[1]
sp=importlib.util.spec_from_file_location('smoke',ROOT/'scripts/test-android-smoke.py');m=importlib.util.module_from_spec(sp);sp.loader.exec_module(m)
d=m.Device(SimpleNamespace(adb=ROOT/'tools/android-sdk/platform-tools/adb.exe',serial=required_serial(),package='org.mednafen.vulkan'))
out=ROOT/'artifacts/gamepad-tests';out.mkdir(exist_ok=True)
report={'passed':False,'checks':[],'apk_sha256':hashlib.sha256((ROOT/'artifacts/1.32.1.apk').read_bytes()).hexdigest()}
def check(value,name):
 report['checks'].append({'name':name,'passed':bool(value)});assert value,name
def status():
 text=d.send('gamepad-status').stdout.decode();return json.loads(text[text.index('data="')+6:].rsplit('"',1)[0])
def tap(x,y):d.shell('input','-d','0','tap',str(round(x)),str(round(y)));time.sleep(.3)
def shot(name): (out/(name+'.png')).write_bytes(d.adb('exec-out','screencap','-p',*capture_display_args()).stdout)
def launch(core,extra=()):
 d.shell('am','force-stop','org.mednafen.vulkan');home='/data/user/0/org.mednafen.vulkan/files/gamepad-check-'+core
 d.private('mkdir','-p',home)
 args=['-force_module',core,'-sound','1','-filesys.path_firmware','/data/user/0/org.mednafen.vulkan/files/fixtures/firmware',*extra,'/data/user/0/org.mednafen.vulkan/files/fixtures/roms/'+m.CASES[core][1]]
 d.write(home+'/arguments.json',json.dumps(args).encode());d.shell('am','start','--display','0','-n','org.mednafen.vulkan/.MednafenActivity','--es','home',home)
 for _ in range(45):
  time.sleep(1)
  try:
   s=status()
   if s['core']==core:return s
  except Exception:pass
 raise RuntimeError('Core startup timeout: '+core)
def menu():
 d.shell('input','-d','0','keyevent','4');time.sleep(.4)
 check('SDL:RESUMED' in d.send('overlay-status').stdout.decode(),'Menu keeps SDL running')
def hold(x,y):
 d.shell('input','-d','0','motionevent','DOWN',str(round(x)),str(round(y)));time.sleep(.25)
 s=status();d.shell('input','-d','0','motionevent','UP',str(round(x)),str(round(y)));time.sleep(.2);return s
try:
 d.shell('am','force-stop','org.mednafen.vulkan')
 # Isolated overlay-only preferences fixture; no emulator or physical bindings are changed.
 d.private('rm','-f','shared_prefs/GamepadOverlay.xml')
 s=launch('nes');check(not s['enabled'],'NES defaults off')
 menu();tap(445,177);tap(960,278);tap(960,354)
 s=status();check(s['enabled'] and s['width']==1920 and s['height']==1080,'NES enabled on upper 1920x1080 screen')
 alpha=s['opacity'];check(45<=alpha<=55,'Opacity slider works')
 shot('nes-enabled');base=s['native'];a=next(c for c in s['controls'] if c['actions']==['a'])
 held=hold(a['x'],a['y']);check(held['pressed']==['a'] and held['native']!=base,'NES touch reaches actual emulated port')
 check(status()['native']==base,'Touch released without stuck buttons')
 s=launch('nes');check(s['enabled'] and s['opacity']==alpha,'NES settings persist after process restart')
 s=launch('psx',('-psx.input.port1','dualshock'));check(not s['enabled'] and s['opacity']==70,'PSX defaults independent from NES')
 menu();shot('psx-menu');tap(445,177);tap(960,278)
 # PSX hint adds a text row; dismiss dialog with Back instead of guessing Continue Y.
 d.shell('input','-d','0','keyevent','4');time.sleep(.4)
 s=status();check(s['enabled'] and s['sticks'],'PSX clean outline with sticks')
 shot('psx-sticks');base=s['native'];stick=next(c for c in s['controls'] if c['actions']==['analog_left'])
 d.shell('input','-d','0','motionevent','DOWN',str(round(stick['x'])),str(round(stick['y'])))
 d.shell('input','-d','0','motionevent','MOVE',str(round(stick['x']+70)),str(round(stick['y'])))
 time.sleep(.3);held=status();d.shell('input','-d','0','motionevent','UP',str(round(stick['x']+70)),str(round(stick['y'])))
 check(held['native']!=base,'PSX left stick reaches DualShock axes');check('dualshock' in held['native'],'DualShock selected explicitly by test')
 right=next(c for c in status()['controls'] if c['actions']==['analog_right'])
 d.shell('input','-d','0','motionevent','DOWN',str(round(right['x'])),str(round(right['y'])))
 d.shell('input','-d','0','motionevent','MOVE',str(round(right['x'])),str(round(right['y']-65)))
 time.sleep(.3);held=status();d.shell('input','-d','0','motionevent','UP',str(round(right['x'])),str(round(right['y']-65)))
 check(held['native']!=base,'PSX right stick reaches DualShock axes')

 tap(960,90);s=status();check(not s['sticks'] and not any(c for c in s['controls'] if c['actions'][0].startswith('analog_')),'PSX hide sticks button')
 shot('psx-hidden');s=launch('psx');check(s['enabled'] and not s['sticks'],'PSX hidden sticks persist after restart')
 tap(960,90);check(status()['sticks'],'PSX show sticks button');shot('psx-final')
 s=launch('nes');check(s['enabled'] and s['opacity']==alpha,'PSX changes do not overwrite NES settings')
 # Leave overlays off on the device after verification; clean installs default to off.
 menu();tap(445,177);tap(960,354)
 s=launch('psx');menu();tap(445,177);d.shell('input','-d','0','keyevent','4')
 check(not status()['enabled'],'Overlay can be disabled again')
 crash=d.adb('logcat','-b','crash','-d').stdout.decode(errors='replace');(out/'crash.txt').write_text(crash,encoding='utf8')
 report['passed']=True
finally:
 (out/'result.json').write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf8')
 (out/'commands.json').write_text(json.dumps(d.commands,ensure_ascii=False,indent=2),encoding='utf8')
 print(json.dumps(report,ensure_ascii=False,indent=2))
