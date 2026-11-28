# Generuje tabelę szerokości znaków (przy rozmiarze 100 px) dla miernika tekstu w podglądzie.
import sys; sys.path.insert(0, '.')
from PIL import ImageFont
from fonts import path, SYMBOL
ranges=list(range(0x20,0x250))+list(range(0x2000,0x2070))+list(range(0x2190,0x21FF))+list(range(0x2600,0x2700))+list(range(0x25A0,0x2600))
out=open(sys.argv[1],'w')
for fam in ['sans','serif','mono']:
    for b in (0,1):
        for i in (0,1):
            f=ImageFont.truetype(path(fam,b,i),100); s=ImageFont.truetype(SYMBOL,100)
            asc,desc=f.getmetrics()
            out.write(f"F {fam} {b} {i} {asc} {desc}\n")
            ws=[]
            for c in ranges:
                ch=chr(c)
                try:
                    use = f if f.getmask(ch).getbbox() or ch==' ' or c<0x2000 else s
                    w=use.getlength(ch)
                except Exception: w=55
                ws.append(f"{c}:{w:.2f}")
            out.write(' '.join(ws)+"\n")
