"""What has to hold for safety, and what no old command can say. sys.argv[1] is the folder with the tools.

One check for each promise. What a tool gives is in same.py, against the old command."""
import concurrent.futures
import os
import random
import shutil
import subprocess
import sys
import tempfile
import threading
import time

tools = os.path.abspath(sys.argv[1])
work = tempfile.mkdtemp()
plain = {name: value for name, value in os.environ.items() if not name.startswith("TYPED_")}
faults = 0


def run(*command, give=b"", form="cbor", **more):
    env = dict(plain, **({"TYPED_PIPE": form} if form else {}), **more.pop("with_", {}))
    return subprocess.run([f"{tools}/{command[0]}", *command[1:]], input=give, capture_output=True, env=env, timeout=60, **more)


def values(field, done):
    return run("values", field, give=done.stdout).stdout.split(b"\0")[:-1]


def holds(promise, wrong):
    """`wrong` is the list of what breaks the promise."""
    global faults
    wrong = list(wrong)
    faults += bool(wrong)
    print(f"{'FAULT' if wrong else 'ok   '} {promise}", *(f"\n      {each!r}"[:300] for each in wrong[:5]))


# ---- Secrets

secret = "Zq9hunter2"
with_a_secret = {"MYSQL_PWD": secret, "API_TOKEN": secret}
# This program only waits, and its arguments are the ones of curl and of mysql.
waiting = [subprocess.Popen([name, "-c", "import time; time.sleep(60)", *words], executable=sys.executable, stderr=subprocess.DEVNULL) for name, words in (
    ("curl", ["-u", "bob:" + secret]), ("mysql", ["-p" + secret]), ("unknown", ["--api-token", secret, "--db.password=" + secret]))]
time.sleep(0.3)
commands = [["ps"], ["env"], ["printenv"], ["tuql", "SELECT", "ALL", "FROM", "env"], ["tuql", "SELECT", "ALL", "FROM", "ps"]]
holds("a secret comes out only with --secrets", [(command, form) for command in commands for form in ("cbor", "edn")
      if secret.encode() in run(*command, form=form, with_=with_a_secret).stdout])
# Without this the check above would hold for a tool that gives nothing.
holds("with --secrets it comes", [command for command in commands[:3] if secret.encode() not in run(*command, "--secrets", form="edn", with_=with_a_secret).stdout
      and secret.encode().hex().encode() not in run(*command, "--secrets", form="edn", with_=with_a_secret).stdout])
for each in waiting:
    each.kill()
    each.wait()


# ---- SQL

mine = os.path.join(work, "made by sql")
forbidden = [
    f"attach '{mine}' as x", f"vacuum into '{mine}'", "pragma temp_store", "insert into ps values (1)", "delete from ps", "update ps set id = 1", "drop table ps",
    "create table x(a)", "select id from ps; select 1", "select id into x from ps", "select * from sqlite_master", "select * from pragma_database_list",
    "select load_extension('x')", "select readfile('/etc/passwd')", f"select writefile('{mine}', 'x')",
    "with recursive c(x) as (select 1 union all select x + 1 from c) select x from c", f"select * from run('git log --output={mine}')",
    "select * from run('git status')", "select * from run('sh -c id')", "select * from run('ps; id')", "select * from run('ls $(id)')", "select * from run('systemctl stop x')",
    "select * from run('journalctl --vacuum-size=1')", "select * from run('ip link set lo down')", "select * from run('ip netns exec x id')",
    "select * from run('find . -delete')", "select * from run('date -s 2020-01-01')", "select * from run('/bin/ls')",
    'select * from "rm x"', "select id from ps where id > ?", "select id from ps where id > :x"]
holds("one text of SQL only reads, and starts only what is in the list", [each for each in forbidden if run("tuql", each).returncode != 2])
holds("SQL writes no file", [mine] if os.path.exists(mine) else [])

odd = ["x' or '1'='1", "x or 1=1", "a' ; drop table x --", "AND", "OR", "LIMIT", "NULL", ":0", "?", "$x", "(", "--", "name", "5", "true", ",LIMIT x", "a%", "a_b", "\\"]
records = ("\n".join('{"name": "%s"}' % each.replace("\\", "\\\\") for each in [*odd, "other"])).encode()
holds("a value from a variable never becomes a part of the language", [
    (each, how) for each in odd for how in (["where", "name", "EQ", each], ["where", "name", "EQ", "none", "OR", "EQ", each], ["tuql", "SELECT", "name", "WHERE", "name", "EQ", each])
    if values("name", run(*how, give=records)) != [each.encode()]])
holds("what is no name of a field is refused where a field stands", [
    (each, how) for each in ("1=1 or name", "name or 1=1", "name' or 1=1 --", "(name", "size,1", "LIMIT") for how in (
        ["where", each, "EQ", "x"], ["tuql", "SELECT", each], ["tuql", "SELECT", "name", "ORDER", "BY", each], ["tuql", "SELECT", "name", "LIMIT", each])
    if run(*how, give=records).returncode != 2])
folders = ["LIMIT", "WHERE", "JOIN", ",x", "it's \"one\""]
for each in folders:
    os.makedirs(f"{work}/folders/{each}")
    open(f"{work}/folders/{each}/in {each}", "w").close()
holds("a folder from a variable is a folder, behind a comma", [
    each for each in folders if values("name", run("tuql", "SELECT", "name", "FROM", "ls", f",{each}", cwd=f"{work}/folders")) != [f"in {each}".encode()]])


# ---- What comes in is never trusted

os.mkdir(f"{work}/files")
for name in (b"five", b"\xff\x1b[31m", b"new\nline"):
    open(os.path.join(f"{work}/files".encode(), name), "w").close()
whole = run("ls", f"{work}/files").stdout
chance = random.Random(1)
broken = [whole[:at] for at in range(1, len(whole), 9)]
for _ in range(300):
    at = chance.randrange(len(whole))
    broken.append(whole[:at] + bytes([chance.randrange(256)]) + whole[at + 1:])


def ends_badly(one):
    data, command = one
    code = run(*command, give=data).returncode
    return (command, code, data.hex()) if code not in (0, 2) else None


with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as several:
    tried = several.map(ends_badly, [(data, command) for data in broken for command in (
        ["show", "--raw"], ["where", "size", "GE", "0"], ["tuql", "SELECT", "name", "size"], ["sort", "size"])])
holds("broken records end in an error and not in a crash", [each for each in tried if each])
holds("records that end in the middle are an error", [at for at in (len(whole) - 1, len(whole) // 2) if run("where", "size", "GE", "0", give=whole[:at]).returncode != 2])
holds("no name of a file can send commands to the terminal", [each for each in (["show", "name"], ["show", "--raw"], ["show"])
      if b"\x1b" in run(*each, give=whole).stdout])
holds("a wrong name of a field is an error and no empty answer", [each for each in (["where", "sise", "GT", "0"], ["sort", "sise"], ["tuql", "SELECT", "sise"])
      if run(*each, give=whole).returncode != 2])
with open("/dev/full", "wb") as full:
    holds("an output that fails is an error", [each for each in ("ls", "ps", "env") if subprocess.run(
        [f"{tools}/{each}"], stdout=full, stderr=subprocess.DEVNULL, env=dict(plain, TYPED_PIPE="cbor")).returncode == 0])


# ---- Nobody else gets a program started or a folder read

repository, program, ran = f"{work}/repository", f"{work}/program", f"{work}/ran"
with open(program, "w") as file:
    file.write(f"#!/bin/sh\ntouch {ran}\n")
os.chmod(program, 0o755)
subprocess.run(["/usr/bin/git", "init", "-q", repository], env=plain)
open(f"{repository}/file", "w").close()
for name in ("core.fsmonitor", "core.pager", "diff.external", "core.hooksPath"):
    subprocess.run(["/usr/bin/git", "-C", repository, "config", name, program], env=plain)
run("git", "-C", repository, "status")
run("git", "-C", repository, "log")
holds("the settings of a repository start no program", [ran] if os.path.exists(ran) else [])
for shell in ("zsh", "fish"):
    for line in (f"ls $(touch {ran}) | wh", f"ls | where `touch {ran}` ", f"tuql SELECT name FROM {program} "):
        run("typed-userland", "complete", shell, give=f"ls where tuql\n{line}".encode(), form=None)
holds("the Tab key runs nothing of the line", [ran] if os.path.exists(ran) else [])

os.makedirs(f"{work}/race/a/b")
os.makedirs(f"{work}/other/b")
open(f"{work}/other/b/not for you", "w").close()
stop = threading.Event()


def change():
    while not stop.is_set():
        os.rename(f"{work}/race/a", f"{work}/race/c")
        os.symlink("../other", f"{work}/race/a")
        os.unlink(f"{work}/race/a")
        os.rename(f"{work}/race/c", f"{work}/race/a")


changer = threading.Thread(target=change)
changer.start()
holds("find never goes through a link that comes in between", ["it did" for _ in range(150) if b"not for you" in run("find", f"{work}/race").stdout])
stop.set()
changer.join()

shutil.rmtree(work)
sys.exit(bool(faults))
