"""Render supplied RetroArch CFG/PNG gamepad art for the user's selection."""
from pathlib import Path
import html
import json
import re
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT/'gamepads'
OUT = ROOT/'artifacts/gamepad-previews'
OUT.mkdir(parents=True, exist_ok=True)
FONT = 'C:/Windows/Fonts/arial.ttf'


def font(size):
    return ImageFont.truetype(FONT, size)


def config(path):
    result = {}
    for line in path.read_text(encoding='utf-8-sig').splitlines():
        match = re.match(r'\s*([\w]+)\s*=\s*(.*?)\s*$', line)
        if match:
            result[match[1]] = match[2].strip('"')
    return result


GAME = {'up', 'down', 'left', 'right', 'a', 'b', 'x', 'y', 'l', 'r', 'l2', 'r2',
        'l3', 'r3', 'start', 'select', 'analog_left', 'analog_right', 'dpad_area',
        'abxy_area', 'analog_left_x_minus', 'analog_left_x_plus', 'analog_left_y_minus',
        'analog_left_y_plus', 'analog_right_x_minus', 'analog_right_x_plus',
        'analog_right_y_minus', 'analog_right_y_plus', 'nul', 'null'}


def render(relative, index=0):
    path = SOURCE/relative
    cfg = config(path)
    prefix = f'overlay{index}'
    w, h = 960, 540
    img = Image.new('RGBA', (w,h), '#151b25')
    draw = ImageDraw.Draw(img)
    draw.rectangle((120,0,840,h), fill='#202b3a')
    draw.text((w//2,h//2), 'GAME', fill='#42536a', font=font(40), anchor='mm')
    count = 0
    missing = []
    # These previews use 16:9 output and normalized CFG positions. Decorative
    # descriptors (nul) remain, while emulator/menu/hide/rotate actions go away.
    background = cfg.get(prefix+'_overlay')
    if background:
        p = path.parent/background
        if p.exists():
            img.alpha_composite(Image.open(p).convert('RGBA').resize((w,h), Image.Resampling.LANCZOS))
    for i in range(int(cfg.get(prefix+'_descs', '0'))):
        key = f'{prefix}_desc{i}'
        parts = cfg.get(key, '').split(',')
        if len(parts) < 6:
            continue
        actions = set(parts[0].split('|'))
        if not actions.issubset(GAME):
            continue
        asset = cfg.get(key+'_overlay')
        if not asset:
            continue
        p = path.parent/asset
        if not p.exists():
            missing.append(str(p.relative_to(SOURCE)))
            continue
        x,y,rx,ry = [float(parts[j]) for j in (1,2,4,5)]
        if cfg.get(prefix+'_normalized', 'false') != 'true':
            raise ValueError(f'Non-normalized layout: {relative}:{index}')
        iw,ih = max(1,round(2*rx*w)),max(1,round(2*ry*h))
        art = Image.open(p).convert('RGBA').resize((iw,ih),Image.Resampling.LANCZOS)
        img.alpha_composite(art,(round(x*w-iw/2),round(y*h-ih/2)))
        count += 1
    assert not missing, missing
    assert count, f'No art: {relative}:{index}'
    return img.convert('RGB'),cfg.get(prefix+'_name', str(index))


rows = [
 ('NES', 'flat/nes.cfg','clean-outline/19.5x9/nes.cfg','nes/nes.cfg'),
 ('SNES', 'flat/snes.cfg','clean-outline/19.5x9/snes.cfg','snes/snes.cfg'),
 ('GB / GBC', 'flat/gameboy.cfg','clean-outline/19.5x9/gb_gbc.cfg','gameboy/gameboy.cfg'),
 ('GBA', 'flat/gba.cfg','clean-outline/19.5x9/gba.cfg','gba/gba.cfg'),
 ('Mega Drive', 'flat/genesis.cfg','clean-outline/19.5x9/genesis.cfg','genesis/genesis.cfg'),
 ('PlayStation', 'flat/psx.cfg','clean-outline/19.5x9/ps1.cfg','psx/psx.cfg'),
 ('PC Engine', 'flat/turbografx-16.cfg','clean-outline/19.5x9/pce.cfg','flat/turbografx-16_6-button.cfg'),
 ('Saturn', 'flat/saturn.cfg','clean-outline/19.5x9/saturn.cfg','Named_Overlays/Sega - Saturn.cfg'),
]
cards = []


def sheet(name, entries, columns=3, headings=None):
    tw,th = 600,396
    top = 50 if headings else 0
    canvas = Image.new('RGB',(tw*columns,top+th*((len(entries)+columns-1)//columns)),'#0b0e14')
    draw = ImageDraw.Draw(canvas)
    if headings:
        for col,title in enumerate(headings):
            draw.text((col*tw+14,12),title,font=font(25),fill='white')
    for i,(label,relative,index) in enumerate(entries):
        preview,variant=render(relative,index)
        image_name=re.sub('[^a-zA-Z0-9]+','-', relative+f'-{index}')+'.png'
        preview.save(OUT/image_name)
        x,y=(i%columns)*tw,top+(i//columns)*th
        draw.text((x+12,y+7),label,font=font(24),fill='white')
        draw.text((x+12,y+38),relative,font=font(16),fill='#a8b4c8')
        canvas.paste(preview.resize((tw-16,329),Image.Resampling.LANCZOS),(x+8,y+62))
        cards.append({'label':label,'cfg':relative,'index':index,'layout':variant,'image':image_name})
    canvas.save(OUT/(name+'.jpg'),quality=94)


for page in range(2):
    entries=[]
    for label,*paths in rows[page*4:(page+1)*4]:
        entries.extend((label,p,0) for p in paths)
    sheet(f'comparison-{page+1}',entries,headings=['1. Flat / Named','2. Clean Outline','3. Separate / alternatives'])

sheet('other-consoles',[
 ('Master System / Game Gear','flat/sms.cfg',0),
 ('Master System / Game Gear','clean-outline/19.5x9/sms_gg.cfg',0),
 ('PC-FX','flat/pc-fx.cfg',0),
 ('Virtual Boy','flat/virtualboy.cfg',0),
 ('Atari Lynx','flat/atari_lynx.cfg',0),
 ('Neo Geo Pocket','flat/neogeo_pocket.cfg',0),
 ('WonderSwan','flat/wonderswan.cfg',0),
],headings=['Other consoles','',''])

psx=[]
for relative in ['flat/psx.cfg','flat/psx-simple.cfg','dual-shock/psx-black.cfg',
                 'lite/PSX.cfg','lite/DualShock.cfg','lite/DualShock_Full.cfg']:
    cfg=config(SOURCE/relative)
    # Show the initial layout; list the available names in the HTML catalogue.
    analog=any('analog_left' in v or 'analog_right' in v for k,v in cfg.items() if re.match(r'overlay0_desc\d+$',k))
    psx.append(('PSX: '+('sticks' if analog else 'digital'),relative,0))
sheet('psx-alternatives',psx,headings=['PSX alternatives','',''])
sheet('psx-stick-modes',[
 ('DualShock: no sticks','lite/DualShock.cfg',0),
 ('DualShock: left stick','lite/DualShock.cfg',1),
 ('DualShock: both sticks','lite/DualShock.cfg',3),
],headings=['PSX: switchable modes','',''])

body=''.join(f'<article><h2>{html.escape(c["label"])}</h2><p>{html.escape(c["cfg"])} · {html.escape(c["layout"])}</p><img src="{c["image"]}"></article>' for c in cards)
(OUT/'index.html').write_text('''<!doctype html><meta charset="utf-8"><title>Mednafen gamepad previews</title>
<style>body{background:#10141d;color:#eee;font:16px sans-serif;margin:24px}main{display:grid;grid-template-columns:repeat(auto-fit,minmax(460px,1fr));gap:20px}article{background:#1e2634;padding:16px}img{width:100%}p{overflow-wrap:anywhere}h2{margin:0}</style>
<h1>Превью оверлеев · 16:9</h1><p>Исходные PNG и координаты CFG. Служебные кнопки исключены, прозрачность 100%. Это макеты, не снимки работающего APK. Clean Outline исходно рассчитан на 19.5:9.</p><main>'''+body+'</main>',encoding='utf8')
(OUT/'catalog.json').write_text(json.dumps(cards,ensure_ascii=False,indent=2)+'\n',encoding='utf8')
print(f'{len(cards)} previews: {OUT}')
