from android_test_environment import required_serial, capture_display_args
import subprocess,zipfile,hashlib,json,time
from pathlib import Path
root=Path.cwd();out=root/'artifacts/frontend';out.mkdir(exist_ok=True)
adb=[str(root/'tools/android-sdk/platform-tools/adb.exe'),'-s',required_serial()]
def run(*args):
 r=subprocess.run(adb+list(args),capture_output=True);print(r.stdout.decode(errors='replace'));assert r.returncode==0,r.stderr;return r.stdout
old=root/'artifacts/Mednafen-Vulkan-1.32.1-android-cli-validated.apk';new=root/'artifacts/Mednafen-Vulkan-1.32.1-android-debug.apk'
with zipfile.ZipFile(old) as a,zipfile.ZipFile(new) as b:
 libs={n:hashlib.sha256(b.read(n)).hexdigest() for n in a.namelist() if n.startswith('lib/')}
 assert all(a.read(n)==b.read(n) for n in libs)
 assert 'assets/licenses/Mednaffe-COPYING' in b.namelist()
 assert not any(n.lower().endswith(('.bin','.rom','.nes','.cue','.bios')) for n in b.namelist())
(out/'native-comparison.json').write_text(json.dumps(libs,indent=2))
run('install','-r',str(new));run('shell','am','force-stop','org.mednafen.vulkan')
run('shell','appops','set','org.mednafen.vulkan','MANAGE_EXTERNAL_STORAGE','deny')
run('shell','am','start','-W','--display','0','-n','org.mednafen.vulkan/.FrontendActivity');time.sleep(2)
(out/'permission-screen.png').write_bytes(subprocess.check_output(adb+['exec-out','screencap','-p',*capture_display_args()]))
run('shell','appops','set','org.mednafen.vulkan','MANAGE_EXTERNAL_STORAGE','allow')
run('shell','am','force-stop','org.mednafen.vulkan');run('shell','am','start','-W','--display','0','-n','org.mednafen.vulkan/.FrontendActivity');time.sleep(3)
run('shell','ls','-la','/sdcard/Mednafen/firmware')
(out/'main-screen.png').write_bytes(subprocess.check_output(adb+['exec-out','screencap','-p',*capture_display_args()]))
(out/'activity.txt').write_bytes(run('shell','dumpsys','activity','activities'))
