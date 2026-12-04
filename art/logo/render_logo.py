"""Generate every Solstice logo file: "SO" on a half yellow, half night tile, next to the "EQ" of Equinox.

Run from anywhere:  python art/logo/render_logo.py
Needs Pillow and fonttools.

The tray state icons (playing, pausing, locked) put a round badge in the lower right corner. Output file names keep
their upstream Sunshine names so no build or code change is needed.
"""
from pathlib import Path

from fontTools.pens.boundsPen import BoundsPen
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen
from fontTools.ttLib import TTFont
from PIL import Image, ImageChops, ImageDraw, ImageFont

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
WEB = ROOT / "src_assets" / "common" / "assets" / "web"
IMG = WEB / "public" / "images"
MACOS = ROOT / "src_assets" / "macos"
BRANDING = ROOT / "branding"
SITE = ROOT / "site" / "assets"
FONT = HERE / "big_shoulders_900.ttf"

YELLOW = (0xFF, 0xC2, 0x2B)
NIGHT = (0x0F, 0x14, 0x40)
PAPER = (238, 240, 250)

S = 1024
LETTER_HEIGHT = 760
LETTERS = (("S", NIGHT, S * 0.26), ("O", YELLOW, S * 0.74))  # letter, colour, centre x

# Tray state badge: a disc in place of the lower right corner, with a thin gap around it.
BADGE_CENTER, BADGE_R, BADGE_GAP = 778, 246, 44
BADGES = {"playing": (126, 224, 168), "pausing": (255, 157, 66), "locked": (163, 171, 201)}
PLAY = [(712, 660), (712, 896), (908, 778)]
PAUSE = [(690, 670, 750, 886), (806, 670, 866, 886)]
LOCK = [(674, 762, 882, 900), (706, 700, 742, 762), (814, 700, 850, 762)]
LOCK_ARCH = (706, 628, 850, 772, 36)  # box, stroke width


def badge_shapes(state):
    """The sign on the badge, as ("polygon", points), ("rect", box) or ("arch", box, stroke width)."""
    if state == "playing":
        return [("polygon", PLAY)]
    if state == "pausing":
        return [("rect", box) for box in PAUSE]
    return [*(("rect", box) for box in LOCK), ("arch", LOCK_ARCH[:4], LOCK_ARCH[4])]


def tile(size, badge=None):
    """The icon as a square image of `size` px."""
    im = Image.new("RGB", (S, S), YELLOW)
    im.paste(NIGHT, (S // 2, 0, S, S))
    font = ImageFont.truetype(str(FONT), 1600)
    for letter, color, cx in LETTERS:
        x0, y0, x1, y1 = font.getbbox(letter)
        mask = Image.new("L", (x1 - x0, y1 - y0), 0)
        ImageDraw.Draw(mask).text((-x0, -y0), letter, font=font, fill=255)
        mask = mask.resize((round(mask.width * LETTER_HEIGHT / mask.height), LETTER_HEIGHT), Image.LANCZOS)
        im.paste(color, (round(cx - mask.width / 2), (S - LETTER_HEIGHT) // 2), mask)
    im = im.convert("RGBA")
    if badge:
        def disc(r):
            return [BADGE_CENTER - r] * 2 + [BADGE_CENTER + r] * 2

        alpha = Image.new("L", im.size, 255)
        ImageDraw.Draw(alpha).ellipse(disc(BADGE_R + BADGE_GAP), fill=0)
        alpha.paste(0, (BADGE_CENTER, BADGE_CENTER, S, S))
        im.putalpha(ImageChops.multiply(im.getchannel("A"), alpha))
        d = ImageDraw.Draw(im)
        d.ellipse(disc(BADGE_R), fill=BADGES[badge])
        for kind, box, *width in badge_shapes(badge):
            if kind == "polygon":
                d.polygon(box, fill=NIGHT)
            elif kind == "rect":
                d.rectangle(box, fill=NIGHT)
            else:
                d.arc(box, 180, 360, fill=NIGHT, width=width[0])
    return im.resize((size, size), Image.LANCZOS)


def svg_body(badge=None):
    """SVG elements of the icon, on a grid of S units."""
    glyphs = TTFont(FONT).getGlyphSet()
    out = [f'<path fill="#{bytes(YELLOW).hex()}" d="M0 0h{S}v{S}H0z"/>',
           f'<path fill="#{bytes(NIGHT).hex()}" d="M{S // 2} 0h{S // 2}v{S}H{S // 2}z"/>']
    for letter, color, cx in LETTERS:
        bounds = BoundsPen(glyphs)
        glyphs[letter].draw(bounds)
        x0, y0, x1, y1 = bounds.bounds
        k = LETTER_HEIGHT / (y1 - y0)
        path = SVGPathPen(glyphs, ntos=lambda v: f"{v:.1f}".removesuffix(".0"))
        glyphs[letter].draw(TransformPen(path, (k, 0, 0, -k, cx - k * (x0 + x1) / 2, S / 2 + k * (y0 + y1) / 2)))
        out.append(f'<path fill="#{bytes(color).hex()}" d="{path.getCommands()}"/>')
    if not badge:
        return out
    c = f'cx="{BADGE_CENTER}" cy="{BADGE_CENTER}"'
    night = f'fill="#{bytes(NIGHT).hex()}"'
    out = [f'<mask id="gap"><path fill="#fff" d="M0 0h{S}v{S}H0z"/><circle {c} r="{BADGE_R + BADGE_GAP}"/>'
           f'<path d="M{BADGE_CENTER} {BADGE_CENTER}H{S}V{S}H{BADGE_CENTER}z"/></mask>',
           '<g mask="url(#gap)">', *out, "</g>", f'<circle {c} r="{BADGE_R}" fill="#{bytes(BADGES[badge]).hex()}"/>']
    for kind, box, *width in badge_shapes(badge):
        if kind == "polygon":
            out.append(f'<path {night} d="M{" ".join(f"{x} {y}" for x, y in box)}z"/>')
            continue
        x0, y0, x1, y1 = box
        if kind == "rect":
            out.append(f'<path {night} d="M{x0} {y0}H{x1}V{y1}H{x0}z"/>')
        else:
            w, r, y = width[0], (x1 - x0) // 2, (y0 + y1) // 2
            out.append(f'<path {night} d="M{x0} {y}A{r} {r} 0 0 1 {x1} {y}H{x1 - w}A{r - w} {r - w} 0 0 0 {x0 + w} {y}z"/>')
    return out


def write_svg(path, badge=None):
    """Write the icon as an SVG file."""
    lines = [f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 {S} {S}">',
             "  <!-- Generated by art/logo/render_logo.py. -->", *("  " + line for line in svg_body(badge)), "</svg>", ""]
    path.write_text("\n".join(lines), encoding="utf-8", newline="\n")


def write_vue(path):
    """Write the icon as the component that the menu of the web UI shows."""
    lines = ["<!-- Generated by art/logo/render_logo.py. -->", "<template>",
             f'  <svg viewBox="0 0 {S} {S}" aria-hidden="true">', *("    " + line for line in svg_body()), "  </svg>",
             "</template>", ""]
    path.write_text("\n".join(lines), encoding="utf-8", newline="\n")


def save_ico(path, sizes, badge=None):
    """Write an .ico with one image for each size."""
    images = [tile(size, badge) for size in sizes]
    images[-1].save(path, sizes=[(size, size) for size in sizes], append_images=images[:-1])


def wordmark(text_color, width=848, height=208):
    """The icon and "Solstice" on a transparent background."""
    out = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    out.paste(tile(176), (8, 16))
    font = ImageFont.truetype(str(FONT), 160)
    ImageDraw.Draw(out).text((8 + 176 + 36, height / 2 + font.getbbox("S", anchor="ls")[1] / -2),
                             "Solstice", font=font, fill=text_color, anchor="ls")
    return out


def poster(width=720, height=1080):
    """Store poster art: the icon over the name."""
    out = Image.new("RGB", (width, height), PAPER)
    out.paste(tile(width).convert("RGB"), (0, 0))
    font = ImageFont.truetype(str(FONT), 200)
    ImageDraw.Draw(out).text((width / 2, (width + height) / 2), "Solstice", font=font, fill=NIGHT, anchor="mm")
    return out


ICO_SIZES = [16, 24, 32, 48, 64, 128, 256]
TRAY_ICO_SIZES = [16, 20, 24, 28, 32, 36, 40, 44, 48, 52, 56, 60, 64, 80, 96, 112, 128, 144, 160, 176, 192,
                  208, 224, 240, 256]

if __name__ == "__main__":
    for path in (HERE / "solstice.svg", ROOT / "sunshine.svg", MACOS / "sunshine-icon.svg", SITE / "logo.svg"):
        write_svg(path)
    write_vue(WEB / "Mark.vue")
    tile(256).save(ROOT / "sunshine.png")
    for path in (ROOT / "sunshine.ico", IMG / "sunshine.ico"):
        save_ico(path, ICO_SIZES)
    for size in (16, 45):
        tile(size).save(IMG / f"logo-sunshine-{size}.png")

    for state in BADGES:
        write_svg(IMG / f"sunshine-{state}.svg", state)
        tile(256, state).save(IMG / f"sunshine-{state}.png")
        for size in (16, 45):
            tile(size, state).save(IMG / f"sunshine-{state}-{size}.png")
        save_ico(IMG / f"sunshine-{state}.ico", TRAY_ICO_SIZES, state)

    tile(1024).save(MACOS / "build" / "sunshine.icns")
    tile(256).save(ROOT / "gh-pages-template" / "assets" / "img" / "navbar-avatar.png")
    tile(1080).save(BRANDING / "ms-store" / "box-art.png")
    poster().save(BRANDING / "ms-store" / "poster-art.png")
    for path in (BRANDING / "solstice_logo_dark.png", SITE / "solstice_logo_dark.png"):
        wordmark(PAPER).save(path)
    wordmark(NIGHT).save(BRANDING / "solstice_logo_light.png")
