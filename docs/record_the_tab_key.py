"""Usage: python3 docs/record_the_tab_key.py folder-of-the-tools output.gif [output.mp4]

Records the Tab key in a real fish on a pseudo terminal, for the README. It needs fish, ffmpeg, pyte and Pillow.
Only the pace of the keys is made: everything on the screen comes from the shell and the tools.
"""

import fcntl
import os
import pty
import select
import struct
import subprocess
import sys
import tempfile
import termios
import time

import pyte
from PIL import Image, ImageDraw, ImageFont

COLUMNS, ROWS = 98, 19
# fish fills a half of the terminal with its list, so the picture does not need the rows below.
ROWS_IN_THE_PICTURE = 11
FRAMES_IN_A_SECOND = 12
FOLDER = "/usr/share/fonts/truetype/jetbrains-mono/JetBrainsMono-"
SIZE = 17
PLAIN, BOLD = (ImageFont.truetype(f"{FOLDER}{each}.ttf", SIZE) for each in ("Regular", "Bold"))
WIDTH = round(PLAIN.getlength("M"))
HEIGHT = 24
EDGE = 18
FOOT = 46
BACK, TEXT, DIM, KEY = "#14181f", "#d8dee9", "#8b95a5", "#ffcb6b"
COLOURS = {"default": TEXT, "black": "#3b4252", "red": "#ff7b88", "green": "#a6da95", "brown": "#eed49f",
           "blue": "#8aadf4", "magenta": "#d7a6f5", "cyan": "#7fdbca", "white": "#e5e9f0"}

TAB, ENTER = "\t", "\r"
# What is typed, how long it stays, and what stands below.
SCENE = [
    ("TYPED_PIPE=cbor ls src | where ", 0.4, "Typed records leave ls. What can stand behind where?"),
    (TAB, 2.4, "Every field of a file, with its type"),
    ("si", 0.3, "Every field of a file, with its type"),
    (TAB, 0.6, "Every field of a file, with its type"),
    (TAB, 2.0, "Only comparisons that a number has"),
    ("GT 30000 | show name si", 0.3, "The next tool knows the same fields"),
    (TAB, 0.8, "The next tool knows the same fields"),
    (ENTER, 2.2, "The next tool knows the same fields"),
    ("clear" + ENTER, 0.3, ""),
    ("TYPED_PIPE=cbor ps | where state EQ ", 0.4, "ps gives other records, so other words are legal"),
    (TAB, 2.2, "Every state that a process can have"),
    ("sl", 0.3, "Every state that a process can have"),
    (TAB, 0.6, "Every state that a process can have"),
    ("| sort -r resid", 0.3, "sort offers only fields that have an order"),
    (TAB, 1.6, "sort offers only fields that have an order"),
    (" | head -n 3 | show id resident", 0.4, "Nothing on the line runs before Enter"),
    (ENTER, 3.0, "Nothing on the line runs before Enter"),
]


def colour_of(name):
    return COLOURS.get(name.removeprefix("bright"), f"#{name}" if len(name) == 6 else TEXT)


def picture_of(screen, caption, is_a_tab):
    image = Image.new("RGB", (COLUMNS * WIDTH + 2 * EDGE, ROWS_IN_THE_PICTURE * HEIGHT + 2 * EDGE + FOOT), BACK)
    draw = ImageDraw.Draw(image)
    for row in range(ROWS_IN_THE_PICTURE):
        for column in range(COLUMNS):
            cell = screen.buffer[row][column]
            front, back = colour_of(cell.fg), BACK if cell.bg == "default" else colour_of(cell.bg)
            if cell.reverse or (not screen.cursor.hidden and (row, column) == (screen.cursor.y, screen.cursor.x)):
                front, back = back, front
            x, y = EDGE + column * WIDTH, EDGE + row * HEIGHT
            if back != BACK:
                draw.rectangle((x, y, x + WIDTH - 1, y + HEIGHT - 1), fill=back)
            if cell.data.strip():
                draw.text((x, y), cell.data, font=BOLD if cell.bold else PLAIN, fill=front)
    top = ROWS_IN_THE_PICTURE * HEIGHT + 2 * EDGE
    draw.line((0, top, image.width, top), fill="#2b323d")
    if is_a_tab:
        draw.rounded_rectangle((EDGE, top + 9, EDGE + 54, top + 37), 6, fill=KEY)
        draw.text((EDGE + 27, top + 23), "Tab", font=BOLD, fill=BACK, anchor="mm")
    draw.text((EDGE + 70, top + 23), caption, font=PLAIN, fill=TEXT if is_a_tab else DIM, anchor="lm")
    return image


def record(tools, home, pictures):
    os.makedirs(os.path.join(home, "fish"))
    with open(os.path.join(home, "fish", "config.fish"), "w") as file:
        file.write("typed-userland completion fish | source\nfunction fish_greeting; end\n"
                   "set -g fish_autosuggestion_enabled 0\n"
                   "function fish_prompt; set_color green; echo -n '> '; set_color normal; end\n")
    child, terminal = pty.fork()
    if child == 0:
        os.execvpe("fish", ["fish", "-i"], {
            "HOME": home, "XDG_CONFIG_HOME": home, "XDG_DATA_HOME": home, "LANG": "C.UTF-8",
            "PATH": f"{tools}:/usr/bin:/bin", "TERM": "xterm-256color"})
    fcntl.ioctl(terminal, termios.TIOCSWINSZ, struct.pack("HHHH", ROWS, COLUMNS, 0, 0))
    screen = pyte.Screen(COLUMNS, ROWS)
    stream = pyte.ByteStream(screen)

    def read_for(seconds):
        end = time.monotonic() + seconds
        while (left := end - time.monotonic()) > 0:
            if select.select([terminal], [], [], left)[0]:
                stream.feed(os.read(terminal, 65536))

    def show(seconds, caption, is_a_tab):
        image = picture_of(screen, caption, is_a_tab)
        for _ in range(max(1, round(seconds * FRAMES_IN_A_SECOND))):
            image.save(os.path.join(pictures, f"{len(os.listdir(pictures)):05}.png"))

    read_for(3)
    for keys, stay, caption in SCENE:
        is_a_tab = keys == TAB
        if keys.startswith("clear"):
            os.write(terminal, b"\x0c")
            read_for(0.4)
            show(stay, caption, False)
            continue
        for key in keys:
            os.write(terminal, key.encode())
            read_for(0.8 if key in (TAB, ENTER) else 0.12)
            show(1 / FRAMES_IN_A_SECOND, caption, is_a_tab)
        show(stay, caption, is_a_tab)
    os.close(terminal)


def main():
    tools = os.path.abspath(sys.argv[1])
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as work:
        pictures = os.path.join(work, "pictures")
        os.mkdir(pictures)
        record(tools, os.path.join(work, "home"), pictures)
        given = ["ffmpeg", "-y", "-loglevel", "error", "-framerate", str(FRAMES_IN_A_SECOND), "-i", f"{pictures}/%05d.png"]
        subprocess.run([*given, "-vf", "split[a][b];[a]palettegen=max_colors=48:stats_mode=full[p];[b][p]paletteuse=dither=none",
                        sys.argv[2]], check=True)
        if len(sys.argv) > 3:
            subprocess.run([*given, "-r", "24", "-vf", "pad=ceil(iw/2)*2:ceil(ih/2)*2", "-pix_fmt", "yuv420p", "-crf", "18",
                            "-movflags", "+faststart", sys.argv[3]], check=True)


main()
