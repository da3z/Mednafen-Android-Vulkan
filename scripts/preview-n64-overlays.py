"""Preview the supplied N64 artwork with emulator service controls removed."""
from pathlib import Path
import json
import re
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
SOURCE = ROOT / 'gamepads'
OUT = ROOT / 'artifacts/n64-overlay-previews'
OUT.mkdir(parents=True, exist_ok=True)
GAME = set('up down left right a b x y l r l2 r2 start analog_left analog_right nul null r_x_minus r_x_plus r_y_minus r_y_plus'.split())

def config(path):
    values = {}
    for line in path.read_text(encoding='utf-8-sig').splitlines():
        m = re.match(r'\s*(\w+)\s*=\s*(.*?)\s*$', line)
        if m:
            values[m[1]] = m[2].strip('"')
    return values

def font(size):
    return ImageFont.truetype('C:/Windows/Fonts/arial.ttf', size)

def render(relative, index):
    path = SOURCE / relative
    cfg = config(path)
    prefix = f'overlay{index}'
    w, h = 960, 540
    image = Image.new('RGBA', (w, h), '#151b25')
    draw = ImageDraw.Draw(image)
    draw.rectangle((120, 0, 840, h), fill='#202b3a')
    draw.text((480, 220), 'GAME', anchor='mm', font=font(36), fill='#43566e')
    normalized = cfg.get(prefix + '_normalized') == 'true'
    background = cfg.get(prefix + '_overlay')
    if background:
        art = Image.open(path.parent / background).convert('RGBA')
        sw, sh = art.size
        # In the legacy bitmap, service buttons are baked into the PNG.
        mask = ImageDraw.Draw(art)
        for i in range(int(cfg[prefix + '_descs'])):
            parts = cfg[f'{prefix}_desc{i}'].split(',')
            if not set(parts[0].split('|')).issubset(GAME):
                x, y, rx, ry = (float(parts[j]) for j in (1, 2, 4, 5))
                mask.rectangle((int(x-rx), int(y-ry), int(x+rx), int(y+ry)), fill=(0, 0, 0, 0))
        image.alpha_composite(art.resize((w, h), Image.Resampling.LANCZOS))
    else:
        sw, sh = w, h
    descriptors = list(range(int(cfg[prefix + '_descs'])))
    # Draw stick bases before their movable knobs, even if the CFG lists them later.
    descriptors.sort(key=lambda i: cfg.get(f'{prefix}_desc{i}', '').split(',')[0] not in ('nul', 'null'))
    for i in descriptors:
        key = f'{prefix}_desc{i}'
        parts = cfg.get(key, '').split(',')
        if len(parts) < 6 or not set(parts[0].split('|')).issubset(GAME):
            continue
        asset = cfg.get(key + '_overlay')
        # Glow images are active-touch feedback, not the resting appearance.
        if not asset or 'glow' in asset:
            continue
        asset_path = path.parent / asset
        assert asset_path.exists(), asset_path
        x, y, rx, ry = (float(parts[j]) for j in (1, 2, 4, 5))
        if not normalized:
            x, y, rx, ry = x/sw, y/sh, rx/sw, ry/sh
        iw, ih = max(1, round(rx*w*2)), max(1, round(ry*h*2))
        art = Image.open(asset_path).convert('RGBA').resize((iw, ih), Image.Resampling.LANCZOS)
        image.alpha_composite(art, (round(x*w-iw/2), round(y*h-ih/2)))
    return image.convert('RGB')

ENTRIES = [
    ('1. Clean Outline - 16:9', 'clean-outline/n64.cfg', 0),
    ('2. Clean Outline - 19.5:9 layout', 'clean-outline/19.5x9/n64.cfg', 0),
    ('3. Flat - analog', 'flat/nintendo64.cfg', 2),
    ('4. N64 - analog', 'n64/n64.cfg', 3),
    ('5. N64 Classic - analog', 'n64/old/n64.cfg', 0),
    ('6. Named N64 - stick + D-pad', 'Named_Overlays/Nintendo - Nintendo 64.cfg', 0),
    ('7. Named N64DD - stick + D-pad', 'Named_Overlays/Nintendo - Nintendo 64DD.cfg', 0),
    ('8. Flat Legacy - analog', 'flat/old/flat-n64.cfg', 1),
    ('3D. Flat - D-pad', 'flat/nintendo64.cfg', 0),
    ('4D. N64 - D-pad', 'n64/n64.cfg', 0),
    ('5D. N64 Classic - D-pad', 'n64/old/n64.cfg', 1),
    ('8D. Flat Legacy - D-pad', 'flat/old/flat-n64.cfg', 0),
]
catalog = []
for page, entries in enumerate((ENTRIES[:8], ENTRIES[8:]), 1):
    tw, th = 800, 512
    canvas = Image.new('RGB', (tw*2, th*((len(entries)+1)//2)), '#0b0e14')
    draw = ImageDraw.Draw(canvas)
    for i, (label, relative, index) in enumerate(entries):
        preview = render(relative, index)
        filename = label.split('.')[0] + '.png'
        preview.save(OUT / filename)
        x, y = (i % 2)*tw, (i // 2)*th
        draw.text((x+12, y+8), label, font=font(27), fill='white')
        draw.text((x+12, y+43), relative, font=font(17), fill='#a8b4c8')
        canvas.paste(preview.resize((784, 441), Image.Resampling.LANCZOS), (x+8, y+68))
        catalog.append(dict(label=label, cfg=relative, index=index, image=filename))
    canvas.save(OUT / f'comparison-{page}.jpg', quality=95)
(OUT / 'catalog.json').write_text(json.dumps(catalog, indent=2) + '\n', encoding='utf-8')
print(f'{len(catalog)} N64 previews: {OUT}')
