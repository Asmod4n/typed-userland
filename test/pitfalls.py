"""The mistakes that the old tools had in their history. Each test tries one of them on the tools in sys.argv[1]."""
import ctypes
import json
import os
import re
import signal
import socket
import subprocess
import sys
import tempfile
import threading
import time

tools, here = os.path.abspath(sys.argv[1]), os.path.dirname(os.path.abspath(__file__))
work = tempfile.mkdtemp()
typed = dict(os.environ, TYPED_PIPE="edn", GIT_CONFIG_NOSYSTEM="1", HOME=work)
typed.pop("TZ", None)
faults = []


def told(name, expected, got):
    if expected == got:
        print(f"ok    {name}")
    else:
        print(f"FAULT {name}\nexpected: {expected}\ngot:      {got}")
        faults.append(name)


def left_out(name, why):
    print(f"left out: {name}: {why}")


def run(*command, limit=60, **more):
    more.setdefault("env", typed)
    return subprocess.run([f"{tools}/{command[0]}", *command[1:]], capture_output=True, timeout=limit, **more)


def records(done):
    return [line for line in done.stdout.decode(errors="replace").splitlines() if "undefined" not in line]


def field(name, record):
    found = re.search(rf'"{name}": (IP\'[^\']*\'|h?\'[^\']*\'|"[^"]*"|\[[^\]]*\]|[^,}})]+)', record)
    return found.group(1) if found else None


def git(*words, **more):
    base = ["/usr/bin/git", "-C", repository, "-c", "user.name=Ann", "-c", "user.email=ann@example.org"]
    return subprocess.run([*base, *words], capture_output=True, env=dict(typed, TYPED_PIPE=""), **more)


# find, du: paths longer than PATH_MAX, more folders than files that may be open
deep = f"{work}/deep"
os.mkdir(deep)
folder = os.open(deep, os.O_RDONLY)
for _ in range(60):
    os.mkdir("n" * 200, dir_fd=folder)
    os.mkdir("z", dir_fd=folder)
    below = os.open("n" * 200, os.O_RDONLY, dir_fd=folder)
    os.close(folder)
    folder = below
os.close(folder)
few = {"preexec_fn": lambda: __import__("resource").setrlimit(__import__("resource").RLIMIT_NOFILE, (50, 50))}
done = run("find", deep, **few)
told("find: a path of 12000 bytes, with 50 files that may be open", (0, 121, 121),
     (done.returncode, len(records(done)), len(set(records(done)))))
done = run("du", deep, **few)
told("du: the same", (0, 121), (done.returncode, len(records(done))))

# find: a folder that somebody changes for a link while the walk runs
os.makedirs(f"{work}/race/a/b")
os.makedirs(f"{work}/secret/b")
open(f"{work}/secret/b/not for you", "w").close()
stop = threading.Event()


def change():
    while not stop.is_set():
        os.rename(f"{work}/race/a", f"{work}/race/c")
        os.symlink("../secret", f"{work}/race/a")
        os.unlink(f"{work}/race/a")
        os.rename(f"{work}/race/c", f"{work}/race/a")


other = threading.Thread(target=change)
other.start()
seen = any(b"not for you" in run("find", f"{work}/race").stdout for _ in range(150))
stop.set()
other.join()
told("find: never goes through a link that comes in between", False, seen)

# du: a file as the root, and a root below another one
os.makedirs(f"{work}/du/e")
with open(f"{work}/du/e/f", "w") as file:
    file.write("four")
told("du: a file", ["4"], [field("size", each) for each in records(run("du", f"{work}/du/e/f"))])
told("du: a folder below another one counts once", 2, len(records(run("du", f"{work}/du", f"{work}/du/e"))))

# ls: a time that 64 bits of nanoseconds do not hold
open(f"{work}/late", "w").close()
os.utime(f"{work}/late", (0, 9000000000 + 1500000000))
if os.stat(f"{work}/late").st_mtime > 10**10:
    done = run("stat", f"{work}/late")
    told("stat: a time that does not fit is an error, and the record is there", (2, 1, None, True),
         (done.returncode, len(records(done)), field("modified", records(done)[0]), b"1678" in done.stderr))
else:
    left_out("ls: a time that does not fit", "this file system does not hold it")

# env: no `=`, and nothing behind it
read, write = os.pipe()
child = os.fork()
if child == 0:
    os.dup2(write, 1)
    libc = ctypes.CDLL(None)
    program = f"{tools}/env".encode()
    libc.execve(program, (ctypes.c_char_p * 2)(program, None),
                (ctypes.c_char_p * 4)(b"TYPED_PIPE=edn", b"NOTHING", b"EMPTY=", None))
    os._exit(1)
os.close(write)
with os.fdopen(read) as output:
    lines = output.read().splitlines()
os.waitpid(child, 0)
told("env: an entry with no = has no value", [None, "''"],
     [field("value", each) for each in lines if "NOTHING" in each or "EMPTY" in each])

# date: TZ in each of its forms, against the original
for zone in ["", ":Europe/Berlin", "Europe/Berlin", "CET-1CEST", "<+03>-3", "UTC", "America/New_York"]:
    given = dict(typed, TZ=zone)
    record = records(run("date", env=given))[0]
    whole = int(field("offset_seconds", record))
    original = subprocess.run(["/usr/bin/date", "+%z %Z"], capture_output=True, text=True, env=given).stdout.strip()
    sign = "-" if whole < 0 else "+"
    text = f"{sign}{abs(whole) // 3600:02}{abs(whole) % 3600 // 60:02} " + field("abbreviation", record).strip('"')
    told(f"date: TZ={zone!r}", original, text)
told("date: a zone that nobody knows is an error", 2, run("date", env=dict(typed, TZ="Nowhere/Else")).returncode)

# git: the settings of the user, and a merge that failed
repository = f"{work}/repository"
subprocess.run(["/usr/bin/git", "init", "-q", "-b", "main", repository], check=True, env=typed)
for name, text in [("a", "1\n" * 30), ("b", "2\n")]:
    with open(f"{repository}/{name}", "w") as file:
        file.write(text)
git("add", ".")
git("commit", "-qm", "first")
git("stash", "list")
with open(f"{repository}/b", "w") as file:
    file.write("3\n")
git("stash")
git("mv", "a", "c")
open(f"{repository}/new", "w").close()


def state():
    done = run("git", "-C", repository, "status")
    return done.returncode, sorted((field("path", e), field("staged", e), field("unstaged", e)) for e in records(done))


expected = (0, [("'c'", '"renamed"', '"unchanged"'), ("'new'", '"unchanged"', '"untracked"')])
told("git status: as it is", expected, state())
program = f"{work}/monitor"
with open(program, "w") as file:
    file.write(f"#!/bin/sh\necho ran > {work}/ran\n")
os.chmod(program, 0o755)
for setting in ["status.showUntrackedFiles=no", "status.showStash=true", "status.renames=false", "status.branch=true",
                "status.short=true", "diff.ignoreSubmodules=all", f"core.fsmonitor={program}", "color.ui=always",
                "status.relativePaths=false", "core.quotePath=true"]:
    name, value = setting.split("=")
    git("config", name, value)
    os.path.exists(f"{work}/ran") and os.unlink(f"{work}/ran")
    told(f"git status: {name} of the user changes nothing", expected, state())
    told(f"git status: {name} starts no program", False, os.path.exists(f"{work}/ran"))
    git("config", "--unset", name)
os.utime(f"{repository}/b")
before = os.stat(f"{repository}/.git/index").st_ino
state()
told("git status: writes nothing", before, os.stat(f"{repository}/.git/index").st_ino)
plain = [field("refs", each) for each in records(run("git", "-C", repository, "log"))]
for setting in ["log.excludeDecoration=refs/heads/*", "log.showSignature=true", "log.follow=true", "log.decorate=no",
                "log.mailmap=false", "log.showRoot=false", "log.date=raw", "format.pretty=oneline"]:
    name, value = setting.split("=")
    git("config", name, value)
    told(f"git log: {name} of the user changes nothing", plain,
         [field("refs", each) for each in records(run("git", "-C", repository, "log"))])
    git("config", "--unset", name)
told("git log: the names of a commit", ['["HEAD -> main"]'], plain)
git("reset", "-q", "--hard")
git("checkout", "-q", "-b", "side")
for branch, text in [("side", "s"), ("main", "m")]:
    git("checkout", "-q", branch)
    with open(f"{repository}/n", "w") as file:
        file.write(text)
    git("add", "n")
    git("commit", "-qm", branch)
git("merge", "side")
told("git status: a file that both sides added is no added file", (0, [("'n'", '"unmerged"', '"unmerged"')]),
     (0, [each for each in state()[1] if each[0] == "'n'"]))

# lsof, ps: a deleted file, and one whose name says it
real, gone = f"{work}/real (deleted)", f"{work}/gone"
first, second = open(real, "w"), open(gone, "w")
os.unlink(gone)
mine = [each for each in records(run("lsof")) if field("process", each) == str(os.getpid())]
told("lsof: a file with the name `real (deleted)`", [(f"'{real}'", "false")],
     [(field("target", e), field("deleted", e)) for e in mine if "real" in (field("target", e) or "")])
told("lsof: a deleted file", [(f"'{gone}'", "true")],
     [(field("target", e), field("deleted", e)) for e in mine if (field("target", e) or "") == f"'{gone}'"])
program = f"{work}/sleeper"
subprocess.run(["cp", "/usr/bin/sleep", program], check=True)
sleeper = subprocess.Popen([program, "30"])
time.sleep(0.2)
os.unlink(program)
of_it = [each for each in records(run("ps")) if field("id", each) == str(sleeper.pid)]
told("ps: a deleted executable", [(f"'{program}'", "true")],
     [(field("executable", e), field("executable_deleted", e)) for e in of_it])
sleeper.kill()
sleeper.wait()

# lsof, ss, ps: the first thread has ended, and another one goes on
listener = subprocess.Popen(
    [sys.executable, "-c", "import ctypes,socket,threading,time\n"
     "s=socket.create_server(('127.0.0.1',0)); print(s.getsockname()[1],flush=True)\n"
     "t=threading.Thread(target=time.sleep,args=(30,)); t.start()\n"
     "ctypes.PyDLL(None).pthread_exit(None)"], stdout=subprocess.PIPE, text=True)
port = listener.stdout.readline().strip()
for _ in range(100):
    with open(f"/proc/{listener.pid}/stat") as file:
        if file.read().rsplit(")", 1)[1].split()[0] == "Z":
            break
    time.sleep(0.02)
else:
    left_out("a first thread that has ended", "it did not end")
told("lsof: a process without its first thread", True,
     any(field("process", each) == str(listener.pid) and "socket" in each for each in records(run("lsof"))))
told("ss: a process without its first thread", True,
     any(field("local_port", each) == port and f'"id": {listener.pid},' in each for each in records(run("ss"))))
told("ps: a process without its first thread has its arguments", True,
     any(field("id", e) == str(listener.pid) and "pthread_exit" in e for e in records(run("ps"))))
listener.kill()
listener.wait()

# ps, lsof: processes that come and go
stop.clear()


def start_and_end():
    while not stop.is_set():
        subprocess.run(["/usr/bin/true"], check=False)


others = [threading.Thread(target=start_and_end) for _ in range(4)]
for each in others:
    each.start()
codes = {run(tool).returncode for tool in ["ps", "lsof", "ss"] * 8}
stop.set()
for each in others:
    each.join()
told("ps, lsof, ss: processes that end in between are no error", {0}, codes)

# ss: nobody owns a connection that waits for its end
server = socket.create_server(("127.0.0.1", 0))
client = socket.create_connection(server.getsockname())
accepted, _ = server.accept()
client.close()
accepted.close()
time.sleep(0.1)
waiting = [each for each in records(run("ss")) if field("state", each) == '"time-wait"']
told("ss: a connection in time-wait has no user", (True, {None}),
     (bool(waiting), {field("user_id", each) for each in waiting}))

# A pipe: small pieces, and one that does not wait
whole = run("ls", "/usr/bin", env=dict(typed, TYPED_PIPE="cbor")).stdout
off = dict(typed)
del off["TYPED_PIPE"]
expected = run("wc", input=whole, env=off).stdout


def in_pieces(sizes, waits):
    read, write = os.pipe()
    os.set_blocking(read, waits)
    reader = subprocess.Popen([f"{tools}/wc"], stdin=read, stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=off)
    os.close(read)
    place = 0
    for size in sizes:
        os.write(write, whole[place:place + size])
        place += size
        time.sleep(0.05)
    with os.fdopen(write, "wb") as rest:
        rest.write(whole[place:])
    return reader.communicate(timeout=20)[0]


told("wc: a tag that comes in pieces", [expected] * 3, [in_pieces(each, True) for each in ([1], [2], [1, 1, 1])])
told("wc: a pipe that does not wait", expected, in_pieces([1, 100], False))
told("wc: a text that starts as the tag does", [b"0", b"1", b"3"], run("wc", input=b"557", env=off).stdout.split())
read, write = os.pipe()
os.set_blocking(write, False)
writer = subprocess.Popen([f"{tools}/ls", "/usr/bin"], stdout=write, env=dict(typed, TYPED_PIPE="cbor"))
os.close(write)
time.sleep(0.5)
with os.fdopen(read, "rb") as output:
    came = output.read()
told("ls: into a pipe that does not wait", (0, len(whole)), (writer.wait(), len(came)))

# df: covered mounts, names, and a server that is gone. In a folder of mounts of its own.
if os.geteuid() == 0:
    script = f"""
mount --make-rprivate / 2>/dev/null
mkdir -p '{work}/m/under it' {work}/m/dead
mount -t tmpfs -o size=1m '' '{work}/m/under it' || exit 77
mount -t tmpfs -o size=2m over '{work}/m/under it' || exit 77
{tools}/df > {work}/df.1; echo $? >> {work}/df.1
{sys.executable} {here}/dead_mount.py {work}/m/dead 8 > {work}/ready &
for i in 1 2 3 4 5 6 7 8 9 10; do test -s {work}/ready && break; sleep 0.1; done
test -s {work}/ready || exit 0
{tools}/df 2> {work}/df.err | cat > {work}/df.2
timeout 3 {tools}/findmnt > {work}/findmnt; echo $? >> {work}/findmnt
"""
    begin = time.monotonic()
    done = subprocess.run(["unshare", "-m", "sh", "-c", script], env=typed, capture_output=True, timeout=60)
    passed = time.monotonic() - begin
    if done.returncode not in (0, 77) or not os.path.exists(f"{work}/df.1"):
        left_out("df", f"no mounts here: {done.stderr}")
    else:
        with open(f"{work}/df.1") as file:
            *lines, code = file.read().splitlines()
        told("df: a covered mount has no sizes and is no error",
             ("0", [("''", "true", None), ("'over'", "false", "2097152")]),
             (code, [(field("source", e), field("covered", e), field("size", e)) for e in lines if "under it" in e]))
        if os.path.exists(f"{work}/df.2"):
            with open(f"{work}/df.2") as file:
                after = file.read().splitlines()
            with open(f"{work}/df.err") as file:
                told("df: a server that is gone is an error", True, "does not answer" in file.read())
            told("df: every other mount keeps its record", len(lines) + 1, len(after))
            told("df: the other mounts keep their sizes", ["2097152"],
                 [field("size", e) for e in after if "'over'" in e])
            with open(f"{work}/findmnt") as file:
                told("findmnt: a server that is gone", "0", file.read().splitlines()[-1])
        else:
            left_out("df: a server that is gone", "no FUSE here")
else:
    left_out("df: covered mounts and a server that is gone", "for root only")

sys.exit(1 if faults else 0)
