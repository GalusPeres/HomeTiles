"""Pictures and lists of the docs pages, written short in the text.

    ::: tiles                      tiles and half tiles, one scale, in a row
    tile-sensor | Value | alt text
    :::
    ::: popups                     popups side by side, two in a row
    ::: pair                       tiles and the text up to "::: end" on the left, their one popup on the right
    ::: screen                     a whole screen of a panel, column wide
    ::: row                        screens of different shapes at one height
    ::: admin                      a part of the Web Admin, column wide
    ::: side                       one narrow picture right of the text that
    admin-global | Caption | alt   follows, up to "::: end"
    :::
    ::: index                      the list of tile types: anchor | icon | color | name | text
    ::: sizes                      screens in true proportion: anchor | picture | mm | text
    ::: marks                      numbers on the screen above: x% | y% | text

Every picture lies in docs/pictures; its size comes
from the file, so the page never jumps while it loads.
"""
import html
import os
import re

import material
from PIL import Image

ICONS = os.path.join(os.path.dirname(material.__file__), "templates", ".icons", "material")
TILE_SCALE = 150 / 194  # one cell of the 10.1 inch panel is 150 px wide here


def size_of(path):
    with Image.open(path) as picture:
        return picture.size


def icon(name):
    with open(os.path.join(ICONS, name + ".svg"), encoding="utf-8") as f:
        return f.read()


def figure(docs, line, kind, base):
    parts = [p.strip() for p in line.split("|")]
    name, caption = parts[0], parts[1] if len(parts) > 1 else ""
    alt = parts[2] if len(parts) > 2 else caption
    path = os.path.join(docs, "pictures", name + ".webp")
    w, h = size_of(path)
    style = f' style="width:{round(w * TILE_SCALE)}px"' if kind == "tiles" else ""
    look = "ht-pic"
    if kind in ("screen", "screens", "row"):
        look += " ht-pic--screen" + (" ht-pic--upright" if h > w else " ht-pic--square" if h == w else "")
    text = f"<figcaption>{html.escape(caption)}</figcaption>" if caption else ""
    image = (f'<img src="{base}pictures/{name}.webp" alt="{html.escape(alt, quote=True)}" '
             f'width="{w}" height="{h}" loading="lazy">')
    # Tiles stand at their real size; everything else can be shown large
    # (assets/ht/zoom.js). The numbered screen keeps its marks (block "marks").
    if kind != "tiles":
        image = f'<a class="ht-zoom" href="{base}pictures/{name}.webp">{image}</a>'
    return f'<figure class="{look}"{style}>{image}{text}</figure>'


def expand(markdown, docs, base):
    def block(match):
        kind, lines = match.group(1), [l for l in match.group(2).split("\n") if l.strip()]
        if kind == "index":
            rows = []
            for line in lines:
                anchor, name, color, title, text = [p.strip() for p in line.split("|")]
                rows.append(f'<a class="ht-chip" href="#{anchor}" style="--c:{color}"><span class="ht-chip__disc">{icon(name)}</span>'
                            f'<span class="ht-chip__text"><strong>{html.escape(title)}</strong><span>{html.escape(text)}</span></span></a>')
            return '\n<div class="ht-chips">' + "".join(rows) + "</div>\n"
        if kind == "flow":
            nodes = []
            for line in lines:
                name, color, title, text = [p.strip() for p in line.split("|")]
                nodes.append(f'<div class="ht-flow2__node" style="--c:{color}"><span class="ht-flow2__disc">{icon(name)}</span><span><b>{html.escape(title)}</b>{html.escape(text)}</span></div>')
            line = lambda color, text: f'<div class="ht-flow2__line" style="--c:{color}"><span>{text}</span></div>'
            # The panel in the middle: the Bridge on one side, the browser on the other.
            return ('\n<div class="ht-flow2">' + nodes[1] + line("#29B6F6", "encrypted link") + nodes[0]
                    + line("#5d6470", "your browser") + nodes[2] + "</div>\n")
        if kind == "sizes":
            # The screens side by side in their true proportion: anchor | picture | width in mm | text.
            shown = []
            for line in lines:
                anchor, name, wide, text = [p.strip() for p in line.split("|")]
                w, h = size_of(os.path.join(docs, "pictures", name + ".webp"))
                shown.append(f'<a href="#{anchor}" style="--mm:{wide}"><img src="{base}pictures/{name}.webp" alt="" width="{w}" height="{h}"><span>{html.escape(text)}</span></a>')
            return '\n<div class="ht-sizes-box"><div class="ht-sizes">' + "".join(shown) + "</div></div>\n"
        if kind == "marks":
            picture, items = lines[0], [[p.strip() for p in l.split("|")] for l in lines[1:]]
            shown = figure(docs, picture, "screen", base)
            dots = "".join(f'<span class="ht-mark" style="left:{x}%;top:{y}%">{i + 1}</span>' for i, (x, y, _) in enumerate(items))
            shown = shown.replace('<a class="ht-zoom"', '<span class="ht-marked"><a class="ht-zoom"', 1).replace("</a>", f"</a>{dots}</span>", 1)
            notes = "\n".join(f"{i + 1}. {t}" for i, (_, _, t) in enumerate(items))
            return f"\n{shown}\n\n<div class=\"ht-marks\" markdown>\n\n{notes}\n\n</div>\n"
        figures = "".join(figure(docs, line, kind, base) for line in lines)
        return f'\n<div class="ht-pics ht-pics--{kind}">{figures}</div>\n'

    # The tiles of a type and its text (up to "::: end") on the left, its one
    # popup on the right.
    def pair(match):
        lines = [l for l in match.group(1).split("\n") if l.strip()]
        tiles = "".join(figure(docs, l, "tiles", base) for l in lines if not l.startswith("popup-"))
        popup = "".join(figure(docs, l, "popups", base) for l in lines if l.startswith("popup-"))
        return (f'\n<div class="ht-pics ht-pics--pair" markdown>\n<div markdown>\n<div class="ht-pics ht-pics--tiles">{tiles}</div>\n\n'
                f'{match.group(2).strip()}\n\n</div>\n{popup}\n</div>\n')

    markdown = re.sub(r"^::: pair\n(.+?)\n:::\n(.*?)^::: end$", pair, markdown, flags=re.S | re.M)

    # One narrow picture beside the text up to "::: end".
    def side(match):
        shown = figure(docs, match.group(1).strip(), "side", base)
        return f'\n<div class="ht-side" markdown>\n<div markdown>\n\n{match.group(2).strip()}\n\n</div>\n{shown}\n</div>\n'

    markdown = re.sub(r"^::: side\n(.+?)\n:::\n(.*?)^::: end$", side, markdown, flags=re.S | re.M)
    return re.sub(r"^::: (tiles|popups|screen|screens|row|admin|index|marks|steps|flow|sizes)\n(.*?)^:::$", block, markdown, flags=re.S | re.M)
