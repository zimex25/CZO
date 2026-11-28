# Rysuje listę rysowania GM Engine (JSON z preview) do PNG — odpowiednik renderera Direct2D, tylko do podglądu.
import json, sys
sys.path.insert(0, __import__('os').path.dirname(__file__))
from PIL import Image, ImageDraw, ImageFont
from fonts import path, SYMBOL

d = json.load(open(sys.argv[1]))
H = int(min(d['h'], float(sys.argv[3]) if len(sys.argv) > 3 else 4000)) + 1
W = int(d['w'])
img = Image.new('RGBA', (W, max(H, 10)), tuple(d['bg']))
cache = {}
def font(fam, size, b, i):
    k = (fam, round(size), b, i)
    if k not in cache: cache[k] = ImageFont.truetype(path(fam, b, i), max(1, round(size)))
    return cache[k]
sym = {}
def symfont(size):
    s = max(1, round(size))
    if s not in sym: sym[s] = ImageFont.truetype(SYMBOL, s)
    return sym[s]

clips = []
def layer_draw(fn):
    # rysuje na warstwie i nakłada z przycięciem i przezroczystością
    lay = Image.new('RGBA', img.size, (0, 0, 0, 0))
    fn(ImageDraw.Draw(lay))
    if clips:
        x, y, w, h = clips[-1]
        m = Image.new('L', img.size, 0)
        ImageDraw.Draw(m).rectangle([x, y, x + w, y + h], fill=255)
        lay.putalpha(Image.composite(lay.getchannel('A'), Image.new('L', img.size, 0), m))
    img.alpha_composite(lay)

def rgba(c, op=1.0): return (c[0], c[1], c[2], int(c[3] * op))

for it in d['items']:
    t = it['t']; x, y, w, h = it['r']; op = it.get('op', 1)
    if y > H: continue
    if t == 0:
        layer_draw(lambda g: g.rounded_rectangle([x, y, x + w - 1, y + h - 1], radius=it['rad'], fill=rgba(it['c'], op)) if it['rad'] > 0 else g.rectangle([x, y, x + w - 1, y + h - 1], fill=rgba(it['c'], op)))
    elif t == 1:
        sd = it['sd']
        def bd(g):
            if it['rad'] > 0 and sd[0][0] > 0:
                g.rounded_rectangle([x, y, x + w - 1, y + h - 1], radius=it['rad'], outline=rgba(sd[0][2], op), width=max(1, round(sd[0][0])))
                return
            tw, rw, bw, lw = [s[0] for s in sd]
            if tw: g.rectangle([x, y, x + w - 1, y + tw - 1], fill=rgba(sd[0][2], op))
            if bw: g.rectangle([x, y + h - bw, x + w - 1, y + h - 1], fill=rgba(sd[2][2], op))
            if lw: g.rectangle([x, y, x + lw - 1, y + h - 1], fill=rgba(sd[3][2], op))
            if rw: g.rectangle([x + w - rw, y, x + w - 1, y + h - 1], fill=rgba(sd[1][2], op))
        layer_draw(bd)
    elif t in (2, 4):
        f = font(it['f'], it['fs'], it['b'], it['i'])
        s = it['s']
        def tx(g):
            xx = x
            for ch in s:  # znaki spoza czcionki (symbole pogody) rysujemy DejaVu
                ff = f if ord(ch) < 0x2000 else symfont(it['fs'])
                g.text((xx, it['bl']), ch, font=ff, fill=rgba(it['c'], op), anchor='ls')
                xx += ff.getlength(ch)
            if it.get('u'): g.line([x, it['bl'] + 2, xx, it['bl'] + 2], fill=rgba(it['c'], op), width=1)
        layer_draw(tx)
    elif t == 3:
        def im(g):
            g.rectangle([x, y, x + w - 1, y + h - 1], fill=(120, 120, 135, int(90 * op)))
            g.line([x, y, x + w, y + h], fill=(160, 160, 170, 120)); g.line([x, y + h, x + w, y], fill=(160, 160, 170, 120))
        layer_draw(im)
    elif t == 5: clips.append((x, y, w, h))
    elif t == 6 and clips: clips.pop()

for c in d['controls']:
    x, y, w, h = c['r']
    def ctl(g):
        k = c['k']
        if k in (5, 6):  # checkbox / radio
            g.rounded_rectangle([x, y, x + w, y + h], radius=3 if k == 5 else w / 2, outline=(140, 140, 150, 255), width=1)
            return
        bg = tuple(c['bg']) if c['bg'][3] else (49, 49, 58, 255)
        g.rounded_rectangle([x, y, x + w - 1, y + h - 1], radius=6, fill=bg, outline=(110, 110, 120, 255))
        g.text((x + 8, y + h / 2), c['l'], font=font('sans', c['fs'], 0, 0), fill=tuple(c['c']) if c['c'][3] else (200, 200, 200, 255), anchor='lm')
    layer_draw(ctl)

img.convert('RGB').save(sys.argv[2])
