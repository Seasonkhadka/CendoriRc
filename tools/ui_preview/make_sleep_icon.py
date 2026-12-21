"""Original sleep icon: bed + analog clock (not the 123RF collage)."""
from __future__ import annotations

import math
from pathlib import Path

from PIL import Image, ImageDraw

OUT = Path(__file__).resolve().parent / "assets"
VIEW = 1000


def _xy(v: float, size: int) -> int:
    return int(round(v / VIEW * size))


def _line(draw: ImageDraw.ImageDraw, size: int, x1, y1, x2, y2, width, fill=255):
    p1 = (_xy(x1, size), _xy(y1, size))
    p2 = (_xy(x2, size), _xy(y2, size))
    w = max(1, _xy(width, size))
    draw.line([p1, p2], fill=fill, width=w)
    r = max(1, w // 2)
    for px, py in (p1, p2):
        draw.ellipse([px - r, py - r, px + r, py + r], fill=fill)


def _rect(draw: ImageDraw.ImageDraw, size: int, x0, y0, x1, y1, fill=255, radius=0):
    box = [_xy(x0, size), _xy(y0, size), _xy(x1, size), _xy(y1, size)]
    if radius <= 0:
        draw.rectangle(box, fill=fill)
    else:
        draw.rounded_rectangle(box, radius=_xy(radius, size), fill=fill)


def _circle(draw: ImageDraw.ImageDraw, size: int, cx, cy, r, fill=255):
    draw.ellipse(
        [_xy(cx - r, size), _xy(cy - r, size), _xy(cx + r, size), _xy(cy + r, size)],
        fill=fill,
    )


def paint_mask(size: int) -> Image.Image:
    mask = Image.new("L", (size, size), 0)
    d = ImageDraw.Draw(mask)

    # Clock at 4:00 — ring then hands, close above the bed.
    cx, cy = 500, 198
    _circle(d, size, cx, cy, 88, 255)
    _circle(d, size, cx, cy, 62, 0)
    _line(d, size, cx, cy, cx, cy - 44, 16)
    ang = math.radians(120)
    _line(d, size, cx, cy, cx + 34 * math.sin(ang), cy - 34 * math.cos(ang), 16)

    # Headboard taller; footboard matches blanket top.
    _rect(d, size, 132, 338, 198, 838)
    _rect(d, size, 812, 448, 876, 838)
    _rect(d, size, 132, 538, 876, 628)

    # Sleeper: pillow, head, blanket.
    _rect(d, size, 214, 512, 392, 574, radius=16)
    _circle(d, size, 308, 458, 54)
    _rect(d, size, 398, 448, 812, 628, radius=42)
    _rect(d, size, 398, 448, 460, 628)

    return mask


def colorize(mask: Image.Image, ink=(0, 0, 0), bg=None) -> Image.Image:
    rgba = Image.new("RGBA", mask.size, (0, 0, 0, 0) if bg is None else bg)
    color = Image.new("RGBA", mask.size, (*ink, 255))
    rgba.paste(color, mask=mask)
    if bg is not None:
        out = Image.new("RGBA", mask.size, bg)
        out.alpha_composite(rgba)
        return out
    return rgba


def write_svg(path: Path) -> None:
    cx, cy = 500, 198
    ang = math.radians(120)
    hx = cx + 34 * math.sin(ang)
    hy = cy - 34 * math.cos(ang)
    svg = f"""<?xml version="1.0" encoding="UTF-8"?>
<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 1000 1000" width="1024" height="1024">
  <g fill="#000" fill-rule="evenodd">
    <path d="M500 110a88 88 0 1 1 0 176 88 88 0 0 1 0-176zm0 26a62 62 0 1 0 0 124 62 62 0 0 0 0-124z"/>
  </g>
  <g stroke="#000" stroke-width="16" stroke-linecap="round">
    <line x1="{cx}" y1="{cy}" x2="{cx}" y2="{cy - 44}"/>
    <line x1="{cx}" y1="{cy}" x2="{hx:.2f}" y2="{hy:.2f}"/>
  </g>
  <g fill="#000">
    <rect x="132" y="338" width="66" height="500"/>
    <rect x="812" y="448" width="64" height="390"/>
    <rect x="132" y="538" width="744" height="90"/>
    <rect x="214" y="512" width="178" height="62" rx="16"/>
    <circle cx="308" cy="458" r="54"/>
    <path d="M398 448h372a42 42 0 0 1 42 42v138H398V448z"/>
  </g>
</svg>
"""
    path.write_text(svg, encoding="utf-8")


def write_lvgl_c(mask: Image.Image, path: Path, name: str, size: int = 160) -> None:
    """ALPHA_8 lv_img_dsc_t, same format as src/ui/img/dash_c_ic_*.c."""
    a8 = mask.resize((size, size), Image.Resampling.LANCZOS)
    flat = list(a8.getdata())
    lines = []
    for i in range(0, len(flat), 32):
        chunk = ",".join("0x%02x" % v for v in flat[i : i + 32])
        lines.append("  " + chunk + ",")
    path.write_text(
        f"""/* Temporary sleep icon for PC sim probe. Same ALPHA_8 as firmware icons. */
#include <lvgl.h>

static const LV_ATTRIBUTE_MEM_ALIGN uint8_t {name}_map[] = {{
{chr(10).join(lines)}
}};

const lv_img_dsc_t {name} = {{
  .header.cf = LV_IMG_CF_ALPHA_8BIT,
  .header.always_zero = 0,
  .header.reserved = 0,
  .header.w = {size},
  .header.h = {size},
  .data_size = {size * size},
  .data = {name}_map,
}};
""",
        encoding="utf-8",
    )


def main() -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    hi = 1024 * 4
    mask = paint_mask(hi).resize((1024, 1024), Image.Resampling.LANCZOS)
    colorize(mask).save(OUT / "sleep_bed_clock.png")
    colorize(mask).resize((256, 256), Image.Resampling.LANCZOS).save(OUT / "sleep_bed_clock_256.png")
    colorize(mask, bg=(242, 243, 247, 255)).save(OUT / "sleep_bed_clock_card.png")
    write_svg(OUT / "sleep_bed_clock.svg")
    write_lvgl_c(mask, OUT / "sleep_bed_clock.c", "sleep_bed_clock", 160)
    print("wrote", OUT)


if __name__ == "__main__":
    main()
