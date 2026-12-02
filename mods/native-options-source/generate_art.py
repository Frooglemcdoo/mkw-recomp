"""Render PC menu labels from a locally installed font into build-only textures."""
from itertools import groupby
import os
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont


def font(size):
    default = Path(os.environ.get('WINDIR', 'C:/Windows')) / 'Fonts/arialbi.ttf'
    return ImageFont.truetype(os.environ.get('MKW_UI_FONT', str(default)), size)


def write_array(file, kind, name, values):
    file.write(f'constexpr {kind} {name}[] = {{\n')
    for i in range(0, len(values), 24):
        file.write(','.join(str(v) for v in values[i:i+24]) + ',\n')
    file.write('};\n')


def generate(destination):
    label = Image.new('L', (1100, 210))
    ImageDraw.Draw(label).text((18, 4), 'Quit Game', font=font(150), fill=255)
    label = label.crop(label.getbbox())
    with (destination/'quit_wordmark.h').open('w') as f:
        f.write('namespace quit_wordmark {\n')
        f.write(f'constexpr int width={label.width}, height={label.height};\n')
        write_array(f, 'unsigned char', 'coverage', list(label.tobytes()))
        f.write('}\n')
    with (destination/'dialog_art.h').open('w') as f:
        f.write('#include <cstdint>\nnamespace dialog_art {\nconstexpr int width=1700,height=530;\n')
        for selected in ('confirm', 'cancel'):
            # The palette index encodes opacity for anti-aliased white text.
            panel = Image.new('L', (1700, 530))
            draw = ImageDraw.Draw(panel)
            for i in range(2):
                left = 60 + i * 820
                draw.polygon([(left+28,274),(left+780,274),(left+752,446),(left,446)],
                             fill=2 if ('confirm','cancel')[i] == selected else 1)
            labels = [('Quit to desktop?',850,118,118),('Confirm',450,360,88),('Cancel',1270,360,88)]
            rgba = Image.new('RGBA', panel.size)
            colors = [(0,0,0,0),(24,27,35,252),(255,195,37,255)]
            for value in (1,2):
                rgba.paste(colors[value], mask=panel.point(lambda p: 255 if p==value else 0))
            draw = ImageDraw.Draw(rgba)
            for text,x,y,size in labels:
                face = font(size)
                draw.text((x+4,y+5),text,font=face,anchor='mm',fill=(24,24,25,235))
                draw.text((x,y),text,font=face,anchor='mm',fill='white')
            indexed = rgba.quantize(colors=128, method=Image.Quantize.FASTOCTREE)
            indices = indexed.tobytes()
            palette = list(indexed.getpalette('RGBA'))
            runs = [(sum(1 for _ in run)<<8)|index for index,run in groupby(indices)]
            assert sum(v>>8 for v in runs)==1700*530 and max(indices)*4+3 < len(palette)
            write_array(f, 'uint8_t', selected+'Palette', palette)
            write_array(f, 'uint32_t', selected+'Runs', runs)
        f.write('}\n')
