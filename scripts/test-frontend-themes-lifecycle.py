from android_test_environment import required_serial, capture_display_args
import subprocess,time,json,re
from pathlib import Path
root=Path.cwd();adb=[str(root/'tools/android-sdk/platform-tools/adb.exe'),'-s',required_serial()];out=root/'artifacts/frontend'
def run(*a):return subprocess.check_output(adb+list(a))
def tap(x,y,wait=1):run('shell','input','-d','0','tap',str(x),str(y));time.sleep(wait)
def shot(n):(out/(n+'.png')).write_bytes(run('exec-out','screencap','-p',*capture_display_args()))
def prefs():return run('shell','run-as','org.mednafen.vulkan','cat','shared_prefs/FrontendActivity.xml')
def restart():run('shell','am','force-stop','org.mednafen.vulkan');run('shell','am','start','-W','--display','0','-n','org.mednafen.vulkan/.FrontendActivity');time.sleep(2)
restart();tap(700,165);tap(220,280)
tap(1200,575,2);assert b'name="dark" value="false"' in prefs();shot('appearance-light');restart();shot('restart-light');assert b'name="dark" value="false"' in prefs()
tap(700,165);tap(220,280);tap(1200,460,2);assert b'name="dark" value="true"' in prefs();shot('appearance-black')
tap(220,390);tap(820,390)
config=run('shell','cat','/sdcard/Mednafen/mednafen.cfg').replace(b'\r',b'');assert b'\nvideo.fs 0\n' in config
shot('config-edited');tap(820,390)
tap(220,165);tap(600,480);tap(1800,280);tap(1400,733,8)
log=run('shell','run-as','org.mednafen.vulkan','cat','files/frontend-runtime/stdout.txt');assert b'Driver: Vulkan' in log;assert b'1920 x 1080' in log
(out/'game-stdout.txt').write_bytes(log);shot('game')
run('shell','input','-d','0','keyevent','4');time.sleep(1);shot('game-menu')

