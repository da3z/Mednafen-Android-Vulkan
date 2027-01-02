from android_test_environment import required_serial, capture_display_args
"""Display-0 startup-only Slang picker regression on the ARM64 Retroid."""
import hashlib,importlib.util,json,time,traceback
from pathlib import Path
from types import SimpleNamespace
ROOT=Path(__file__).resolve().parents[1]
sp=importlib.util.spec_from_file_location('smoke',ROOT/'scripts/test-android-smoke.py');m=importlib.util.module_from_spec(sp);sp.loader.exec_module(m)
d=m.Device(SimpleNamespace(adb=ROOT/'tools/android-sdk/platform-tools/adb.exe',serial=required_serial(),package='org.mednafen.vulkan'))
out=ROOT/'artifacts/shader-ui';out.mkdir(exist_ok=True)
base='/storage/emulated/0/Mednafen';cfg=base+'/mednafen.cfg';preset=base+'/shaders/crt/crt-guest-advanced.slangp'
report={'passed':False,'apk_sha256':hashlib.sha256((ROOT/'artifacts/1.32.1.apk').read_bytes()).hexdigest(),'checks':[]}
def check(v,name):
 report['checks'].append({'name':name,'passed':bool(v)});assert v,name
def tap(x,y):d.shell('input','-d','0','tap',str(x),str(y));time.sleep(.4)
def screenshot(name): (out/(name+'.png')).write_bytes(d.adb('exec-out','screencap','-p',*capture_display_args()).stdout)
def values():
 return dict(l.split(' ',1) for l in d.shell('cat',cfg).stdout.decode().splitlines() if not l.startswith(';') and ' ' in l)
def frontend():
 d.shell('am','start','--display','0','-n','org.mednafen.vulkan/.FrontendActivity');time.sleep(1.5)
 tap(1200,180);tap(250,730)
def choose():tap(1200,380);tap(600,510);screenshot('final-picker');tap(850,620)
original=None
try:
 d.shell('am','force-stop','org.mednafen.vulkan')
 original=d.shell('cat',cfg).stdout
 frontend();choose();check(values().get('nes.vulkan.shader')==preset,'NES preset selected through file picker')
 others={k:v for k,v in values().items() if k.endswith('.vulkan.shader') and k!='nes.vulkan.shader'}
 screenshot('final-selected')
 d.shell('am','force-stop','org.mednafen.vulkan');frontend()
 check(values().get('nes.vulkan.shader')==preset,'Preset persists after process restart');screenshot('final-persisted')
 tap(1200,380);tap(540,630)
 check(values().get('nes.vulkan.shader')=='','Disable saves an empty preset')
 check(others=={k:v for k,v in values().items() if k.endswith('.vulkan.shader') and k!='nes.vulkan.shader'},'Other core choices remain independent')
 choose()
 # Start a separate test home: never modify a running emulator configuration.
 d.shell('am','force-stop','org.mednafen.vulkan');home='/data/user/0/org.mednafen.vulkan/files/slang-ui-lock'
 d.private('mkdir','-p',home)
 argv=['-force_module','nes','-filesys.path_firmware','/data/user/0/org.mednafen.vulkan/files/fixtures/firmware','/data/user/0/org.mednafen.vulkan/files/fixtures/roms/'+m.CASES['nes'][1]]
 d.write(home+'/arguments.json',json.dumps(argv).encode());d.write(home+'/mednafen.cfg',('nes.vulkan.shader '+preset+'\nsound 1\nsound.volume 100\n').encode())
 d.shell('am','start','--display','0','-n','org.mednafen.vulkan/.MednafenActivity','--es','home',home)
 for _ in range(120):
  if b'Vulkan Slang frame:' in d.read(home+'/stdout.txt',check=False):break
  time.sleep(1)
 else:raise RuntimeError('Shader game did not start for UI lock test')
 frontend();before=d.shell('cat',cfg).stdout;tap(1200,380);screenshot('final-running-lock')
 # The lock dialog has only OK. Tapping where Disable would be must not alter the file.
 tap(540,630);check(d.shell('cat',cfg).stdout==before,'Shader selection/disable cannot write while emulator process is running')
 check(b'Vulkan Slang frame:' in d.read(home+'/stdout.txt'),'Lock exercised with a real running Slang game')
 report['passed']=True
except Exception as e:report.update(error=str(e),traceback=traceback.format_exc())
finally:
 d.shell('am','force-stop','org.mednafen.vulkan')
 if original is not None:
  # Preserve all user settings; this test's own earlier NES choice is disabled afterward.
  text=original.decode();text='\n'.join('nes.vulkan.shader ' if l.startswith('nes.vulkan.shader ') else l for l in text.splitlines())+'\n'
  d.adb('shell','-T','cat > '+cfg,data=text.encode())
 (out/'result.json').write_text(json.dumps(report,ensure_ascii=False,indent=2)+'\n',encoding='utf8')
print(json.dumps(report,ensure_ascii=False,indent=2))
raise SystemExit(0 if report['passed'] else 1)
