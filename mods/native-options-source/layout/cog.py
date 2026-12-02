"""Draw the Options shortcut and encode the generated image as ASTC blocks."""
from math import cos, pi, sin
from PIL import Image, ImageDraw
from astc_encoder import ASTCConfig, ASTCContext, ASTCImage, ASTCProfile, ASTCSwizzle, ASTCType


def blocks():
    canvas = Image.new('RGBA', (560,560))
    draw = ImageDraw.Draw(canvas)
    draw.ellipse((30,30,529,529), fill='#df1822')
    draw.ellipse((47,47,512,512), outline='ivory', width=12)
    face = Image.new('L', canvas.size)
    pen = ImageDraw.Draw(face)
    points = []
    for tooth in range(8):
        for pos, radius in ((-.50,130),(-.28,130),(-.20,167),(.20,167),(.28,130)):
            angle = (tooth + pos)*pi/4
            points.append((280 + radius*cos(angle),280 + radius*sin(angle)))
    pen.polygon(points, fill=255)
    pen.ellipse((219,219,341,341), fill=0)
    canvas.paste('#941421',(5,9,565,569),face)
    canvas.paste('#fff7e4',(0,0,560,560),face)
    img = canvas.resize((140,140), Image.Resampling.LANCZOS)
    ctx = ASTCContext(ASTCConfig(ASTCProfile.LDR_SRGB,4,4,quality=95))
    return ctx.compress(ASTCImage(ASTCType.U8,140,140,data=img.tobytes()), ASTCSwizzle.from_str('RGBA'))
