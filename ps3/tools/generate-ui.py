"""Generate the GameOS translation table and optionally rebuild the bitmap font."""

import argparse
import configparser
import json
from pathlib import Path
import re
import unicodedata


ROOT = Path(__file__).resolve().parents[1]
REGIONS = {
    "ja": "JAPANESE", "en-US": "ENGLISH_US", "fr": "FRENCH", "es": "SPANISH",
    "de": "GERMAN", "it": "ITALIAN", "nl": "DUTCH", "pt-PT": "PORTUGUESE_PT",
    "ru": "RUSSIAN", "ko": "KOREAN", "zh-Hant": "CHINESE_T", "zh-Hans": "CHINESE_S",
    "fi": "FINNISH", "sv": "SWEDISH", "da": "DANISH", "nb": "NORWEGIAN",
    "pl": "POLISH", "pt-BR": "PORTUGUESE_BR", "en-GB": "ENGLISH_GB", "tr": "TURKISH",
}
# Indices of the regional faces in NotoSansCJK-Regular.ttc.
FONT_FACES = {"ja": 0, "ko": 1, "zh-Hans": 2, "zh-Hant": 3}
FONT_SIZES = (10, 12, 15, 28)


def catalog():
    ini = configparser.ConfigParser(interpolation=None)
    ini.read(ROOT / "translations.ini", encoding="utf-8")
    if ini.sections() != list(REGIONS):
        raise ValueError("Language sections must match the PS3 system language IDs")
    keys = set(ini["en-US"])
    for name in ini.sections():
        current = set(ini[name])
        if (name != "en-GB" and current != keys) or current - keys:
            raise ValueError(f"{name}: missing {keys - current}, unexpected {current - keys}")
        for text in ini[name].values():
            if not text or unicodedata.normalize("NFC", text) != text or any(ord(c) < 32 for c in text):
                raise ValueError(f"{name}: invalid translation {text!r}")
    return {tag: dict(ini["en-US"]) | dict(ini[tag]) for tag in REGIONS}


def write_table(output, translations):
    lines = [
        "/* Generated from translations.ini. */",
        "#ifndef IPERF_PS3_UI_MESSAGES_H",
        "#define IPERF_PS3_UI_MESSAGES_H",
        "enum ui_message {",
    ]
    lines += [f"    UI_{key.upper()}," for key in translations["en-US"]]
    lines += ["    UI_MESSAGE_COUNT", "};", "enum ui_language {"]
    lines += [f"    UI_LANG_{suffix} = {i}," for i, suffix in enumerate(REGIONS.values())]
    lines += ["    UI_LANGUAGE_COUNT", "};", "#ifdef UI_DEFINE_MESSAGES",
              "static const char *const ui_messages[UI_LANGUAGE_COUNT][UI_MESSAGE_COUNT] = {"]
    for tag, suffix in REGIONS.items():
        lines.append(f"    [UI_LANG_{suffix}] = {{")
        for key, value in translations[tag].items():
            lines.append(f"        [UI_{key.upper()}] = {json.dumps(value, ensure_ascii=False)},")
        lines.append("    },")
    lines.extend(["};", "#endif", "#endif", ""])
    output.write_text("\n".join(lines), encoding="utf-8", newline="\n")


def font_characters(translations, size):
    ascii_chars = set(range(32, 127))
    if size == 28:
        return {(0, cp) for cp in map(ord, "iperf3?")}
    glyphs = {(0, cp) for cp in ascii_chars | {0x00b7, 0x2014, 0x2026}}
    for tag, messages in translations.items():
        for value in messages.values():
            for char in value:
                cp = ord(char)
                face = FONT_FACES[tag] if cp >= 0x3000 and tag in FONT_FACES else 0
                glyphs.add((face, cp))
    return glyphs


def write_font(ttc, latin, output, translations):
    from PIL import Image, ImageDraw, ImageFont

    lines = ["/* Generated from DejaVu Sans and Noto Sans CJK Regular. See pkgfiles/USRDIR. */"]
    for size in FONT_SIZES:
        faces = [ImageFont.truetype(str(ttc), size, index=i) for i in range(4)]
        common = ImageFont.truetype(str(latin), size)
        pixels = bytearray()
        lines.append(f"static const struct ui_glyph glyphs_{size}[] = {{")
        for face, cp in sorted(font_characters(translations, size)):
            font = faces[face] if cp >= 0x3000 else common
            char = chr(cp)
            if char != " " and bytes(font.getmask(char)) == bytes(font.getmask(chr(0x10ffff))):
                raise ValueError(f"{font.getname()[0]} lacks U+{cp:04X}")
            left, top, right, bottom = font.getbbox(char, anchor="ls")
            width, height = right - left, bottom - top
            raster = Image.new("L", (width, height))
            if width and height:
                ImageDraw.Draw(raster).text((-left, -top), char, fill=255, font=font, anchor="ls")
            coverage = [(alpha + 42) // 85 for alpha in raster.tobytes()]
            offset = len(pixels)
            for i in range(0, len(coverage), 4):
                pixels.append(sum(value << (2 * j) for j, value in enumerate(coverage[i:i+4])))
            advance = round(font.getlength(char))
            key = face << 21 | cp
            lines.append(f"    {{0x{key:x}, {offset}, {left}, {top}, {width}, {height}, {advance}}},")
        lines.extend(["};", f"static const unsigned char pixels_{size}[] ="])
        for i in range(0, len(pixels), 24):
            row = "".join(f"\\x{n:02x}" for n in pixels[i:i+24])
            lines.append(f'    "{row}"')
        lines[-1] += ";"
    lines.append("")
    output.write_text("\n".join(lines), encoding="utf-8", newline="\n")


def validate_font(path, translations):
    data = path.read_text(encoding="utf-8")
    for size in FONT_SIZES:
        rows = data.split(f"glyphs_{size}[] = {{", 1)[1].split("};", 1)[0]
        present = {int(key, 16) for key in re.findall(r"\{0x([0-9a-f]+),", rows)}
        needed = {face << 21 | cp for face, cp in font_characters(translations, size)}
        if not needed <= present:
            missing = ", ".join(f"U+{key & 0x1fffff:04X} (face {key >> 21})"
                                for key in sorted(needed - present))
            raise ValueError(f"Regenerate the {size}px font: missing {missing}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--table", type=Path)
    parser.add_argument("--font", type=Path, help="path to NotoSansCJK-Regular.ttc")
    parser.add_argument("--latin", type=Path, help="path to DejaVuSans.ttf")
    args = parser.parse_args()
    translations = catalog()
    glyphs = ROOT / "assets/glyphs.inc"
    if args.font and args.latin:
        write_font(args.font, args.latin, glyphs, translations)
    elif args.font or args.latin:
        parser.error("generating the bitmap font requires both --font and --latin")
    validate_font(glyphs, translations)
    if args.table:
        write_table(args.table, translations)


if __name__ == "__main__":
    main()
