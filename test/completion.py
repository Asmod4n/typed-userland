"""Usage: python3 test/completion.py folder-of-the-tools folder-with-files

Runs every pipeline that the Tab key offers behind ls, ps and df: a tool that refuses one is a fault. Then it presses
Tab in zsh and fish on a pseudo terminal, where they are installed.
"""

import concurrent.futures
import fcntl
import os
import pty
import re
import select
import shlex
import shutil
import struct
import subprocess
import sys
import tempfile
import termios
import time

BIN = os.path.abspath(sys.argv[1])
FILES = os.path.abspath(sys.argv[2])
PROGRAM = f"{BIN}/typed-userland"
PLAIN = {name: value for name, value in os.environ.items() if not name.startswith("TYPED_")}
TYPED = {**PLAIN, "TYPED_PIPE": "cbor", "TYPED_TERM": "edn"}
LINKS = " ".join(os.listdir(BIN))
SAMPLES = {"number": "5", "text": "a", "time": "2026-01-01", "true or false": "true"}
faults = 0


def says(name, is_right, more=""):
    global faults
    print(f"ok    {name}" if is_right else f"FAULT {name}\n{more}")
    faults += not is_right


def offered(line):
    ran = subprocess.run([PROGRAM, "complete", "zsh"], input=f"{LINKS}\n{line}".encode(), capture_output=True, env=PLAIN)
    return [each.split("\t", 1) for each in ran.stdout.decode().splitlines()]


def pipelines_behind(source):
    """Each tool with its words, where every word but a free value was offered."""

    def next_words(*words):
        return offered(f"TYPED_PIPE=cbor {source} | {shlex.join(words)} ")

    for start in (["sort"], ["sort", "-r"], ["cut"], ["show"], ["values"], ["uniq"]):
        yield from (start + [word] for word, _ in next_words(*start) if word != "-r")
    conditions = (["where"], ["where", "NOT"], ["tuql", "WHERE"], ["tuql", "SELECT", "ALL", "WHERE"])
    for start in conditions + (["where", "name", "EQ", "x", "OR"],):
        for field, description in next_words(*start):
            # Behind OR, a comparison with no field is offered as well.
            if field.isupper():
                if field != "NOT" and field not in ("IS", "BETWEEN"):
                    yield start + [field, "x"]
                continue
            for comparison, _ in next_words(*start, field):
                words = start + [field, comparison]
                if comparison == "IS":
                    yield from (words + ["NULL"], words + ["NOT", "NULL"])
                    continue
                values = [value for value, _ in next_words(*words)] or [SAMPLES[description.split(",")[0]]]
                for value in values:
                    yield words + ([value, "AND", value] if comparison == "BETWEEN" else [value])
    for start in (["tuql", "SELECT"], ["tuql", "ORDER", "BY"]):
        for field, _ in next_words(*start):
            yield start + [field]
            if field != "ALL":
                more = [word for word, _ in next_words(*start, field)]
                yield from (start + [field, second] for second in [word for word in more if word.islower()][-2:])
                yield from (start + [field, second] for second in more if second in ("ASC", "DESC"))
                yield from (start + [field, "DESC", second] for second in more[-1:] if "DESC" in more and second.islower())


def check_what_is_legal():
    jobs = []
    for source in ("ls", "ps", "df"):
        argument = [FILES] if source == "ls" else []
        records = subprocess.run([f"{BIN}/{source}", *argument], stdout=subprocess.PIPE, env=TYPED, check=True).stdout
        jobs += [(records, source, words) for words in pipelines_behind(source)]

    def refusal(job):
        records, source, words = job
        ran = subprocess.run([f"{BIN}/{words[0]}", *words[1:]], input=records, capture_output=True, env=TYPED)
        # A field that can be absent is not in the records of every system.
        is_right = ran.returncode == 0 or b"no record has the field" in ran.stderr
        return "" if is_right else f"{source} | {shlex.join(words)}: {ran.stderr!r}"

    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as workers:
        refused = [each for each in workers.map(refusal, jobs) if each]
    says("tab: each tool takes all that is offered", len(jobs) > 1000 and not refused, "\n".join(refused[:9]))


def press(shell, home, settings, lines):
    """What the last screen line holds, for each line that is typed."""
    folder = os.path.join(home, "fish")
    os.makedirs(folder, exist_ok=True)
    with open(os.path.join(home, ".zshrc") if shell == "zsh" else os.path.join(folder, "config.fish"), "w") as file:
        file.write(settings)
    child, terminal = pty.fork()
    if child == 0:
        os.chdir(os.path.join(home, "work"))
        variables = {"HOME": home, "ZDOTDIR": home, "XDG_CONFIG_HOME": home, "XDG_DATA_HOME": home, "LANG": "C.UTF-8",
                     "PATH": f"{BIN}:/usr/bin:/bin", "TERM": "xterm"}
        os.execvpe(shell, [shell, "-i"], variables)
    fcntl.ioctl(terminal, termios.TIOCSWINSZ, struct.pack("HHHH", 50, 200, 0, 0))

    def read_until(wanted, seconds):
        held = ""
        end = time.monotonic() + seconds
        while time.monotonic() < end and not wanted(held):
            if select.select([terminal], [], [], 0.05)[0]:
                try:
                    held += os.read(terminal, 65536).decode(errors="replace")
                except OSError:
                    break
        return re.sub(r"\x1b\[[0-9;?>=]*[A-Za-z]|\r", "", held)

    read_until(lambda held: "READY" in held, 20)
    for line, wanted in lines:
        os.write(terminal, f"{line}\t".encode())
        found = read_until(lambda held: wanted in re.sub(r"\x1b\[[0-9;?>=]*[A-Za-z]|\r", "", held), 5)
        says(f"tab in {shell}: {line}", wanted in found, repr(found))
        # Control U comes in the row of the keys. Control C is a signal, and can come before the shell is done.
        os.write(terminal, b"\x15")
        read_until(lambda held: False, 0.2)
    os.close(terminal)


def check_the_shells():
    lines = [
        ("TYPED_PIPE=cbor ls | where hid", "where hidden"),
        ("TYPED_PIPE=cbor ps | sort execu", "sort executable"),
        ("TYPED_PIPE=cbor ps | where state EQ wait", r"waiting\ for\ a\ device"),
        ("typed-userland df | typed-userland where inodes_av", "inodes_available"),
        ("echo $(TYPED_PIPE=cbor df | sort targ", "sort target"),
        # Everywhere else the shell does what it did before.
        ("cat only_a_f", "cat only_a_file"),
        ("sort only_a_f", "sort only_a_file"),
        ("sort --rev", "sort --reverse"),
        ("TYPED_PIPE=cbor ls only_a_f", "ls only_a_file"),
    ]
    # Twice, as a shell does that reads its settings again. The alias is the one of most distributions.
    settings = {
        "zsh": "autoload -U compinit; compinit -u\nalias ls='ls --color=auto'\nalias where='typed-userland where'\n"
        + 'eval "$(typed-userland completion zsh)"\n' * 2 + "PS1='READY '\n",
        "fish": "typed-userland completion fish | source\n" * 2
        + "function fish_prompt; echo 'READY '; end\nfunction fish_greeting; end\n",
    }
    for shell, text in settings.items():
        if shutil.which(shell) is None:
            print(f"      {shell} is not here, so nobody pressed Tab in it")
            continue
        with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as home:
            os.mkdir(os.path.join(home, "work"))
            open(os.path.join(home, "work", "only_a_file"), "w").close()
            press(shell, home, text, lines)


check_what_is_legal()
check_the_shells()
sys.exit(faults != 0)
