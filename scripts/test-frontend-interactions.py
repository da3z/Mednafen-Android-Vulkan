from android_test_environment import required_serial, capture_display_args
import subprocess,time,json,hashlib
from pathlib import Path
root=Path.cwd();out=root/'artifacts/frontend';adb=[str(root/'tools/android-sdk/platform-tools/adb.exe'),'-s',required_serial()]
def run(*args):
 r=subprocess.run(adb+list(args),capture_output=True);assert r.returncode==0,r.stderr;return r.stdout
def tap(x,y,wait=1):run('shell','input','-d','0','tap',str(x),str(y));time.sleep(wait)
def shot(name): (out/(name+'.png')).write_bytes(run('exec-out','screencap','-p',*capture_display_args()))
run('shell','am','force-stop','org.mednafen.vulkan')
run('shell','am','start','-W','--display','0','-n','org.mednafen.vulkan/.FrontendActivity');time.sleep(2)
# Copy only a user-owned test ROM, not firmware, into the new user's library.
rom=next((root/'roms').rglob('*.nes'));run('push',str(rom),'/sdcard/Mednafen/roms/'+rom.name)
tap(335,275);shot('game-list')
tap(713,165);shot('settings-before')
tap(820,390);shot('settings-after')
config=run('shell','cat','/sdcard/Mednafen/mednafen.cfg').decode()
(out/'config-after-edit.cfg').write_text(config,encoding='utf-8')
assert '\nvideo.fs 0\n' in config.replace('\r','')
# Restore fullscreen with the same real UI action.
tap(820,390)
tap(220,165);tap(600,480);tap(1808,275);shot('launch-dialog')
