#!/usr/bin/python3 -B
"""The test mode: takes a command of coreutils, does it with our tool, and writes what coreutils writes.

A link to this file has the name of the tool. Every value comes out of the records of the typed tool. A command that our tool has no
word for goes to the original, and our tool does the same files in plain words beside it. TYPED_TOOLS is the folder with our tools, and TYPED_LOG a file that gets one line for each call:
`ours` or `the same files` with `same` or `different` beside the output of the original, or `original`."""
import getopt
import json
import os
import re
import signal
import stat as stat_mode
import subprocess
import sys
import tempfile
import time

from edn import reader

# `wc -c` of files is a question for our `stat`, and counts there.
done_by = None
name, given = os.path.basename(sys.argv[0]), sys.argv[1:]
original = f"/usr/bin/{name}"
plain = {key: value for key, value in os.environ.items() if not key.startswith("TYPED_")}


class not_ours(Exception):
    """Our tool has no word for this command."""


def note(what, **more):
    with open(os.environ["TYPED_LOG"], "a") as log:
        log.write(json.dumps({"test": os.environ.get("TYPED_TEST"), "tool": done_by or name, "command": name, "given": given, "what": what, **more}) + "\n")


def records(*command, **more):
    """The records of our tool, and its errors as (path, text)."""
    done = subprocess.run([f"{os.environ['TYPED_TOOLS']}/{command[0]}", *command[1:]], capture_output=True, env=dict(plain, TYPED_PIPE="edn"), **more)
    told = [(os.fsdecode(each["path"]), each["error"].decode()) for each in reader(done.stderr.decode()).all() if "path" in each]
    if done.returncode != (2 if told else 0):
        note("crash", ours=command, code=done.returncode, told=repr(done.stderr[:600]))
        sys.exit(f"{command}: {done.returncode}")
    return reader(done.stdout.decode()).all(), told


def options(short, *long):
    try:
        return getopt.gnu_getopt(given, short, long)
    except getopt.GetoptError as wrong:
        raise not_ours from wrong


def unit_of(text):
    found = re.fullmatch(r"(\d*)([KMG]?)", text)
    if not found or not text or found[1] == "0":
        raise not_ours
    return int(found[1] or 1) * 1024 ** " KMG".index(found[2] or " ")


def parts(size, unit):
    return -(-size // unit)


def clock(nanoseconds, form):
    """`form` as strftime, and %N are the nanoseconds."""
    seconds, rest = divmod(nanoseconds, 10**9)
    return time.strftime(form.replace("%N", f"{rest:09}"), time.localtime(seconds))


kinds = {"file": "-", "folder": "d", "link": "l", "character": "c", "block": "b", "pipe": "p", "fifo": "p", "socket": "s"}


def rights(each):
    bits = each["permissions"]
    made = [letter if bits >> 8 - at & 1 else "-" for at, letter in enumerate("rwxrwxrwx")]
    for bit, at, letter in ((0o4000, 2, "s"), (0o2000, 5, "s"), (0o1000, 8, "t")):
        if bits & bit:
            made[at] = letter if made[at] == "x" else letter.upper()
    return kinds[each["type"].decode()] + "".join(made)


# ---- The commands

def stat():
    found, names = options("c:", "format=", "printf=")
    if not found or not names or "-" in names or found[-1][0] == "--printf":
        raise not_ours
    form, lines = found[-1][1], []
    got, told = records("stat", "--", *names)
    kind = {"file": "regular file", "folder": "directory", "link": "symbolic link", "character": "character special file", "block": "block special file",
            "pipe": "fifo", "socket": "socket"}
    times = {"x": "accessed", "y": "modified", "z": "changed", "w": "created"}
    for each in got:
        def value(found):
            flags, width, places, letter = found.groups()
            if letter == "%" and not flags + width:
                return "%"
            simple = {"n": each["path"], "s": each["size"], "b": each["allocated"] // 512, "B": 512, "i": each["inode"], "d": each["device"], "h": each["links"],
                      "u": each["user_id"], "g": each["group_id"], "U": each.get("user"), "G": each.get("group"), "a": f"{each['permissions']:o}", "A": rights(each),
                      "F": kind[each["type"].decode()] if each["size"] or each["type"] != b"file" else "regular empty file"}
            if letter in simple and simple[letter] is not None and not places:
                made = simple[letter]
                made = os.fsdecode(made) if isinstance(made, bytes) else str(made)
            elif letter.lower() in times and times[letter.lower()] in each:
                at = each[times[letter.lower()]]
                if letter.islower():
                    made = clock(at, "%Y-%m-%d %H:%M:%S.%N %z")
                else:
                    seconds, rest = divmod(at, 10**9)
                    digits = int(places[1:] or 9) if places else 0
                    if seconds < 0 or digits > 9:
                        raise not_ours
                    made = f"{seconds}" + (f".{rest:09}"[:digits + 1] if digits else "")
            else:
                raise not_ours
            wide = int(width or 0)
            if set(flags) - set("-0"):
                raise not_ours
            return made.ljust(wide) if "-" in flags else made.rjust(wide, "0" if "0" in flags else " ")
        left = re.sub(r"%([-0+ #']*)(\d*)(\.\d*)?(.)", "", form)
        if "%" in left:
            raise not_ours
        lines.append(re.sub(r"%([-0+ #']*)(\d*)(\.\d*)?(.)", value, form, flags=re.S) + "\n")
    return lines, [f"stat: cannot statx '{path}': {text}\n" for path, text in told], 1


def du():
    found, names = options("bkmsSB:d:t:0", "apparent-size", "block-size=", "bytes", "summarize", "max-depth=", "threshold=", "null")
    unit, field, depth, least, end = 1024, "allocated", None, None, "\n"
    for option, value in found:
        if option in ("-b", "--bytes"):
            unit, field = 1, "size"
        elif option in ("-k", "-m"):
            unit = 1024 if option == "-k" else 1024**2
        elif option in ("-B", "--block-size"):
            unit = unit_of(value)
        elif option == "--apparent-size":
            field = "size"
        elif option in ("-s", "--summarize", "-d", "--max-depth"):
            if depth is not None or not (value or "0").isdigit():
                raise not_ours
            depth = int(value or 0)
        elif option in ("-t", "--threshold"):
            if not re.fullmatch(r"-?[1-9]\d*", value):
                raise not_ours
            least = int(value)
        elif option in ("-0", "--null"):
            end = "\0"
        else:
            raise not_ours
    names = names or ["."]
    got, told = records("du", "--", *names)
    lines = []
    for each in got:
        path, size = os.fsdecode(each["path"]), each[field]
        # The records of one root stand before the record of the root itself.
        root = max((one for one in names if path == one or path.startswith(one.rstrip("/") + "/")), key=len)
        steps = [one for one in path[len(root):].split("/") if one]
        if depth is not None and len(steps) > depth or least is not None and (size < least if least > 0 else size > -least):
            continue
        lines.append(f"{parts(size, unit)}\t{path}{end}")
    def not_done(path):
        # Our record says which file and why. A folder that has a status and cannot be read was not opened.
        return "cannot read directory" if records("stat", "--", path)[0] else "cannot access"
    return lines, [f"du: {not_done(path)} '{path}': {text}\n" for path, text in told], 1


def wc():
    global done_by
    found, names = options("lwc", "lines", "words", "bytes", "files0-from=", "total=")
    asked, total, found_a_list = set(), "auto", False
    for option, value in found:
        if option == "--total":
            total = value
        elif option == "--files0-from":
            if names or value == "-" or not os.path.isfile(value):
                raise not_ours
            with open(value) as file:
                names, found_a_list = file.read().split("\0")[:-1], True
            if not all(names):
                raise not_ours
        else:
            asked.add(option.strip("-")[0].replace("b", "c"))
    if total not in ("auto", "always", "only", "never"):
        raise not_ours
    asked = [field for letter, field in (("l", "lines"), ("w", "words"), ("c", "bytes")) if letter in asked or not asked]
    if asked == ["bytes"] and names and all(os.path.isfile(one) for one in names):
        done_by = "stat"
        got, told = records("stat", "--", *names)
        got = [{"path": each["path"], "lines": 0, "words": 0, "bytes": each["size"]} for each in got]
        regular, shown = True, {}
    else:
        regular = all(os.path.isfile(one) for one in names if one != "-")
        with tempfile.NamedTemporaryFile() as held:
            if not names and not found_a_list or "-" in names:
                # A pipe gives records to our tool, so the bytes go into a file first.
                regular = regular and stat_mode.S_ISREG(os.fstat(0).st_mode)
                held.write(sys.stdin.buffer.read())
                held.flush()
                wc.data = open(held.name, "rb")
            got, told = [], []
            if names or not found_a_list:
                got, told = records("wc", "--", *(held.name if one == "-" else one for one in names or ["-"]))
            shown = {held.name: "-" if names else ""}
    every = [({field: each[field] for field in ("lines", "words", "bytes")}, shown.get(os.fsdecode(each["path"]), os.fsdecode(each["path"]))) for each in got]
    if any(re.search(r"[\n\x00-\x1f']", path) for _, path in every):
        raise not_ours
    if total in ("always", "only") or total == "auto" and len(names) > 1:
        whole = {field: sum(each[field] for each, _ in every) for field in ("lines", "words", "bytes")}
        every = ([] if total == "only" else every) + [(whole, "" if total == "only" else "total")]
    wide = max([len(str(sum(each["bytes"] for each in got)))] + ([7] if not regular else []))
    if not every:
        return [], [f"wc: {path}: {text}\n" for path, text in told], 1
    if len(asked) == 1 and len(names) <= 1 or total == "only":
        wide = 1
    lines = [" ".join(f"{each[field]:{wide}}" for field in asked) + (f" {path}" if path else "") + "\n" for each, path in every]
    return lines, [f"wc: {path}: {text}\n" for path, text in told], 1


def who_am_i():
    found, names = options("ugGnz", "user", "group", "groups", "name", "zero")
    asked = {option.strip("-")[0] if option != "--groups" else "G" for option, _ in found}
    which = asked & set("ugG")
    if names or len(which) != 1 or not which and "z" in asked:
        raise not_ours
    got, _ = records("id")
    first = next(each for each in got if each["primary"])
    groups = [first] + [each for each in got if not each["primary"]]
    wanted = [(first["user_id"], first.get("user"))] if "u" in which else [(each["group_id"], each.get("group")) for each in (groups if "G" in which else [first])]
    if "n" in asked and not all(word for _, word in wanted):
        raise not_ours
    zero = "z" in asked
    return [("\0" if zero else " ").join(word.decode() if "n" in asked else str(number) for number, word in wanted) + ("\0" if zero else "\n")], [], 1


def ls():
    found, names = options("1aAdlogGnikspFrtSucR", "all", "almost-all", "directory", "inode", "size", "reverse", "recursive", "time=", "full-time", "time-style=",
                           "block-size=", "group-directories-first", "no-group", "file-type", "indicator-style=", "zero")
    asked, style, field, order, unit, sizes, end = set(), "locale", "modified", "name", 1024, 1, "\n"
    for option, value in found:
        if option == "--time":
            field = {"atime": "accessed", "access": "accessed", "use": "accessed", "ctime": "changed", "status": "changed", "mtime": "modified", "modification": "modified",
                     "birth": "created", "creation": "created"}.get(value)
            if field is None:
                raise not_ours
        elif option == "--time-style":
            style = value
        elif option == "--block-size":
            unit = sizes = unit_of(value)
        elif option == "--indicator-style":
            asked.add({"none": "none", "slash": "p", "file-type": "file-type", "classify": "F"}.get(value) or "unknown")
        elif option == "--full-time":
            asked.add("l")
            style = "full-iso"
        elif option == "--zero":
            end = "\0"
        else:
            short = {"--all": "a", "--almost-all": "A", "--directory": "d", "--inode": "i", "--size": "s", "--reverse": "r", "--recursive": "R", "--no-group": "G"}
            asked.add(short.get(option, option.strip("-")))
        if option in ("-t", "-S"):
            order = option[1]
        if option in ("-u", "-c"):
            field = "accessed" if option == "-u" else "changed"
    if any(one in plain for one in ("TIME_STYLE", "LS_BLOCK_SIZE", "BLOCK_SIZE", "BLOCKSIZE")):
        raise not_ours
    long = bool(asked & set("logn"))
    if "unknown" in asked or "a" in asked and "A" in asked or {"none", "p", "file-type", "F"} & asked and len({"none", "p", "file-type", "F"} & asked) > 1:
        raise not_ours
    if field != "modified" and not long and order == "name":
        order = "t"
    forms = {"full-iso": "%Y-%m-%d %H:%M:%S.%N %z", "long-iso": "%Y-%m-%d %H:%M", "iso": None, "locale": None}
    if style not in forms and (not style.startswith("+") or "\n" in style or "%N" in style):
        raise not_ours

    def when(at):
        recent = time.time() - 31556952 // 2 < at / 10**9 <= time.time()
        if style in ("iso", "locale"):
            return clock(at, {"iso": ("%Y-%m-%d ", "%m-%d %H:%M"), "locale": ("%b %e  %Y", "%b %e %H:%M")}[style][recent])
        return clock(at, style[1:] if style.startswith("+") else forms[style])

    def sign(each):
        kind = each["type"].decode()
        if kind == "folder":
            return "/" if asked & {"p", "F", "file-type"} else ""
        if kind == "file":
            return "*" if "F" in asked and each["permissions"] & 0o111 else ""
        return {"link": "@", "pipe": "|", "socket": "="}.get(kind, "") if asked & {"F", "file-type"} else ""

    def in_order(rows):
        if "group-directories-first" in asked and any(each["type"] == b"link" for _, each in rows):
            raise not_ours
        rows = sorted(rows, key=lambda row: os.fsencode(row[0]))
        if order != "name":
            rows.sort(key=lambda row: -row[1][field if order == "t" else "size"])
        if "r" in asked:
            rows.sort(key=lambda row: os.fsencode(row[0]))
            if order != "name":
                rows.sort(key=lambda row: -row[1][field if order == "t" else "size"])
            rows.reverse()
        if "group-directories-first" in asked:
            rows.sort(key=lambda row: row[1]["type"] != b"folder")
        return rows

    def block(rows, with_a_total, beside=()):
        """`beside` are the folders behind the files: the columns are as wide as they need."""
        rows, table = in_order(rows), []
        for shown, each in [*rows, *beside]:
            row = [str(each["inode"])] if "i" in asked else []
            row += [str(parts(each["allocated"], unit))] if "s" in asked else []
            if long:
                user = os.fsdecode(each["user"]) if "user" in each and "n" not in asked else str(each["user_id"])
                group = os.fsdecode(each["group"]) if "group" in each and "n" not in asked else str(each["group_id"])
                if each["type"] in (b"character", b"block"):
                    raise not_ours
                row += [rights(each), str(each["links"])] + ([user] if "g" not in asked else []) + ([group] if not asked & {"o", "G"} else [])
                row += [str(parts(each["size"], sizes)), when(each[field])]
            if long and each["type"] == b"link":
                if asked & {"p", "F", "file-type"}:
                    raise not_ours
                table.append((row, f"{shown} -> {os.fsdecode(each['target'])}"))
            else:
                table.append((row, shown + sign(each)))
        wide = [max(len(row[at]) for row, _ in table) for at in range(len(table[0][0]))] if table else []
        first_word = ("i" in asked) + ("s" in asked) + 2
        words = range(first_word, first_word + ("g" not in asked) + (not asked & {"o", "G"})) if long else range(0)
        # A number in the place of a name stands at the right side.
        lines = [" ".join([row[at].ljust(wide[at]) if at in words and not row[at].isdigit() else row[at].rjust(wide[at]) for at in range(len(row))] + [shown]) + end for row, shown in table[:len(rows)]]
        if with_a_total and (long or "s" in asked):
            lines.insert(0, f"total {parts(sum(each['allocated'] for _, each in rows), unit)}{end}")
        return lines

    def inside(folder):
        got, told = records("ls", "--", folder)
        if any(path != folder for path, _ in told):
            # The original has the name of a file that it may not ask about. Our record has every field, or there is none.
            raise not_ours
        rows = [(os.fsdecode(each["name"]), each) for each in got if not each["hidden"] or asked & set("aA")]
        if "a" in asked:
            rows += [(one, records("stat", "--", f"{folder}/{one}")[0][0]) for one in (".", "..")]
        return rows, told

    told, single, folders = [], [], []
    for one in names or ["."]:
        got, wrong = records("stat", "--", one)
        told += wrong
        if not got:
            continue
        if "d" in asked:
            single.append((one, got[0]))
            continue
        if got[0]["type"] == b"link" and not long and not asked & {"F"}:
            # Our `ls` says what a link stands for: the record of the link itself, or the files of a folder.
            rows, wrong = records("ls", "--", one)
            told += wrong
            if len(rows) == 1 and os.fsdecode(rows[0]["path"]) == one:
                single.append((one, rows[0]))
            elif not wrong:
                folders.append((one, got[0]))
        elif got[0]["type"] == b"folder":
            folders.append((one, got[0]))
        else:
            single.append((one, got[0]))
    lines = block(single, False, folders) if single else []
    waits = [one for one, _ in in_order(folders)]
    heads = len(names) > 1 or "R" in asked
    while waits:
        folder = waits.pop(0)
        rows, wrong = inside(folder)
        told += wrong
        if heads:
            lines.append(("\n" if lines else "") + f"{folder}:\n")
        lines += block(rows, True) if not wrong else []
        if "R" in asked:
            waits[:0] = [f"{folder.rstrip('/')}/{shown}" for shown, each in in_order(rows) if each["type"] == b"folder" and shown not in (".", "..")]
    kind = {"Permission denied": "cannot open directory"}
    return lines, [f"ls: {kind.get(text, 'cannot access')} '{path}': {text}\n" for path, text in told], 2


commands = {"stat": stat, "du": du, "wc": wc, "id": who_am_i, "ls": ls}
# The same files in the plain words that our tool has, for a command that goes to the original.
in_plain_words = {"stat": [["--format=%n %s %b %i %d %h %u %g %U %G %a %A %F %X %Y %Z %W"]], "du": [["-B1"], ["-b"]], "wc": [[]],
                  "ls": [["-1A"], ["-lA", "--time-style=full-iso"]], "id": []}


def done_by_ours(what):
    """Does the command, writes down if the original gives the same, and gives the bytes of the two outputs and the exit code."""
    lines, told, code = commands[name]()
    text = "".join(lines).encode("utf-8", "surrogateescape")
    told = "".join(told).encode("utf-8", "surrogateescape")
    code = code if told else 0
    # A pipe stays a pipe for the original, because it writes other blanks for a file.
    beside_from = {"stdin": subprocess.DEVNULL}
    if hasattr(wc, "data"):
        beside_from = {"stdin": wc.data} if stat_mode.S_ISREG(os.fstat(0).st_mode) else {"input": wc.data.read()}
    beside = subprocess.run([name, *given], executable=original, capture_output=True, env=plain, **beside_from)
    fits = (beside.stdout, sorted(beside.stderr.splitlines()), beside.returncode) == (text, sorted(told.splitlines()), code)
    note(what, result="same" if fits else "different", **({} if fits else {
        "expected": [repr(beside.stdout[:600]), repr(beside.stderr[:300]), beside.returncode], "got": [repr(text[:600]), repr(told[:300]), code]}))
    return text, told, code


try:
    text, told, code = done_by_ours("ours")
except not_ours:
    note("original")
    words, given_here = [], given
    for one in given:
        # The whole system is no folder for a test.
        if not one.startswith("-") and os.path.lexists(one) and os.path.realpath(one) != "/":
            words.append(one)
    # A test that counts the calls of the system wants only the ones of the original.
    with open("/proc/self/status") as status:
        is_watched = "TracerPid:\t0\n" not in status.read()
    for form in in_plain_words[name] if words and not is_watched else []:
        given = [*form, "--", *words]
        try:
            done_by_ours("the same files")
        except not_ours:
            pass
    if hasattr(wc, "data"):
        os.dup2(wc.data.fileno(), 0)
    for one in (signal.SIGPIPE, signal.SIGXFSZ):
        signal.signal(one, signal.SIG_DFL)
    os.execve(original, [name, *given_here], plain)

sys.stderr.buffer.write(told)
sys.stderr.buffer.flush()
try:
    sys.stdout.buffer.write(text)
    sys.stdout.buffer.flush()
except BrokenPipeError:
    os._exit(141)
except OSError as wrong:
    sys.stderr.write(f"{name}: write error: {wrong.strerror}\n")
    os._exit(code or 1)
os._exit(code)
