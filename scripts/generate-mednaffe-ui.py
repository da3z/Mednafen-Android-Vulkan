from pathlib import Path
import json, xml.etree.ElementTree as ET
root=Path(__file__).resolve().parents[1]
defaults={}; descriptions={}; comments=[]
for line in (root/'artifacts/android-defaults.cfg').read_text(encoding='utf-8').splitlines():
    if line.startswith(';'):
        if len(line)<600: comments.append(line[1:])
    elif line and ' ' in line:
        key,value=line.split(' ',1); defaults[key]=value; descriptions[key]='\n'.join(comments); comments=[]
    elif not line: comments=[]
defaults['filesys.path_firmware']='firmware' # resolved by UserStorage at runtime
defaults['netplay.host']='gs.emu-land.net'; defaults['netplay.port']='4046'
defaults['video.driver']='vulkan'; defaults['video.fs']='1'
defaults['sound']='1'; defaults['sound.volume']='100'
for k in defaults:
    if k.endswith('.stretch'): defaults[k]='aspect'
    if k.startswith('filesys.path_') and '/data/' in defaults[k]: defaults[k]=k.removeprefix('filesys.path_')
groups=[]
main=ET.parse(root/'mednaffe-0.9.3/share/glade/MainWindow.ui').getroot()
for store,kind in [('global_settings_store','global'),('systems_store','system')]:
    obj=main.find(f".//object[@id='{store}']")
    for row in obj.findall('.//row'):
        cols={c.get('id'):c.text for c in row.findall('col')}
        if not cols.get('1'): continue
        file=root/('mednaffe-0.9.3/share/glade/'+cols['1']+'.ui')
        if not file.exists(): continue
        fields=[]; seen=set()
        for w in ET.parse(file).getroot().iter('object'):
            p={v.get('name').replace('_','-'):v.text or '' for v in w.findall('property')}
            key=p.get('command','').lstrip('-')
            if key not in defaults or key in seen: continue
            seen.add(key)
            field={'key':key,'label':p.get('label') or key,'type':w.get('class'),'help':p.get('tooltip-text') or descriptions.get(key,''),'values':p.get('values','').replace('\\n','\n')}
            if key=='video.driver': field['values']='vulkan\ndefault'
            if key=='sound.driver': field['values']='default\nsdl'
            fields.append(field)
        groups.append({'name':cols['0'],'id':cols['1'],'kind':kind,'fields':fields})
asset=root/'android/assets/mednaffe-ui.json'; asset.parent.mkdir(parents=True,exist_ok=True)
asset.write_text(json.dumps({'attribution':'Settings layout derived from Mednaffe 0.9.3, Copyright AmatCoder, GPL-3.0-or-later','defaults':defaults,'descriptions':descriptions,'groups':groups},ensure_ascii=False,separators=(',',':')),encoding='utf-8')
print(f'{len(defaults)} defaults, {len(groups)} groups, {sum(len(g["fields"]) for g in groups)} widgets')
