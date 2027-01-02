"""Display-0 N64 overlay input and persistence checks on the connected Android device.

Run only after other device tests have finished. Uses private local ROM fixtures.
"""
import argparse
import hashlib
import importlib.util
import json
from pathlib import Path
import re
import time
from types import SimpleNamespace
import xml.etree.ElementTree as ET
from android_test_environment import capture_display_args

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('netplay', ROOT/'scripts/test-android-netplay.py')
m = importlib.util.module_from_spec(spec)
spec.loader.exec_module(m)
p = argparse.ArgumentParser(description=__doc__)
p.add_argument('--serial', required=True)
p.add_argument('--apk', type=Path, required=True)
p.add_argument('--output', type=Path, required=True)
cli = p.parse_args()
out = cli.output.resolve()
out.mkdir(parents=True, exist_ok=False)
a = SimpleNamespace(adb=ROOT/'tools/android-sdk/platform-tools/adb.exe', serial=cli.serial,
                    package='org.mednafen.vulkan')
d = m.Adb(a)
report = {'passed':False, 'apk_sha256':hashlib.sha256(cli.apk.read_bytes()).hexdigest(), 'checks':[]}
home = f'/data/user/0/{a.package}/files/n64-overlay-check'
pref = f'/data/user/0/{a.package}/shared_prefs/GamepadOverlay.xml'
original = None

def check(value, name):
    report['checks'].append({'name':name, 'passed':bool(value)})
    assert value, name

def status():
    raw = d.shell('am','broadcast','-a',a.package+'.COMMAND','-p',a.package,'--es','command','gamepad-status').decode()
    return json.loads(raw.split('data="',1)[1].rsplit('"',1)[0])

def tap(x,y):
    d.shell('input','-d','0','tap',str(round(x)),str(round(y)))
    time.sleep(.25)

def ui():
    for _ in range(2):
        d.shell('uiautomator','dump','/data/local/tmp/mednafen-overlay-ui.xml',check=False)
        raw=d.shell('cat','/data/local/tmp/mednafen-overlay-ui.xml',check=False)
        try: return ET.fromstring(raw)
        except ET.ParseError: time.sleep(.5)
    # Some dual-display Android builds expose no accessibility root. The upper
    # display menu has a fixed, independently verified 1920x1080 layout.
    tree=ET.Element('hierarchy')
    ET.SubElement(tree,'node',{'class':'android.widget.CheckBox','bounds':'[440,155][490,199]'})
    ET.SubElement(tree,'node',{'class':'android.widget.SeekBar','bounds':'[445,258][1475,298]'})
    report['checks'].append({'name':'Accessibility unavailable; upper-display coordinate fallback','passed':True})
    return tree

def click(node, fraction=.5):
    x1,y1,x2,y2 = map(int,re.findall(r'\d+',node.attrib['bounds']))
    tap(x1+(x2-x1)*fraction,(y1+y2)/2)

def menu():
    d.shell('input','-d','0','keyevent','4')
    time.sleep(.4)
    raw=d.shell('am','broadcast','-a',a.package+'.COMMAND','-p',a.package,'--es','command','overlay-status')
    check(b'SDL:RESUMED' in raw,'Back menu keeps emulation running')
    return ui()

def launch():
    d.shell('am','force-stop',a.package)
    d.shell('am','start','-W','--display','0','-n',a.package+'/.MednafenActivity','--es','home',home)
    for _ in range(90):
        time.sleep(1)
        try:
            s=status()
            if s['core']=='n64' and len(s['native'].split(';')[-1])==12: return s
        except (ValueError,IndexError): pass
    raise RuntimeError('N64 startup timeout')

def motion(action,x,y):
    d.shell('input','-d','0','motionevent',action,str(round(x)),str(round(y)))

def rawpad(s):
    return bytes.fromhex(s['native'].split(';')[-1])

try:
    d.run('install','-r',str(cli.apk.resolve()),timeout=180)
    d.shell('am','force-stop',a.package)
    original=d.read(pref,check=False)
    root=ET.fromstring(original) if original.strip() else ET.Element('map')
    for node in list(root):
        if node.attrib.get('name','').startswith('n64.'): root.remove(node)
    d.write(pref,ET.tostring(root,encoding='utf-8',xml_declaration=True))
    d.app('mkdir','-p',home)
    args=['-force_module','n64','-sound','1',
          '-filesys.path_firmware',f'/data/user/0/{a.package}/files/netplay-assets/firmware',
          f'/data/user/0/{a.package}/files/netplay-assets/n64/Tony Hawk\'s Pro Skater 2 (USA).z64']
    d.write(home+'/arguments.json',json.dumps(args).encode())
    s=launch()
    check(s['supported'] and not s['enabled'] and s['opacity']==70,'N64 supported and defaults off at 70% opacity')
    check(s['source']=='Named_Overlays/Nintendo - Nintendo 64.cfg','Chosen Named N64 source')
    tree=menu()
    click(next(n for n in tree.iter('node') if n.attrib.get('class')=='android.widget.CheckBox'))
    click(next(n for n in tree.iter('node') if n.attrib.get('class')=='android.widget.SeekBar'),.4)
    d.shell('input','-d','0','keyevent','4')
    time.sleep(.4)
    s=status(); alpha=s['opacity']
    check((s['width'],s['height'])==(1920,1080),'Upper display in landscape 1920x1080')
    check(s['enabled'] and 35<=alpha<=45,'Checkbox and opacity slider work')
    allowed={'a','b','z','start','up','down','left','right','l','r','c_up','c_down','c_left','c_right','analog_left'}
    check({v for c in s['controls'] for v in c['actions']}<=allowed,'Only N64 game controls exposed')
    image=d.run('exec-out','screencap','-p',*capture_display_args())
    (out/'overlay.png').write_bytes(image[image.index(b'\x89PNG'):])
    baseline=rawpad(status())
    for bit,name in enumerate(('a','b','z','start','up','down','left','right','l','r','c_up','c_down','c_left','c_right')):
        c=next(c for c in s['controls'] if c['actions']==[name])
        motion('DOWN',c['x'],c['y']); time.sleep(.2)
        held=status()
        motion('UP',c['x'],c['y']); time.sleep(.2)
        actual=int.from_bytes(rawpad(held)[:2],'little')
        check(actual==(1<<bit),name+' reaches its exact native button bit')
        check(rawpad(status())==baseline,name+' releases without sticking')
    stick=next(c for c in s['controls'] if c['actions']==['analog_left'])
    for dx,dy,axis in ((90,0,2),(-90,0,2),(0,90,4),(0,-90,4)):
        motion('DOWN',stick['x'],stick['y'])
        motion('MOVE',stick['x']+dx,stick['y']+dy);time.sleep(.2)
        held=rawpad(status())
        motion('UP',stick['x']+dx,stick['y']+dy);time.sleep(.2)
        value=int.from_bytes(held[axis:axis+2],'little')
        center=int.from_bytes(baseline[axis:axis+2],'little')
        check((value>center if dx+dy>0 else value<center),'Analog axis direction '+str((dx,dy)))
        check(rawpad(status())==baseline,'Analog release centers the stick')
    s=launch()
    check(s['enabled'] and s['opacity']==alpha,'N64 enable and opacity persist after restart')
    (out/'status.json').write_text(json.dumps(s,indent=2),encoding='utf-8')
    menu()
    click(next(n for n in ui().iter('node') if n.attrib.get('class')=='android.widget.CheckBox'))
    d.shell('input','-d','0','keyevent','4')
    check(not status()['enabled'],'Overlay can be disabled')
    report['passed']=True
finally:
    d.shell('am','force-stop',a.package,check=False)
    if original is not None:
        if original.strip(): d.write(pref,original)
        else: d.app('rm','-f',pref,check=False)
    (out/'result.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(json.dumps(report,indent=2))
