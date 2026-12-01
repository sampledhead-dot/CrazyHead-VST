# Genera src/fonts.h: fuentes con suavizado (alfa 0..255) para la pantalla de Melodee. Inter (OFL).
from PIL import Image, ImageDraw, ImageFont
import sys
CH = [chr(c) for c in range(32, 127)] + list("ÁÉÍÓÚáéíóúÑñÜü·«»–…‹›−")
FONTS = [("f10", "Inter-SemiBold.otf", 11), ("f13", "Inter-Bold.otf", 13), ("f20", "Inter-ExtraBold.otf", 20)]
out = ["// Generado por tools/gen_font.py (Inter, SIL OFL 1.1). No editar a mano.", "#pragma once", "#include <cstdint>",
       "struct Glyph { uint32_t cp; int16_t adv, x, y, w, h; uint32_t off; };",
       "struct Font { int asc, h; const Glyph* g; int n; const uint8_t* a; };"]
for name, file, size in FONTS:
    f = ImageFont.truetype("/usr/share/fonts/opentype/inter/" + file, size)
    asc, desc = f.getmetrics()
    glyphs, alpha = [], []
    for c in CH:
        adv = round(f.getlength(c))
        bb = f.getbbox(c)
        w, h = max(0, bb[2] - bb[0]), max(0, bb[3] - bb[1])
        off = len(alpha)
        if w and h:
            im = Image.new("L", (w, h), 0)
            ImageDraw.Draw(im).text((-bb[0], -bb[1]), c, font=f, fill=255)
            alpha += list(im.tobytes())
        glyphs.append(f"{{{ord(c)},{adv},{bb[0]},{bb[1]},{w},{h},{off}}}")
    out.append(f"static const uint8_t {name}_a[] = {{{','.join(map(str, alpha)) or '0'}}};")
    out.append(f"static const Glyph {name}_g[] = {{{','.join(glyphs)}}};")
    out.append(f"static const Font {name} {{{asc},{asc+desc},{name}_g,{len(glyphs)},{name}_a}};")
open(sys.argv[1], "w").write("\n".join(out) + "\n")
