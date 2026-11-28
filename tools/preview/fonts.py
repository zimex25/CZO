# Wspólna mapa czcionek podglądu (Linux): rodzina CSS -> plik TTF.
import os
D='/usr/share/fonts/truetype/'
def path(family, bold, italic):
    f=(family or '').lower()
    if 'consol' in f or 'mono' in f or 'courier' in f: base='liberation/LiberationMono'
    elif 'georgia' in f or 'times' in f or f=='serif': base='liberation/LiberationSerif'
    else: base='liberation/LiberationSans'
    suf='-BoldItalic' if bold and italic else '-Bold' if bold else '-Italic' if italic else '-Regular'
    return D+base+suf+'.ttf'
SYMBOL=D+'dejavu/DejaVuSans.ttf'
