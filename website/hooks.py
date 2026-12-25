"""Build hooks of the HomeTiles site (mkdocs.yml).

- Panels: a page of its own, made from the "Device Support" part of
  docs/index.md, so the list of panels has one source.
- Start (index.md) uses its own template (overrides/home.html): the demo and
  the way to a flashed panel. It is the only page that runs HomeTiles; the
  docs pages, Tiles included, are plain pages to read (user 2026-12-21: the
  panel on the Tiles page held 18 of the 25 types and made the page a special
  case), with a link to the demo.
- The start page's own files (website/start) come along into the site.
"""
import os
import re
import shutil
import sys

from mkdocs.structure.files import File

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import shots  # noqa: E402  the pages' pictures and lists (shots.py)

HERE = os.path.dirname(os.path.abspath(__file__))
START = os.path.join(HERE, "start")  # the start page: content, style, scripts, pictures

PANELS_START = "## Device Support"
PANELS_END = '<script src="javascripts/device-status.js?v=3" defer></script>'


SIZES = ["10.1", "8", "7", "5", "4.3", "4"]
PANELS_INTRO = """# Panels

HomeTiles runs on these touch panels. Pick yours by size, and compare the model on the label at the back: even small differences in the name need their own firmware. Then [flash it](index.md#yours).

## Which one to buy { #which-one }

These five panels belong to the maintainer. Every version is tested on them completely before it comes out, so they are the safest choice:

@@OWN@@

All sizes in their true proportion:

::: sizes
inch-10-1 | size-10-1 | 217 | 10.1 inches
inch-8 | size-8 | 172 | 8 inches
inch-7 | size-7 | 153 | 7 inches
inch-5 | size-5 | 111 | 5 inches
inch-4-3 | size-4-3 | 94 | 4.3 inches
inch-4 | size-4 | 72 | 4 inches
:::

| | ESP32-P4 | ESP32-S3 |
| --- | --- | --- |
| Sizes | 4 to 10.1 inches | Mostly 4 inches, a few with 5 and 7 |
| Camera pictures | Up to 30 per second | About 15 per second, on some 4-inch panels |
| Upright | Yes | Only the 7-inch ones |
| Voice assistant | Yes, with speaker and microphone | No |

For a new panel, the **ESP32-P4** is the better choice. The ESP32-S31 is new, with one panel so far.

| You want | Look at |
| --- | --- |
| Voice assistant | Every ESP32-P4 panel except the JC1060P470C V1 |
| Built-in camera | M5Stack Tab5, Guition JC8012P4A1, Waveshare LCD-7, LCD-8 and LCD-10.1 (P4) |
| Network cable | Waveshare 86 Panel ETH-2RO |
| Relays | Waveshare 86 Panel ETH-2RO, Golden Security GS-T3E, Guition ESP32-4848S040 with relay |
| Buttons, sensors, LED strips | Panels with [free pins](hardware-io.md#available-pins) |

**P4 v3.x** in a name means a newer revision of the same chip. The installer checks it when it connects.

Besides the panel you need a USB data cable, a computer with Chrome or Edge, and Home Assistant 2025.11 or newer.

"""
# The maintainer's own panels, tested with every version (start/index.html, OWN);
# their status is a word like the others.
OWN = ["Guition JC8012P4A1 V2", "Waveshare LCD-8 (P4)", "M5Stack Tab5", "Waveshare LCD-4B (P4)", "Guition ESP32-4848S040C_I"]
STATES = """
## What the status means { #status }

- **Maintainer’s:**{ .ht-state-own } one of the maintainer's own panels. Every version is tested on it completely.
- **Tested:**{ .ht-state-tested } runs on a real panel, confirmed by the maintainer or an owner.
- **Partial:**{ .ht-state-partial } runs, but one part is missing or not checked. The **i** says which.
- **Experimental:**{ .ht-state-experimental } new, and not confirmed on a real panel yet, or only in parts.
- **Pending:**{ .ht-state-pending } built, but nobody has reported back.

If you own a panel that is not confirmed yet, tell us how it runs [on GitHub](https://github.com/GalusPeres/HomeTiles/discussions).
"""


def _panels(text):
    """The list of panels by size, from the tables of docs/index.md: size and
    chip as columns, the state in its color, its note as it is."""
    start = text.index(PANELS_START)
    end = text.index(PANELS_END) + len(PANELS_END)
    body = text[start:end]
    rows, chip = [], ""
    for line in body.split("\n"):
        if line.startswith("### "):
            chip = line[4:].strip().replace("ESP32-", "")
        cells = [c.strip() for c in line.strip().strip("|").split(" | ")]
        if not line.startswith("| ") or len(cells) != 4 or cells[0] in ("Model", "---"):
            continue
        inch, resolution = [c.strip() for c in cells[1].replace('"', "").split("/")]
        state = re.search(r'ht-device-state">(\w+)', cells[2]).group(1)
        own = cells[0] in OWN
        shown = cells[2].replace('ht-device-state">' + state, 'ht-device-state"><span class="ht-state-own">Maintainer’s</span>', 1) if own else cells[2].replace('ht-device-state">' + state, f'ht-device-state"><span class="ht-state-{state.lower()}">{state}</span>', 1)
        rows.append((min(SIZES, key=lambda s: abs(float(s) - float(inch))), cells[0], inch, resolution.replace("×", " × "), chip, shown, cells[3]))
    by_name = {r[1]: r for r in rows}
    own = [by_name[name] for name in OWN]  # a KeyError: a name changed in index.md
    own_table = ('<div class="ht-panels ht-panels--own" markdown>\n\n| Panel | Screen | Chip | Size | |\n| --- | --- | --- | --- | --- |\n'
                 + "\n".join(f"| {r[1]}<span class=\"ht-sub\">{r[3]}, {r[4]}</span> | {r[3]} | {r[4]} | {r[0]} inches | {r[6].replace('[Link]', '[Shop]')} |" for r in own) + "\n\n</div>")
    out = [PANELS_INTRO.replace("@@OWN@@", own_table)]
    for size in SIZES:
        of = sorted((r for r in rows if r[0] == size), key=lambda r: r[1].lower())
        out.append(f'## {size} inches {{ #inch-{size.replace(".", "-")} data-toc-label="{size} inches" }}\n\n<div class="ht-panels" markdown>\n\n'
                   "| Panel | Screen | Chip | Status | |\n| --- | --- | --- | --- | --- |\n"
                   + "\n".join(f"| {r[1]}<span class=\"ht-sub\">{r[3]}, {r[4]}</span> | {r[3]} | {r[4]} | {r[5]} | {r[6].replace('[Link]', '[Shop]')} |" for r in of) + "\n\n</div>\n")
    assert len(rows) == sum(1 for r in rows if r[0] in SIZES)
    first_note = body.index('class="ht-device-note"')
    notes = body[body.rindex("<", 0, first_note):]
    return "\n".join(out) + STATES + "\n" + notes, len(rows)


def on_files(files, config):
    with open(os.path.join(config["docs_dir"], "index.md"), encoding="utf-8") as source:
        text = source.read()
    body, count = _panels(text)
    print(f"[panels] {count} rows")
    # Raw HTML keeps its links as written: the page lies one folder deeper.
    body = body.replace('src="javascripts/', 'src="../javascripts/').replace('href="faq/', 'href="../faq/')
    files.append(File.generated(config, "panels.md", content="---\ntitle: Panels\n---\n\n" + body))
    return files


# Addresses of the old docs that are the start page's steps now. README, forum
# posts and older panels link to them: the page sends on at once
# (docs-session.mjs clicks the marked link), an old anchor to its own step.
MOVED = {"installer.md": "index.md#yours", "flashing.md": "index.md#yours", "home-assistant-setup.md": "index.md#connect"}
MOVED_TEXT = """# This page has moved

HomeTiles is now installed on the start page: [Get started]({target}){{data-docs-redirect=""}}.

<script>(function () {{
  var to = {{"#install-the-bridge": "#connect", "#set-up-the-display": "#connect", "#add-your-tiles": "#tiles"}}[location.hash];
  var link = document.querySelector("[data-docs-redirect]");
  if (to && link) link.hash = to;
}})();</script>
"""


def on_page_markdown(markdown, page, config, files):
    path = page.file.src_uri
    if path in MOVED:
        page.meta["search"] = {"exclude": True}
        page.meta["hide"] = ["toc"]
        return MOVED_TEXT.format(target=MOVED[path])
    # The search: what holds today before what an old version brought.
    if path.startswith("releases/"):
        page.meta["search"] = {"boost": 0.1}
    elif path == "bridge.md":
        page.meta["search"] = {"boost": 1.6}
    # The list of panels moved from the start page to its own page.
    markdown = markdown.replace("index.md#device-support", "panels.md")
    # The start page is the installation: links to the docs' Installation page
    # lead to its steps (choose the panel and flash; connect to Home
    # Assistant); its address sends
    # on (MOVED).
    markdown = re.sub(r"\]\(installer\.md#(?:install-the-bridge|set-up-the-display)\)", "](index.md#connect)", markdown)
    markdown = re.sub(r"\]\(installer\.md#browser-installer\)", "](index.md#yours)", markdown)
    assert "](installer.md#" not in markdown, path
    markdown = markdown.replace("](installer.md)", "](index.md)")
    if path == "index.md":
        page.meta["template"] = "home.html"
        page.meta["hide"] = ["toc"]
        page.meta.pop("title", None)  # the tab says "HomeTiles", not twice
        page.meta["description"] = "Free firmware for ESP32 touch panels and Home Assistant: try the live demo, flash your panel in the browser, build your dashboard."
        # The template shows the start page's own content; this text is what
        # the search finds and links to: the steps of that page.
        return START_FOUND
    page.meta.setdefault("description", _first_words(markdown))
    return shots.expand(markdown, config["docs_dir"], "../" * path.count("/") + "../")


# Pages with an index of their own (the tile types, the sizes) or nothing to
# jump to.
NO_LINE = ("index.md", "tiles.md", "panels.md", "device-logs.md")


def on_page_content(content, page, config, files):
    """The page's sections as one line of links below its opening paragraphs:
    narrower windows and phones have no list on the right (site.css)."""
    path = page.file.src_uri
    if path in NO_LINE or path in MOVED or path.startswith("releases/"):
        return content
    sections = [s for top in page.toc.items for s in top.children]
    if path == "faq.md":
        # Troubleshooting is read by symptom, one level deeper.
        sections = [s for group in sections for s in group.children]
    opening = re.match(r"\s*<h1.*?</h1>\s*(?:(?:<a id=[^>]*></a>\s*)*<p>.*?</p>\s*)+", content, re.S)
    if len(sections) < 5 or not opening:
        return content
    links = "".join(f'<a href="{s.url}">{s.title}</a>' for s in sections)
    cut = opening.end()
    return content[:cut] + f'\n<nav class="ht-onpage" aria-label="On this page">{links}</nav>' + content[cut:]


def _first_words(markdown):
    """The page's first paragraph as plain text: what a search engine or a
    link preview shows of it."""
    for block in re.split(r"\n\s*\n", markdown):
        block = block.strip()
        if not block or block[0] in "#<:|!-?" or re.match(r"\d+\.", block):
            continue
        text = re.sub(r"\[([^\]]+)\]\([^)]*\)(\{[^}]*\})?", r"\1", block)
        text = re.sub(r"<[^>]+>|[*`]", "", text).replace("\n", " ").replace('"', "'")
        return text if len(text) <= 160 else text[:157].rsplit(" ", 1)[0] + " ..."
    return ""


def _scope(css, scope):
    """Puts every rule of a page's own style sheet under `scope`, so the start
    page's styles never reach the head bar, the menu or the docs pages."""
    # Comments go first: one standing before an @media made that block's head
    # a selector (".ht-home /* ... */ @media ..."), and the browser dropped
    # the whole block - the phone layout of the panel list among them.
    css = re.sub(r"/\*.*?\*/", "", css, flags=re.S)
    out, at = [], 0
    while at < len(css):
        brace = css.find("{", at)
        if brace < 0:
            break
        head = css[at:brace].strip()
        depth, end = 1, brace + 1
        while depth and end < len(css):
            depth += {"{": 1, "}": -1}.get(css[end], 0)
            end += 1
        body = css[brace + 1:end - 1]
        at = end
        if head.startswith("@font-face"):
            continue  # The site loads Inter itself (assets/ht/site.css).
        if head.startswith("@media") or head.startswith("@supports"):
            out.append(head + "{" + _scope(body, scope) + "}")
            continue
        if head.startswith("@"):
            out.append(head + "{" + body + "}")
            continue
        selectors = []
        for selector in head.split(","):
            selector = selector.strip()
            if selector in (":root", "html", "body"):
                selectors.append(scope)
            elif selector == "*":
                selectors.append(scope + "," + scope + " *")
            elif re.match(r"^(html|body)\b", selector):
                selectors.append(scope + selector[4:])
            else:
                selectors.append(scope + " " + selector)
        out.append(",".join(selectors) + "{" + body + "}")
    return "".join(out)


START_FOUND = """# Get started { #device-support }

Free firmware for ESP32 touch panels and Home Assistant, with a live demo.

## Pick your panel { #yours }

Choose your panel by size and model. [Panels](panels.md) lists all of them.

## Flash it { #flash }

Install HomeTiles in Chrome or Edge over USB: first install or update, from the latest release or a local .bin file. No software needed.

## Connect it to Home Assistant { #connect }

Install the HomeTiles Bridge, tap Pair on the panel, add it in Home Assistant and compare the number.

## Add your tiles { #tiles }

[Your first dashboard](first-dashboard.md) shows how.
"""


def _home():
    """The start page from website/start/index.html: its content
    between the head bar and the footer, its script and its styles."""
    with open(os.path.join(START, "index.html"), encoding="utf-8") as source:
        page = source.read()
    with open(os.path.join(START, "style.css"), encoding="utf-8") as source:
        sheet = source.read()
    inline = page[page.index("<style>") + 7:page.index("</style>")]
    top = "<script>topbar('')</script>"
    bottom = "<script>footer()</script>"
    body = page[page.index(top) + len(top):page.index(bottom)]
    script = page[page.index(bottom) + len(bottom):page.rindex("</body>")].strip()
    script = script[len("<script>"):script.rindex("</script>")]
    return {"css": _scope(sheet + "\n" + inline, ".ht-home"), "body": body, "js": script}


def on_page_context(context, page, config, nav):
    path = page.file.src_uri
    if path == "index.md":
        # The start page's content; its pictures come from home/img.
        home = _home()
        context["ht_home_body"] = home["body"].replace('"img/', '"home/img/')
        # Its script stands in the page right after the content: it fills the steps before the first paint. As a file of its
        # own at the page's end it ran one frame late (empty steps for a frame).
        assert "</script" not in home["js"]
        context["ht_home_js"] = home["js"].replace("'img/", "'home/img/").replace('"img/', '"home/img/')
    return context


def on_post_build(config):
    # The start page's scripts and pictures (overrides/home.html reads them
    # from home/).
    target = os.path.join(config["site_dir"], "home")
    os.makedirs(target, exist_ok=True)
    for name in ("devices.js", "picker.js", "site.js"):
        shutil.copyfile(os.path.join(START, name), os.path.join(target, name))
    pictures = os.path.join(target, "img")
    if os.path.isdir(pictures):
        shutil.rmtree(pictures)
    shutil.copytree(os.path.join(START, "img"), pictures)
    # The start page's style (under .ht-home).
    with open(os.path.join(config["site_dir"], "assets", "ht", "home.css"), "w", encoding="utf-8", newline="\n") as out:
        out.write(_home()["css"])
