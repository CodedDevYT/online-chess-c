"""Generates the BMP images the GUI loads (pieces + status bar text).
Run once; the outputs are committed, so the game itself needs only SDL2.
    python3 assets/make_assets.py          (needs Pillow and a font with chess symbols)
"""
import os
from PIL import Image, ImageDraw, ImageFont

HERE = os.path.dirname(os.path.abspath(__file__))
FONTS = ["/System/Library/Fonts/Apple Symbols.ttf", "/Library/Fonts/Arial Unicode.ttf",
         "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"]
TEXT_FONTS = ["/System/Library/Fonts/Helvetica.ttc", "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"]
SQUARE = 80
BAR_BG = (40, 40, 46)


def font(paths, size):
    for p in paths:
        if os.path.exists(p):
            return ImageFont.truetype(p, size)
    raise SystemExit("no usable font found, edit FONTS in make_assets.py")


def pieces():
    f = font(FONTS, 64)
    solid = {"k": "♚", "q": "♛", "r": "♜", "b": "♝", "n": "♞", "p": "♟"}
    for name, glyph in solid.items():
        for color, fill, stroke in (("w", (250, 250, 250), (20, 20, 20)), ("b", (20, 20, 20), (235, 235, 235))):
            img = Image.new("RGBA", (SQUARE, SQUARE), (0, 0, 0, 0))
            ImageDraw.Draw(img).text((SQUARE / 2, SQUARE / 2), glyph, font=f, fill=fill, anchor="mm",
                                     stroke_width=2, stroke_fill=stroke)
            img.save(os.path.join(HERE, f"{color}{name}.bmp"))


def strip(name, text, width, bg=BAR_BG, fg=(235, 235, 235)):
    img = Image.new("RGB", (width, 48), bg)
    ImageDraw.Draw(img).text((16 if width > 200 else width / 2, 24), text, font=font(TEXT_FONTS, 22), fill=fg,
                             anchor="lm" if width > 200 else "mm")
    img.save(os.path.join(HERE, f"{name}.bmp"))


STATUS = {
    "waiting": "Waiting for an opponent...",
    "your_turn": "Your turn",
    "your_turn_check": "Your turn - you are in check!",
    "their_turn": "Opponent's turn",
    "win_checkmate": "Checkmate - you win!",
    "lose_checkmate": "Checkmate - you lose",
    "win_resign": "Opponent resigned - you win!",
    "lose_resign": "You resigned",
    "win_disconnect": "Opponent disconnected - you win",
    "draw": "Stalemate - draw",
    "no_server": "Connection to server lost",
}

if __name__ == "__main__":
    pieces()
    for key, text in STATUS.items():
        strip("status_" + key, text, 500)
    strip("resign", "Resign", 140, bg=(150, 50, 50))
    print("assets written to", HERE)
