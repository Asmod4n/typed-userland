"""The old command and the typed one give the same facts. sys.argv[1] is the folder with the tools.

Each comparison runs the program of the system and the typed tool on the same things, and compares every record with every
field that the old program can say. What changes while the two run is read before and after: a value fits if it is one of the
two, or a number between them. Nothing here says what a tool should give; only the old program does."""
import math
import os
import re
import shutil
import socket
import sqlite3
import subprocess
import sys
import tempfile
import time

tools = os.path.abspath(sys.argv[1])
work = tempfile.mkdtemp(prefix="same ")
plain = dict(os.environ, LC_ALL="C.UTF-8", TZ="UTC", GIT_CONFIG_NOSYSTEM="1", GIT_CONFIG_GLOBAL="/dev/null", TYPED_PIPE="",
             PATH="/usr/sbin:/usr/bin:/sbin:/bin")
typed = dict(plain, TYPED_PIPE="cbor")
counted = {"ok": 0, "values": 0}
faults = []


# ---- What the two sides say

def old(*command, **more):
    """The bytes of the program of the system. Its exit code is no matter here: `find` gives 1 for one closed folder."""
    more.setdefault("env", plain)
    return subprocess.run(command, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, timeout=120, **more).stdout


def rows(text, width, end=b"\0"):
    """The output as records of `width` values, each with `end` behind it."""
    values = text.split(end)[:-1]
    assert len(values) % width == 0, f"{len(values)} values are no records of {width}"
    return [tuple(values[at:at + width]) for at in range(0, len(values), width)]


class reader:
    """EDN as the tools write it. A byte string and a text are bytes here, because the old program knows no difference."""
    escapes = {"n": "\n", "t": "\t", "r": "\r", "b": "\b", "f": "\f"}
    number = re.compile(r"-?(?:Infinity|\d+(?:\.\d+)?(?:[eE][-+]?\d+)?)|NaN")
    word = re.compile(r"[A-Za-z_]+")

    def __init__(self, text):
        self.text, self.at = text, 0

    def blank(self):
        while self.at < len(self.text) and self.text[self.at] in " \n,":
            self.at += 1

    def quoted(self):
        quote, made = self.text[self.at], bytearray()
        self.at += 1
        while (one := self.text[self.at]) != quote:
            self.at += 1
            if one != "\\":
                made += one.encode()
                continue
            one = self.text[self.at]
            self.at += 1
            if one == "u" and self.text[self.at] == "{":
                end = self.text.index("}", self.at)
                made += chr(int(self.text[self.at + 1:end], 16)).encode()
                self.at = end + 1
            elif one == "u":
                made += chr(int(self.text[self.at:self.at + 4], 16)).encode()
                self.at += 4
            else:
                made += self.escapes.get(one, one).encode()
        self.at += 1
        return bytes(made)

    def item(self):
        self.blank()
        one = self.text[self.at]
        if one in "'\"":
            return self.quoted()
        if one in "[{":
            self.at += 1
            made = [] if one == "[" else {}
            while True:
                self.blank()
                if self.text[self.at] in "]}":
                    self.at += 1
                    return made
                held = self.item()
                if one == "[":
                    made.append(held)
                    continue
                self.blank()
                assert self.text[self.at] == ":"
                self.at += 1
                made[held.decode() if isinstance(held, bytes) else held] = self.item()
        if found := self.number.match(self.text, self.at):
            self.at = found.end()
            held = found.group()
            if self.text[self.at:self.at + 1] == "(":
                self.at += 1
                made = self.item()
                self.blank()
                self.at += 1
                return made[1] * 10**9 + made.get(-9, 0) if int(held) == 1001 else made
            return int(held) if held.lstrip("-").isdigit() else float(held)
        held = self.word.match(self.text, self.at).group()
        self.at += len(held)
        if self.text[self.at:self.at + 1] in ("'", '"'):
            inside = self.quoted()
            if held == "h":
                return bytes.fromhex(inside.decode())
            if held == "dt":
                return int(time.mktime(time.strptime(inside.decode(), "%Y-%m-%dT%H:%M:%SZ")))
            return inside
        return {"true": True, "false": False, "null": None, "undefined": None}[held]

    def all(self):
        made = []
        while self.blank() or self.at < len(self.text):
            held = self.item()
            if held is not None:
                made.append(held)
        return made


os.environ["TZ"] = "UTC"
time.tzset()


def new(*pipeline, form="cbor", give=None, **more):
    """The records of a pipeline of typed tools, and the faults that it wrote. Each tool is a list of words."""
    here = dict(typed, TYPED_PIPE=form)
    data, told = give, b""
    for command in (*pipeline, ["show", "--raw"]):
        name = command[0] if "/" in command[0] else f"{tools}/{command[0]}"
        done = subprocess.run([name, *command[1:]], input=data, capture_output=True, env=here, timeout=120, **more)
        data = done.stdout
        told += done.stderr
    new.told = told
    # Where a tool gives the text of the original, there are no records.
    try:
        return [each for each in reader(data.decode()).all() if isinstance(each, dict)]
    except (AssertionError, IndexError, KeyError, AttributeError, ValueError):
        return []


# ---- The comparison

def text_of(rows_of_one, limit=3):
    return "".join(f"      {row!r}\n"[:400] for row in list(rows_of_one)[:limit])


def same(name, expected, got, in_order=False):
    """Both are lists of tuples. Without an order, each record has to come as often as on the other side."""
    expected, got = list(expected), list(got)
    if not in_order:
        expected, got = sorted(expected, key=repr), sorted(got, key=repr)
    counted["values"] += sum(len(row) if isinstance(row, tuple) else 1 for row in expected)
    if expected == got:
        counted["ok"] += 1
        print(f"ok    {name}: {len(expected)}")
        return
    faults.append(name)
    texts_of_old, texts_of_new = set(map(repr, expected)), set(map(repr, got))
    only_old = [row for row in expected if repr(row) not in texts_of_new]
    only_new = [row for row in got if repr(row) not in texts_of_old]
    print(f"FAULT {name}: {len(expected)} of the old command, {len(got)} of the typed one\n   only the old one:\n{text_of(only_old)}"
          f"   only the typed one:\n{text_of(only_new)}", end="")


def fits(before, now, after):
    if now in (before, after):
        return True
    numbers = all(isinstance(each, (int, float)) and not isinstance(each, bool) for each in (before, now, after))
    return numbers and min(before, after) <= now <= max(before, after)


def steady(name, read_old, read_new, tries=12):
    """For what changes by itself: {key: tuple of values}. A key that is there before and after has to be there between them.
    What fits in one round is right, so a fault is what never fits."""
    never = None
    for left in reversed(range(tries)):
        before, now, after = read_old(), read_new(), read_old()
        wrong = []
        for key in sorted(before.keys() | now.keys() | after.keys(), key=repr):
            if key not in now:
                if key in before and key in after:
                    wrong.append((key, "is not there", before[key]))
            elif key not in before and key not in after:
                wrong.append((key, "is there only in the typed one", now[key]))
            elif key in before and key in after and not (
                    len(before[key]) == len(now[key]) and all(map(fits, before[key], now[key], after[key]))):
                wrong += [((key, at), each) for at, each in enumerate(zip(before[key], now[key], after[key])) if not fits(*each)]
        never = {each[0] for each in wrong} & ({each[0] for each in wrong} if never is None else never)
        wrong = [each for each in wrong if each[0] in never]
        if not wrong and now:
            counted["ok"] += 1
            counted["values"] += sum(map(len, now.values()))
            print(f"ok    {name}: {len(now)}")
            return
        if left:
            time.sleep(0.05)
    faults.append(name)
    print(f"FAULT {name}: (old, typed, old) of {len(wrong)} records\n{text_of(wrong, 9)}", end="")


def left_out(name, why):
    print(f"left out: {name}: {why}")


def there(*programs):
    missing = [each for each in programs if not shutil.which(each, path=plain["PATH"])]
    for each in missing:
        left_out(each, "this system does not have it")
    return not missing


def pick(records, *fields):
    return [tuple(record.get(field) for field in fields) for record in records]


# ---- Files of every kind, with names that broke the old tools

names = [b"a", b" ", b"two  words", b"-rf", b"--help", b"new\nline", b"tab\t", b"*", b"$HOME", b"`id`", b"'", b'"', b"\\", b"\\n",
         b".hidden", b"..two", b"\xff\xfe", b"caf\xc3\xa9", b"cafe\xcc\x81", b"\x01\x1b[31m", b"LIMIT", b"size", b"5", b",x", b"{}", b"#",
         b"~", b"end.", b"a.b.c", b"x" * 255, b"\xe2\x80\xae", b"]", b"55799("]
many = os.path.join(work, "many").encode()
os.mkdir(many)
for at, name in enumerate(names):
    with open(os.path.join(many, name), "wb") as file:
        file.write(b"word and\nline \0 %d\n" % at * (at * 37 % 11))
    os.chmod(os.path.join(many, name), at * 97 % 0o7777)
    os.utime(os.path.join(many, name), ns=(at * 10**17 + at, (at - 9) * 10**17 + 999999999 - at))
for name in (b"folder", b"folder/below", b"folder/b\nlow", b"empty"):
    os.mkdir(os.path.join(many, name))
os.symlink(b"../nowhere\n", os.path.join(many, b"to nowhere"))
os.symlink(b"folder", os.path.join(many, b"to a folder"))
os.symlink(b"loop", os.path.join(many, b"loop"))
os.link(os.path.join(many, b"a"), os.path.join(many, b"folder/second name"))
os.mkfifo(os.path.join(many, b"pipe"))
bound = socket.socket(socket.AF_UNIX)
here = os.getcwd()
os.chdir(many)
bound.bind("socket")
os.chdir(here)
with open(os.path.join(many, b"with a hole"), "wb") as file:
    file.truncate(5 * 10**10)
try:
    os.chown(os.path.join(many, b"5"), 54321, 54322)
except PermissionError:
    pass

kinds = {b"regular file": b"file", b"regular empty file": b"file", b"directory": b"folder", b"symbolic link": b"link", b"fifo": b"pipe",
         b"socket": b"socket", b"character special file": b"character", b"block special file": b"block"}


def nanoseconds(text):
    """`%.9Y` of stat rounds down, also before 1970: -0.5 is there `-0.500000000`, and a time that is not known is 0 or `-`."""
    sign = -1 if text.startswith(b"-") else 1
    whole, _, part = text.lstrip(b"-").partition(b".")
    return sign * (int(whole) * 10**9 + int(part or 0))


def files_by_stat(paths, folder=None):
    form = "%n\\0%F\\0%a\\0%U\\0%G\\0%u\\0%g\\0%s\\0%b\\0%B\\0%h\\0%i\\0%d\\0%.9Y\\0%.9Z\\0"
    made = []
    for at in range(0, len(paths), 500):
        for (path, kind, mode, user, group, uid, gid, size, blocks, block, links, inode, device, modified, changed) in rows(
                old("stat", "--printf", form, "--", *paths[at:at + 500], cwd=folder), 15):
            made.append((path, kinds[kind], int(mode, 8), None if user == b"UNKNOWN" else user, None if group == b"UNKNOWN" else group,
                         int(uid), int(gid), int(size), int(blocks) * int(block), int(links), int(inode), int(device),
                         nanoseconds(modified), nanoseconds(changed)))
    return made


of_a_file = ("path", "type", "permissions", "user", "group", "user_id", "group_id", "size", "allocated", "links", "inode", "device",
             "modified", "changed")


def below(folder, name):
    return (b"" if folder == b"." else folder.rstrip(b"/") + b"/") + name


for folder in (many, b"/etc", b"/usr/bin", b"/dev", b"/"):
    inside = old("ls", "-A", "--zero", "--", folder).split(b"\0")[:-1]
    got = new(["ls", folder])
    same(f"ls {folder[:20]!r}: the names, as ls -A", [(each,) for each in inside], pick(got, "name"))
    if folder in (many, b"/etc", b"/usr/bin"):
        same(f"ls {folder[:20]!r}: every field, as stat", files_by_stat([below(folder, each) for each in inside]), pick(got, *of_a_file))
        plain_names = set(old("ls", "--zero", "--", folder).split(b"\0")[:-1])
        same(f"ls {folder[:20]!r}: what is hidden", [(each, each not in plain_names) for each in inside], pick(got, "name", "hidden"))
        same(f"ls {folder[:20]!r}: the targets, as find", rows(old("find", folder, "-mindepth", "1", "-maxdepth", "1", "-type", "l", "-printf",
                                                                   "%f\\0%l\\0"), 2), [each for each in pick(got, "name", "target") if each[1] is not None])
for form in ("cbor", "edn"):
    same(f"ls with no folder, {form}", [(each,) for each in old("ls", "-A", "--zero", cwd=many).split(b"\0")[:-1]],
         pick(new(["ls"], form=form, cwd=many), "name"))

same("stat: the named files", files_by_stat(names, many), pick(new(["stat", "--", *names], cwd=many), *of_a_file))

for folder in (many, b"/etc", b"/usr/share", b"/usr/lib"):
    got = new(["find", folder])
    form = "%p\\0%s\\0%i\\0%n\\0%U\\0%G\\0%l\\0"
    expected = [(path, int(size), int(inode), int(links), int(uid), int(gid), target or None)
                for path, size, inode, links, uid, gid, target in rows(old("find", folder, "-printf", form), 7)]
    same(f"find {folder[:20]!r}", expected, pick(got, "path", "size", "inode", "links", "user_id", "group_id", "target"))

for folder in (many, b"/etc", b"/usr/share"):
    def usage(*options):
        return {path: int(size) for size, path in (each.split(b"\t", 1) for each in old("du", "-0", "-B1", *options, folder).split(b"\0")[:-1])}
    allocated, apparent = usage(), usage("--apparent-size")
    got = new(["du", folder])
    same(f"du {folder[:20]!r}: on the disk", allocated.items(), pick(got, "path", "allocated"))
    same(f"du {folder[:20]!r}: in the files", apparent.items(), pick(got, "path", "size"))

regular = [name for name in names if name != b"with a hole"]
for tool in ("sha256sum", "md5sum", "sha1sum", "sha224sum", "sha384sum", "sha512sum", "b2sum"):
    expected = [(line.split(b" ", 1)[1][1:], bytes.fromhex(line.split(b" ", 1)[0].decode()))
                for line in old(tool, "-z", "--", *regular, cwd=many).split(b"\0")[:-1]]
    same(tool, expected, pick(new([tool, "--", *regular], cwd=many), "path", "digest"), in_order=True)

expected = []
for name in regular:
    lines, words, size = map(int, old("wc", "-l", "-w", "-c", "--", name, cwd=many).split()[:3])
    expected.append((name, lines, words, size))
same("wc of files", expected, pick(new(["wc", "--", *regular], cwd=many), "path", "lines", "words", "bytes"), in_order=True)
letters = [bytes([each]) for each in range(256)] + [each.encode() for each in "\u00e9\u00a0\u202f\u2002\u200b\u202e\u0085\ufffd\u3000\u0378\u2028\ue000\u2060\U000e0001"]
os.mkdir(os.path.join(work, "letters"))
for at, letter in enumerate(letters):
    with open(os.path.join(work, "letters", str(at)), "wb") as file:
        file.write(b"x " + letter + b" a" + letter + b"b")
for language in ("C", "C.UTF-8"):
    said = old("wc", "-l", "-w", "-c", *map(str, range(len(letters))), cwd=f"{work}/letters", env=dict(plain, LC_ALL=language)).splitlines()[:-1]
    done = subprocess.run([f"{tools}/wc", *map(str, range(len(letters)))], cwd=f"{work}/letters", env=dict(typed, LC_ALL=language), capture_output=True)
    same(f"wc: the words around every byte, {language}", [tuple(map(int, each.split()[:3])) for each in said],
         pick(new(give=done.stdout), "lines", "words", "bytes"), in_order=True)


# ---- The system

def mounts(columns):
    out = old("df", "-a", "-B1", f"--output={','.join(columns)}").splitlines()[1:]
    made = {}
    for at, line in enumerate(out):
        made[at] = tuple(line.split(None, len(columns) - 1))
    return made


def number(text):
    return None if text in (b"-", b"") else int(text.rstrip(b"%"))


def df_old():
    return {at: (row[0], row[1], row[10], *map(number, row[2:10]))
            for at, row in mounts(("source", "fstype", "size", "used", "avail", "pcent", "itotal", "iused", "iavail", "ipcent", "target")).items()}


def df_new():
    return {at: row[:-1] for at, row in enumerate(pick(
        new(["df"]), "source", "type", "target", "size", "used", "available", "used_percent", "inodes", "inodes_used", "inodes_available",
        "inodes_used_percent", "covered")) if not row[-1]}


# `df -a` gives a mount that another one covers the numbers of the other one. The typed tool says `covered`, and has no numbers.
covered = {at for at, each in enumerate(new(["df"])) if each.get("covered")}
steady("df", lambda: {at: row for at, row in df_old().items() if at not in covered}, df_new)

states = {"R": b"running", "S": b"sleeping", "D": b"waiting for a device", "T": b"stopped", "t": b"traced", "Z": b"zombie", "X": b"dead",
          "I": b"idle"}
of_ps = ("pid", "ppid", "state", "uid", "ruid", "gid", "rgid", "sess", "pgrp", "tpgid", "nlwp", "ni", "rss", "vsz", "min_flt", "maj_flt", "psr",
         "euser", "egroup", "tty", "comm")


def ps_old():
    made = {}
    for line in old("ps", "-e", "ww", "-o", ",".join(f"{each}:40=" if each in ("euser", "egroup") else f"{each}=" for each in of_ps)).splitlines():
        row = dict(zip(of_ps, line.split(None, len(of_ps) - 1)))
        numbers = [int(row[each]) for each in ("ppid", "uid", "ruid", "gid", "rgid", "sess", "pgrp", "nlwp", "min_flt", "maj_flt", "psr")]
        made[int(row["pid"])] = (*numbers, number(row["ni"]), int(row["rss"]) * 1024, int(row["vsz"]) * 1024, states[row["state"].decode()],
                                 # It writes the number where no name is known.
                                 *(None if row[name] == row[of] else row[name] for name, of in (("euser", "uid"), ("egroup", "gid"))), None if row["tty"] == b"?" else row["tty"],
                                 row["comm"].removesuffix(b" <defunct>"))
    return made


def ps_new():
    return {row[0]: row[1:] for row in pick(
        new(["ps"]), "id", "parent", "user_id", "real_user_id", "group_id", "real_group_id", "session", "process_group", "threads", "minor_faults",
        "major_faults", "processor", "nice", "resident", "virtual_size", "state", "user", "group", "terminal", "name")}


class still:
    """A process that waits, with a name and arguments of a kind that the old tools read wrongly."""
    def __init__(self, *command, **more):
        self.program = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.DEVNULL, **more)

    def __enter__(self):
        time.sleep(0.15)
        return self.program.pid

    def __exit__(self, *why):
        self.program.kill()
        self.program.wait()


odd = os.path.join(work, "a (b) R 1")
shutil.copy("/bin/sleep", odd)
with still(odd, "30"), still("sh", "-c", "sleep 30; :", "two  words", "new\nline"), still("sleep", "31", preexec_fn=lambda: os.nice(7)):
    def with_a_nice(records, said):
        """`ps` writes no nice value for a process that has a real time priority."""
        return {key: (*row[:11], None, *row[12:]) if key in said and said[key][11] is None else row for key, row in records.items()}
    steady("ps", ps_old, lambda: with_a_nice(ps_new(), ps_old()))

    def threads_old():
        return {(int(a), int(b)): (c,) for a, b, c in (line.split(None, 2) for line in old("ps", "-eLo", "pid=,tid=,comm=").splitlines())}
    steady("ps: the threads", threads_old,
           lambda: {(process["id"], each["id"]): (each["name"],) for process in new(["ps"]) for each in process["thread_list"]})

    def arguments_old():
        made = {}
        for each in old("ls", "/proc").split():
            if each.isdigit():
                words = old("cat", f"/proc/{each.decode()}/cmdline")
                if words:
                    made[int(each)] = (words.removesuffix(b"\0"),)
        return made
    steady("ps --secrets: the arguments, as /proc says them", arguments_old, lambda: {
        each["id"]: (b"\0".join(each["arguments"]),) for each in new(["ps", "--secrets"]) if each["arguments"]}, tries=4)

if there("lsof"):
    uses = {b"working folder": b"cwd", b"root folder": b"rtd", b"executable": b"txt"}

    def lsof_old():
        made, process, one = {}, 0, None
        for part in old("lsof", "-n", "-P", "-F", "pfatn0").replace(b"\0\n", b"\0").split(b"\0")[:-1]:
            kind, held = part[:1], part[1:]
            if kind == b"p":
                process = int(held)
            elif kind == b"f":
                one = made.setdefault((process, held), {})
            elif one is not None:
                one[kind] = held
        known = {}
        for (process, use), one in made.items():
            # What is mapped is not in the list of the typed tool, and where nothing can be read lsof invents a path in /proc.
            if use in (b"mem", b"DEL") or use == b"txt" and (process, use) in known:
                continue
            is_hidden = b"(readlink:" in one.get(b"n", b"") or one.get(b"t") == b"unknown"
            if is_hidden and use == b"txt":
                continue
            how = {b"r": (True, False), b"w": (False, True), b"u": (True, True)}.get(one.get(b"a"), (None, None))
            has_a_path = one.get(b"t") in (b"REG", b"DIR", b"CHR", b"FIFO") and one.get(b"n", b"").startswith(b"/") and not is_hidden
            # A descriptor that only names a file (O_PATH) can neither read nor write. lsof says that it does both.
            flags = re.search(rb"flags:\t(\d+)", old("cat", f"/proc/{process}/fdinfo/{use.decode()}")) if use.isdigit() else None
            if flags and int(flags.group(1), 8) & os.O_PATH:
                how = (False, False)
            known[process, use] = (*(how if use.isdigit() else (None, None)), one[b"n"] if has_a_path else None)
        return known

    def lsof_new():
        made = {}
        for each in new(["lsof"]):
            use = b"%d" % each["descriptor"] if each["use"] == b"descriptor" else uses[each["use"]]
            target = each.get("target")
            if target is None and use == b"txt":
                continue
            # lsof writes the end of a line in a name as two characters, and this program opens a pipe for each command.
            path = target.replace(b"\n", b"\\n") + (b" (deleted)" if each.get("deleted") else b"") if target and target.startswith(b"/") else None
            # Where lsof cannot read the link, it does not look at how the file is open.
            how = (None, None) if target is None else (each.get("reads"), each.get("writes"))
            made[each["process"], use] = (*how, path)
        return made

    gone = os.path.join(work, "gone")
    held = [open(gone, "w"), open(os.path.join(many, b"a")), open(os.path.join(many, b"new\nline"), "ab")]
    os.unlink(gone)
    with still("sleep", "30", pass_fds=[each.fileno() for each in held]):
        def without_this_one(files):
            return {key: row for key, row in files.items() if key[0] != os.getpid()}
        steady("lsof", lambda: without_this_one(lsof_old()), lambda: without_this_one(lsof_new()))

if there("ss"):
    words_of_ss = {b"ESTAB": b"established", b"UNCONN": b"unconnected", b"SYN-RECV": b"syn-received"}

    def place(text):
        address, _, port = text.rpartition(b":")
        address = address.strip(b"[]").partition(b"%")[0]
        family = socket.AF_INET6 if b":" in address else socket.AF_INET
        return socket.inet_pton(family, {b"*": "0.0.0.0"}.get(address, address.decode())).hex(), 0 if port == b"*" else int(port)

    def ss_old():
        made = {}
        for line in old("ss", "-tunapOeH").splitlines():
            protocol, state, received, sent, local, remote, *more = line.split()
            rest = b" ".join(more)
            inode = re.search(rb"ino:(\d+)", rest)
            user = re.search(rb"uid:(\d+)", rest)
            owners = tuple(sorted({(int(pid), name) for name, pid in re.findall(rb'\("([^"]*)",pid=(\d+)', rest)}))
            key = (protocol, *place(local), *place(remote), int(inode.group(1)) if inode and int(inode.group(1)) else None)
            made[key] = (words_of_ss.get(state, state.lower()), int(received), None if state == b"LISTEN" else int(sent), int(user.group(1)) if user else 0, owners)
        return made

    def ss_new():
        made = {}
        for each in new(["ss"]):
            def place_in(which):
                held = each[which].decode()
                return socket.inet_pton(socket.AF_INET6 if ":" in held else socket.AF_INET, held).hex(), each[f"{which}_port"]
            key = (each["protocol"], *place_in("local"), *place_in("remote"), each.get("inode"))
            made[key] = (each["state"], each["receive_queue"], None if each["state"] == b"listen" else each["send_queue"], each.get("user_id", 0),
                         tuple(sorted((one["id"], one["name"]) for one in each["processes"])))
        return made

    opened = []
    for family, address in ((socket.AF_INET, "127.0.0.1"), (socket.AF_INET6, "::1"), (socket.AF_INET6, "::ffff:127.0.0.1")):
        try:
            one = socket.socket(family, socket.SOCK_STREAM)
            one.bind((address, 0))
            one.listen()
            other = socket.create_connection((address, one.getsockname()[1]))
            other.send(b"seven b")
            last = socket.socket(family, socket.SOCK_DGRAM)
            last.bind((address, 0))
            opened += [one, other, last]
        except OSError as why:
            left_out(f"ss: {address}", why)
    steady("ss", ss_old, ss_new)
    left_out("ss: send_queue of a socket that listens", "ss says there how many may wait, and /proc/net says 0")
    for each in opened:
        each.close()


def free_old():
    memory, swap = (line.split()[1:] for line in old("free", "-b", "-w").splitlines()[1:3])
    return {"": tuple(map(int, memory + swap))}


steady("free", free_old, lambda: {"": pick(new(["free"]), "total", "used", "free", "shared", "buffers", "cache", "available", "swap_total",
                                          "swap_used", "swap_free")[0]}, tries=60)


def vmstat_old():
    said = {}
    for line in old("vmstat", "-s").decode().splitlines():
        value, name = line.strip().split(" ", 1)
        said[name.strip()] = int(value)
    kilobytes = [said[each] * 1024 for each in ("K free memory", "K buffer memory", "K swap cache", "K used swap", "K paged in", "K paged out")]
    ticks = os.sysconf("SC_CLK_TCK")
    seconds = [said[f"{each} cpu ticks"] / ticks for each in ("non-nice user", "nice user", "system", "idle", "IO-wait", "IRQ", "softirq", "stolen")]
    return {"": (*kilobytes, *(said[each] for each in ("pages swapped in", "pages swapped out", "interrupts", "CPU context switches", "forks")), *seconds)}


page = os.sysconf("SC_PAGE_SIZE")
steady("vmstat", vmstat_old, lambda: {"": tuple(
    each // page if at in (6, 7) else each for at, each in enumerate(pick(new(["vmstat"]), "memory_free", "buffers", "cache", "swap_used",
    "read_from_devices", "written_to_devices", "swapped_in", "swapped_out", "interrupts", "context_switches", "processes_started", "user_seconds",
    "nice_seconds", "kernel_seconds", "idle_seconds", "seconds_waiting_for_devices", "interrupt_seconds", "soft_interrupt_seconds",
    "stolen_seconds")[0]))}, tries=60)


def uptime_old():
    started = time.mktime(time.strptime(old("uptime", "-s").decode().strip(), "%Y-%m-%d %H:%M:%S"))
    return {"": (*(float(each) for each in old("uptime").decode().rsplit("average: ", 1)[1].split(", ")), started)}


def uptime_new():
    up, *loads = pick(new(["uptime"]), "up_seconds", "load_1_minute", "load_5_minutes", "load_15_minutes")[0]
    started, told = time.time() - up, uptime_old()[""][-1]
    return {"": (*loads, told if abs(started - told) <= 2 else started)}


steady("uptime", uptime_old, uptime_new)
steady("date", lambda: {"": (int(old("date", "+%s%N")),)}, lambda: {"": (new(["date"])[0]["time"],)})
same("date: the zone", [(old("date", "+%Z").strip(),)], pick(new(["date"]), "abbreviation"))
same("uname", [tuple(old("uname", f"-{each}").removesuffix(b"\n") for each in "snrvm")], pick(new(["uname"]), "system", "node", "release", "version", "machine"))
groups = old("id", "-G").split()
main_group = old("id", "-g").strip()
same("id", [(int(old("id", "-u")), old("id", "-un").strip(), int(each), each == main_group) for each in groups],
     pick(new(["id"]), "user_id", "user", "group_id", "primary"))
odd_names = dict(typed, EMPTY="", LINES="one\ntwo", EQUAL="a=b=c", BYTES=os.fsdecode(b"\xff\xfe"), API_TOKEN="Zq9")
expected = [tuple(each.split(b"=", 1)) for each in old("env", "-0", env=odd_names).split(b"\0")[:-1]]
done = subprocess.run([f"{tools}/env", "--secrets"], env=odd_names, capture_output=True)
same("env --secrets", expected, pick(new(give=done.stdout), "name", "value"))
if old("who"):
    same("who", [tuple(line.split()[:2]) for line in old("who").splitlines()], pick(new(["who"]), "user", "terminal"))
else:
    left_out("who", "nobody is there")

for command, flags in ((("lscpu",), ("-J",)), (("lsblk",), ("-J", "-O", "-b")), (("findmnt",), ("-J", "-b", "-l", "-o", "SOURCE,TARGET,FSTYPE,OPTIONS,VFS-OPTIONS,FS-OPTIONS,LABEL,UUID,PARTLABEL,PARTUUID,MAJ:MIN,FSROOT,TID,ID,OPT-FIELDS,PROPAGATION")), (("ip", "addr"), None),
                       (("ip", "link"), None), (("ip", "route"), None), (("ip", "-6", "route"), None), (("ip", "rule"), None), (("ip", "neigh"), None)):
    if not there(command[0]):
        continue
    import json
    said = json.loads(old(*command, *flags) if flags else old("ip", "-j", *command[1:]) or b"[]")
    while isinstance(said, dict):
        said = next(iter(said.values()))
    changes = {"tid", "expires", "used", "fsused", "fsavail", "avail", "use%", "fsuse%"}

    def flat(records):
        for each in records:
            each = dict(each)
            inside = each.pop("children", [])
            yield tuple(sorted((key, plain_json(held)) for key, held in each.items() if key not in changes))
            yield from flat(inside)

    def plain_json(held):
        if isinstance(held, str):
            return held.encode()
        if isinstance(held, dict):
            return tuple(sorted((key, plain_json(each)) for key, each in held.items()))
        return tuple(map(plain_json, held)) if isinstance(held, list) else held

    def plain_edn(held):
        if isinstance(held, dict):
            return tuple(sorted((key, plain_edn(each)) for key, each in held.items()))
        return tuple(map(plain_edn, held)) if isinstance(held, list) else held
    got = [tuple(sorted((key, plain_edn(held)) for key, held in each.items() if key not in changes)) for each in new([*command])]
    same(" ".join(command), flat(said), got)

system = f"{tools}/test-system"
if there("lspci") and os.path.exists(f"{tools}/typed-userland-with-test-system"):
    shutil.rmtree(system, ignore_errors=True)
    for folder in ("proc", "usr/share/misc", "usr/share/hwdata", "sys/bus/usb/devices"):
        os.makedirs(f"{system}/{folder}")
    lists = [each for each in ("/usr/share/misc/pci.ids", "/usr/share/hwdata/pci.ids") if os.path.exists(each)]
    shutil.copy(lists[0], f"{system}/usr/share/misc/pci.ids")
    for slot, vendor, device, kind, revision, sub_vendor, sub_device in (
            ("0000:00:1f.2", 0x8086, 0x2922, 0x010601, 2, 0x1af4, 0x1100), ("0000:00:02.0", 0x1234, 0x1111, 0x030000, 0, 0x1af4, 0x1100),
            ("0001:03:00.0", 0x10de, 0x2204, 0x030000, 0xa1, 0x1458, 0x403b), ("0000:ff:1f.7", 0xfffe, 0xfffe, 0, 0, 0, 0)):
        folder = f"{system}/sys/bus/pci/devices/{slot}"
        os.makedirs(folder)
        for name, held in (("vendor", f"{vendor:#06x}"), ("device", f"{device:#06x}"), ("class", f"{kind:#08x}"), ("revision", f"{revision:#04x}"),
                           ("subsystem_vendor", f"{sub_vendor:#06x}"), ("subsystem_device", f"{sub_device:#06x}"), ("irq", "0"), ("resource", "")):
            with open(f"{folder}/{name}", "w") as file:
                file.write(held + "\n")
        little = lambda held, size: held.to_bytes(size, "little")
        with open(f"{folder}/config", "wb") as file:
            file.write((little(vendor, 2) + little(device, 2) + bytes(4) + little(revision, 1) + little(kind, 3) + bytes(32) + little(sub_vendor, 2) +
                        little(sub_device, 2)).ljust(256, b"\0"))

    def lspci(flag):
        out = old("lspci", "-A", "linux-sysfs", "-O", f"sysfs.path={system}/sys/bus/pci", "-D", "-vmm", *flag).decode()
        return {record["Slot"]: record for record in (dict(line.split(":\t", 1) for line in part.splitlines()) for part in out.split("\n\n") if part.strip())}
    by_number, by_name = lspci(["-n"]), lspci([])
    expected = []
    for slot, one in by_number.items():
        base = [int(one[each], 16) for each in ("Vendor", "Device")] + [int(one["Class"], 16), int(one.get("Rev", "0"), 16)]
        spoken = [None if re.fullmatch(r"(Vendor|Device) [0-9a-f]{4}", by_name[slot][each]) else by_name[slot][each].encode() for each in ("Vendor", "Device")]
        expected.append((slot.encode(), *base, *spoken))
    got = new([f"{tools}/typed-userland-with-test-system", "lspci"])
    same("lspci", expected, [(*row[:3], row[3] >> 8, *row[4:]) for row in pick(got, "slot", "vendor_id", "device_id", "class_id", "revision", "vendor", "device")])
left_out("lsusb, lsmod, journalctl, systemctl", "the old programs take no copy of a system, and this one need not have any device, module or journal")


# ---- git

repository = os.path.join(work, "repository")


def git(*words, **more):
    return old("git", "-C", repository, "-c", "user.name=Ann \"B\" <x", "-c", "user.email=ann@example.org", "-c", "commit.gpgsign=false", *words, **more)


os.mkdir(repository)
git("init", "-q", "-b", "main")
for at, name in enumerate(("a", "b c", "new\nline", "gone", "moves", "caf\u00e9", "both")):
    with open(f"{repository}/{name}", "w") as file:
        file.write(f"{at}\n" * 20)
git("add", "-A")
git("commit", "-q", "-m", "First: \"quotes\"\n\nA body\n\nwith \x1b[31m and a last line\n", env=dict(plain, GIT_AUTHOR_DATE="2001-02-03T04:05:06+0700"))
git("checkout", "-q", "-b", "side")
git("commit", "-q", "--allow-empty", "--allow-empty-message", "-m", "")
git("checkout", "-q", "main")
git("commit", "-q", "--allow-empty", "-m", "caf\u00e9 \u202e")
git("merge", "-q", "--no-ff", "-m", "Both", "side")
git("tag", "v1")
for where, options in ((repository, []), (repository, ["-n", "2"]), (repository, ["--all"]), (os.path.dirname(os.path.dirname(os.path.abspath(__file__))), [])):
    form = "%H%x00%T%x00%P%x00%an%x00%ae%x00%at%x00%cn%x00%ce%x00%ct%x00%s%x00%b%x00"
    said = old("git", "-C", where, "log", f"--format=tformat:{form}%x01", "-z", *options)
    expected = []
    for part in said.split(b"\x01\0")[:-1]:
        row = part.split(b"\0")
        expected.append((*row[:2], tuple(row[2].split()), *row[3:5], int(row[5]) * 10**9, *row[6:8], int(row[8]) * 10**9, row[9], row[10].rstrip(b"\n")))
    got = [(*row[:2], tuple(row[2]), *row[3:10], row[10].rstrip(b"\n")) for row in pick(
        new(["git", "-C", where, "log", *options]), "commit", "tree", "parents", "author", "author_email", "authored", "committer", "committer_email",
        "committed", "subject", "body")]
    same(f"git log {' '.join(options)} {'of this repository' if where != repository else ''}".strip(), expected, got, in_order=True)

os.unlink(f"{repository}/gone")
git("mv", "moves", "has moved")
for name in ("a", "both", "not known\n", "b c"):
    with open(f"{repository}/{name}", "a") as file:
        file.write("more\n")
git("add", "both", "b c")
with open(f"{repository}/both", "a") as file:
    file.write("and more\n")
os.chmod(f"{repository}/caf\u00e9", 0o755)
letters = {" ": b"unchanged", "M": b"modified", "T": b"type changed", "A": b"added", "D": b"deleted", "R": b"renamed", "C": b"copied", "U": b"unmerged",
           "?": b"untracked", "!": b"ignored"}


def status_old():
    parts, made = iter(git("status", "--porcelain", "-z").split(b"\0")[:-1]), []
    for part in parts:
        staged, unstaged = part[:2].decode().replace("??", " ?")
        made.append((part[3:], next(parts) if "R" in (staged, unstaged) else None, letters[staged], letters[unstaged]))
    return made


same("git status", status_old(), pick(new(["git", "-C", repository, "status"]), "path", "original_path", "staged", "unstaged"))


# ---- The tools that take records, against the tools that take lines

lines_of = [(each[:-1]) for each in old("find", "/usr/share", "/etc", "-type", "f", "-printf", "%s\\t%i\\t%u\\t%p\\n").splitlines(True)]
lines_of = [each for each in lines_of if each.count(b"\t") == 3 and b"\n" not in each]
as_text = b"".join(each + b"\n" for each in lines_of)
as_records = subprocess.run([f"{tools}/find", "/usr/share", "/etc"], env=typed, capture_output=True).stdout
as_records = subprocess.run([f"{tools}/where", "type", "EQ", "file"], env=typed, input=as_records, capture_output=True).stdout
four = ("size", "inode", "user", "path")


def split(out):
    return [(int(row[0]), int(row[1]), row[2], row[3]) for row in (line.split(b"\t") for line in out.splitlines())]


def through(name, command, *pipeline, in_order=True):
    data = as_records
    for one in (*pipeline, ["values", *four]):
        data = subprocess.run([f"{tools}/{one[0]}", *one[1:]], env=typed, input=data, capture_output=True).stdout
    same(name, split(old(*command, input=as_text)), [(int(a), int(b), c, d) for a, b, c, d in rows(data, 4)], in_order)


through("where with no condition that leaves something out", ["cat"], ["where", "size", "GE", "0"])
for count in ("0", "1", "7", "1000000"):
    through(f"head -n {count}", ["head", "-n", count], ["head", "-n", count])
    through(f"tail -n {count}", ["tail", "-n", count], ["tail", "-n", count])
through("tac", ["tac"], ["tac"])
through("shuf", ["shuf"], ["shuf"], in_order=False)
through("sort by a number", ["sort", "-s", "-n", "-t", "\t", "-k1,1"], ["sort", "size"])
through("sort by a text", ["env", "LC_ALL=C", "sort", "-t", "\t", "-k4,4"], ["sort", "path"])
through("sort -r", ["env", "LC_ALL=C", "sort", "-r", "-t", "\t", "-k4,4"], ["sort", "-r", "path"])
same("sort and uniq of one field", [(int(each),) for each in old("sh", "-c", "cut -f1 | sort -n | uniq", input=as_text).split()],
     pick(new(["sort", "size"], ["uniq", "size"], give=as_records), "size"), in_order=True)
same("cut", [(row[2], row[0]) for row in split(as_text)], pick(new(["cut", "user", "size"], give=as_records), "user", "size"), in_order=True)
same("wc: the records", [(int(old("wc", "-l", input=as_text)),)], pick(new(["wc"], give=as_records), "records"))
out = subprocess.run([f"{tools}/values", "path"], env=typed, input=as_records, capture_output=True).stdout
same("values", old("cut", "-f4", input=as_text).splitlines(), out.split(b"\0")[:-1], in_order=True)

# grep and awk decide for a text, and the typed tools for a record
middle = sorted(each[0] for each in split(as_text))[len(lines_of) // 2]
for name, program, condition in (
        ("GT", f"$1 > {middle}", ["size", "GT", str(middle)]), ("LE", f"$1 <= {middle}", ["size", "LE", str(middle)]), ("EQ", f"$1 == {middle}", ["size", "EQ", str(middle)]),
        ("NE", f"$1 != {middle}", ["size", "NE", str(middle)]), ("BETWEEN", f"$1 >= 100 && $1 <= {middle}", ["size", "BETWEEN", "100", "AND", str(middle)]),
        ("HAS", 'index($4, "zone")', ["path", "HAS", "zone"]), ("STARTS", 'index($4, "/etc/") == 1', ["path", "STARTS", "/etc/"]),
        ("ENDS", 'substr($4, length($4) - 3) == ".txt"', ["path", "ENDS", ".txt"]), ("NOT", '!index($4, "zone")', ["NOT", "path", "HAS", "zone"]),
        ("AND", f'$1 > {middle} && index($4, "doc")', ["size", "GT", str(middle), "AND", "path", "HAS", "doc"]),
        ("OR", f'$1 > {middle} || index($4, "doc")', ["size", "GT", str(middle), "OR", "path", "HAS", "doc"]),
        ("a pattern", '$4 ~ /^\\/usr.*a.\\.gz$/', ["path", "LIKE", "/usr%a_.gz"])):
    command = ["awk", "-F\t", program]
    if name == "a pattern":
        command = ["awk", "-F\t", program.replace(" ~ ", " ~ ")]
    through(f"where {name}, as awk", command, ["where", *condition])
    through(f"tuql WHERE {name}, as awk", command, ["tuql", "SELECT", "ALL", "WHERE", *condition])
for word in ("zone", "a.b", "\\", "100%", "[", "*", "_"):
    through(f"where HAS {word}, as grep -F", ["awk", "-F\t", "-v", f"w={word.replace(chr(92), chr(92) * 2)}", "index($4, w)"], ["where", "path", "HAS", word])

log = b"".join(b"%d %s host app[%d]: caf\xc3\xa9 ERROR %s\n" % (at, (b"GET", b"POST", b"error")[at % 3], at * 7, b"x" * (at % 90)) for at in range(5000))
log_file = os.path.join(work, "log")
with open(log_file, "wb") as file:
    file.write(log)
for word in ("POST", "ERROR x", "[77]", "no such word", "caf\u00e9", "9 "):
    expected = [(int(line.split(b":", 1)[0]), line.split(b":", 1)[1]) for line in old("grep", "-nF", "--", word, log_file).splitlines()]
    with open(log_file, "rb") as file:
        data = file.read()
    same(f"where of a log, as grep -nF {word}", expected, pick(new(["where", "text", "HAS", word], give=data), "number", "text"), in_order=True)

# A whole select, against SQLite itself over what the old commands said
base = sqlite3.connect(":memory:")
base.text_factory = bytes
base.execute("create table stdin(size, inode, user, path)")
base.executemany("insert into stdin values (?, ?, ?, ?)", [(a, b, c.decode(), d.decode("utf-8", "replace")) for a, b, c, d in split(as_text)])
base.execute("pragma case_sensitive_like = on")
only_four = subprocess.run([f"{tools}/cut", *four], env=typed, input=as_records, capture_output=True).stdout
for statement in (
        "select count(*) as n, sum(size) as s, min(size) as a, max(size) as b from stdin", "select size, count(*) as n from stdin group by size order by n desc, size limit 20",
        "select size, count(*) as n from stdin group by size having n > 5 order by size", "select distinct user from stdin order by user",
        "select avg(size) as m from stdin where size > 100", "select path from stdin where size in (1, 2, 3, 100) order by path",
        "select path, size from stdin order by size desc, path limit 10 offset 5", "select a.path as x, b.path as y from stdin a join stdin b on a.inode = b.inode and a.path < b.path order by x, y",
        "select path from stdin where size > (select avg(size) from stdin) order by path", "select length(path) as l, count(*) as n from stdin group by l order by l",
        "select path from stdin where path like '/etc/%' and not path like '%.conf' order by path", "select size % 7 as r, sum(size) as s from stdin group by r order by r",
        "select case when size > 1000 then 'big' else 'small' end as k, count(*) as n from stdin group by k order by k",
        "select size from stdin where size < 50 union select inode from stdin where inode < 50 order by 1"):
    asked = base.execute(statement)
    width = [each[0] for each in asked.description]
    same(f"tuql, as SQLite: {statement[:90]}", asked.fetchall(), pick(new(["tuql", statement], give=only_four), *width), in_order=True)


# ---- What the three tasks of the first comparison asked

def files_of_each_process():
    made = {}
    for each in old("ls", "/proc").split():
        # This program opens a pipe for each command.
        if each.isdigit() and int(each) != os.getpid():
            held = old("ls", f"/proc/{each.decode()}/fd").split()
            if held:
                made[int(each)] = (len(held),)
    return made


with still("sleep", "30"):
    steady("tuql: the open files of each process, as ls /proc/*/fd", files_of_each_process, lambda: {row[0]: row[1:] for row in pick(new(
        ["tuql", "select ps.id, count(*) as files from ps join lsof on lsof.process = ps.id where descriptor is not null group by ps.id"]), "id", "files")
        if row[0] in files_of_each_process()})

for folder, inside, _ in os.walk(work.encode()):
    for each in inside:
        if not os.path.islink(os.path.join(folder, each)):
            os.chmod(os.path.join(folder, each), 0o700)
shutil.rmtree(work)
print(f"{counted['ok']} comparisons are equal, with {counted['values']} values, and {len(faults)} are not")
sys.exit(bool(faults))
