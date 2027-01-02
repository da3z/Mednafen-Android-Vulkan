#!/usr/bin/env python3
"""Keep ParaLLEl VI gamma-dither phase deterministic after state transfer."""
from pathlib import Path
import sys

path = Path(sys.argv[1]) / 'mupen64plus-video-paraLLEl/parallel.c'
text = path.read_text()
save = '\trdp->field[3] = 1337;'
load = '\tfield_count = there ? rdp->field[0] : field_count + 0x10000;'
assert text.count(save) == text.count(load) == 1
text = text.replace(save, save + '''
\t/* VI gamma dithering uses a separate scanout clock. */
\trdp->field[4] = processor.vi.frame_count;
\trdp->field[5] = processor.vi.last_valid_frame_count;''')
text = text.replace(load, load + '''
\tif (there && have_processor)
\t{
\t\tprocessor.vi.frame_count = rdp->field[4];
\t\tprocessor.vi.last_valid_frame_count = rdp->field[5];
\t}''')
path.write_text(text)
