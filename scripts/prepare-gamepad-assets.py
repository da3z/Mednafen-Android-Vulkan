"""Import only game controls from the supplied RetroArch overlay artwork."""
from pathlib import Path
import hashlib
import json
import re
import shutil

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT/'gamepads'
OUT = ROOT/'android/assets/gamepads'
OUT.mkdir(parents=True, exist_ok=True)
CLEAN = 'clean-outline/19.5x9/'
PROFILES = {
 'nes': CLEAN+'nes.cfg', 'snes': CLEAN+'snes.cfg', 'snes_faust': CLEAN+'snes.cfg',
 'gb': CLEAN+'gb_gbc.cfg', 'gba': CLEAN+'gba.cfg', 'md': CLEAN+'genesis.cfg',
 'sms': CLEAN+'sms_gg.cfg', 'gg': CLEAN+'sms_gg.cfg',
 'pce': CLEAN+'pce.cfg', 'pce_fast': CLEAN+'pce.cfg', 'psx': CLEAN+'ps1.cfg',
 'ss': CLEAN+'saturn.cfg', 'pcfx': 'flat/pc-fx.cfg', 'vb': 'flat/virtualboy.cfg',
 'lynx': 'flat/atari_lynx.cfg', 'ngp': 'flat/neogeo_pocket.cfg', 'wswan': 'flat/wonderswan.cfg',
 'n64': 'Named_Overlays/Nintendo - Nintendo 64.cfg',
}
BASE = {k:k for k in ('up','down','left','right','a','b','x','y','l','r','l2','r2','l3','r3','select','start')}
MAPS = {
 'gba': {'l':'shoulder_l','r':'shoulder_r'},
 'psx': {'a':'circle','b':'cross','x':'triangle','y':'square','l':'l1','r':'r1'},
 'md': {'y':'a','b':'b','a':'c','l':'x','x':'y','r':'z','select':'mode'},
 'ss': {'y':'a','b':'b','a':'c','x':'x','l':'y','r':'z','l2':'ls','r2':'rs'},
 'sms': {'b':'fire1','a':'fire2','start':'pause'},
 'gg': {'b':'button1','a':'button2'},
 'pce': {'a':'i','b':'ii','start':'run'}, 'pce_fast': {'a':'i','b':'ii','start':'run'},
 'pcfx': {'a':'i','b':'ii','y':'iii','x':'iv','l':'v','r':'vi','start':'run'},
 'vb': {'up':'up-l','down':'down-l','left':'left-l','right':'right-l',
        'l2':'up-r','l3':'down-r','r2':'left-r','r3':'right-r','l':'lt','r':'rt'},
 'wswan': {'up':'up-x','down':'down-x','left':'left-x','right':'right-x',
           'r2':'up-y','l2':'down-y','l':'left-y','r':'right-y'},
 'lynx': {'start':'option_1','select':'option_2'}, 'ngp': {'start':'option'},
}
ART = set()
manifest = {}
for core, relative in PROFILES.items():
 path = SRC/relative
 cfg = {}
 for line in path.read_text(encoding='utf-8-sig').splitlines():
  match = re.match(r'\s*(\w+)\s*=\s*(.*?)\s*$',line)
  if match: cfg[match[1]]=match[2].strip('"')
 assert cfg.get('overlay0_normalized') == 'true', relative
 mapping = dict(BASE, **MAPS.get(core,{}))
 descriptors = []
 for i in range(int(cfg['overlay0_descs'])):
  key=f'overlay0_desc{i}'
  fields=cfg[key].split(',')
  actions=fields[0].split('|')
  if core=='n64':
   # The supplied Named CFG draws A/B as decoration and puts their input
   # descriptors beyond overlay0_descs. Attach input to the visible art.
   n64_actions={'left':['left'],'right':['right'],'up':['up'],'down':['down'],
                'b|y':['a','b'],'r2|a':['c_right'],'r2|b':['c_down'],
                'r2|x':['c_up'],'r2|y':['c_left'],
                'r2|x|y':['c_up','c_left'],'r2|a|b':['c_right','c_down'],
                'r2|y|b':['c_left','c_down'],'r2|x|a':['c_up','c_right'],
                'left|up':['left','up'],'right|up':['right','up'],
                'left|down':['left','down'],'right|down':['right','down'],
                'l':['l'],'r':['r'],'l2':['z'],'start':['start'],
                'analog_left':['analog_left'],'nul':['nul']}
   if fields[0] not in n64_actions: continue
   actions=n64_actions[fields[0]]
   art_name=Path(cfg.get(key+'_overlay','')).name
   if art_name=='N64_A.png': actions=['a']
   if art_name=='N64_B.png': actions=['b']
   # These are Mednafen names already, including the C-button chords.
   mapping={a:a for a in ('up','down','left','right','a','b','z','l','r','start',
                             'c_up','c_down','c_left','c_right')}
  if any(a not in mapping and a not in ('nul','analog_left','analog_right') for a in actions):
   continue
  image=cfg.get(key+'_overlay','')
  if core=='n64' and actions==['nul'] and not image: continue
  original_image=image
  if image:
   source=(path.parent/image).resolve()
   assert source.is_relative_to(SRC.resolve()) and source.is_file(), source
   image=hashlib.sha256(source.read_bytes()).hexdigest()[:24]+'.png'
   shutil.copyfile(source,OUT/image)
   ART.add(image)
  descriptor={'actions':[mapping.get(a,a) for a in actions], 'x':float(fields[1]), 'y':float(fields[2]),
              'shape':fields[3], 'rx':float(fields[4]), 'ry':float(fields[5]), 'image':image,
              'stick': ('analog_' in fields[0] or 'stick_base' in original_image or fields[0] in ('l3','r3') and core=='psx'),
              'glow': 'glow' in original_image}
  descriptors.append(descriptor)
 if core=='lynx':
  descriptors.append({'actions':['pause'],'x':.9375,'y':.95,'shape':'rect','rx':.045,'ry':.035,
                      'image':'','label':'Pause','stick':False,'glow':False})
 profile={'core':core,'source':relative,'aspect':float(cfg.get('overlay0_aspect_ratio','1.7777778')),
          'style':'Clean Outline' if relative.startswith(CLEAN) else ('Named N64' if core=='n64' else 'Flat'),
          'descriptors':descriptors}
 (OUT/(core+'.json')).write_text(json.dumps(profile,ensure_ascii=False,indent=2)+'\n',encoding='utf8')
 manifest[core]={'source':relative,'controls':len(descriptors)}
(OUT/'profiles.json').write_text(json.dumps(manifest,indent=2)+'\n',encoding='utf8')
(OUT/'NOTICE.txt').write_text('Gamepad CFG/PNG artwork supplied by the user from RetroArch overlays.\n'
 'Clean Outline, Flat and Named N64 layouts adapted to Mednafen input names. Original CFG paths are retained in profiles.json.\n'
 'Only landscape game controls are imported. No firmware or game images are included.\n',encoding='utf8')
print(f'{len(PROFILES)} core profiles, {len(ART)} PNG files prepared in {OUT}')
