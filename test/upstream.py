"""The test suite of coreutils judges our tools. sys.argv[1] is the folder with the tools.

It fetches the source of coreutils, takes only its tests, and runs the ones of ls, stat, du, wc and id two times: with the
programs of the system, and with the test mode (as_the_original.py), which does each command with our tool. A fault is a test
that only the first run passes, or a single command whose output is not the one of the original."""
import collections
import concurrent.futures
import glob
import hashlib
import io
import json
import os
import shutil
import signal
import subprocess
import sys
import tarfile
import tempfile
import urllib.request

version, digest = "9.4", "ea613a4cf44612326e917201bbbcdfbd301de21ffc3b59b6e5c07e040b275e52"
if os.geteuid() != 0:
    sys.exit("upstream.py needs root, because it runs the tests as the user `nobody`")
tools = os.path.abspath(sys.argv[1])
here = os.path.dirname(os.path.abspath(__file__))
ours = ("ls", "stat", "du", "wc", "id")

archive = f"{tools}/coreutils-{version}.tar.xz"
if not os.path.exists(archive):
    with urllib.request.urlopen(f"https://ftp.gnu.org/gnu/coreutils/coreutils-{version}.tar.xz", timeout=60) as source:
        data = source.read()
else:
    with open(archive, "rb") as file:
        data = file.read()
if hashlib.sha256(data).hexdigest() != digest:
    sys.exit(f"{archive} is not the source of coreutils {version}")
if not os.path.exists(archive):
    with open(archive, "wb") as file:
        file.write(data)

# The tests run as `nobody`, because many of them are no tests for root. So all of it stands where nobody can read it.
work = tempfile.mkdtemp(prefix="upstream-", dir="/var/tmp")
os.chmod(work, 0o755)
with tarfile.open(fileobj=io.BytesIO(data)) as source:
    wanted = [each for each in source if "/tests/" in each.name or each.name.endswith("/init.cfg")]
    source.extractall(work, wanted, filter="data")
suite, log = f"{work}/coreutils-{version}", f"{work}/log"
os.mkdir(f"{work}/mode")
for one in ("as_the_original.py", "edn.py"):
    shutil.copy(f"{here}/{one}", f"{work}/mode")
os.chmod(f"{work}/mode/as_the_original.py", 0o755)
os.mkdir(f"{work}/tools")
shutil.copy(os.path.realpath(f"{tools}/ls"), f"{work}/tools/typed-userland")
for one in ours:
    os.symlink("typed-userland", f"{work}/tools/{one}")

# The program `getlimits` is a part of the build of coreutils.
most = {"INT": 2**31 - 1, "LONG": 2**63 - 1, "INTMAX": 2**63 - 1, "SSIZE": 2**63 - 1, "OFF_T": 2**63 - 1, "TIME_T": 2**63 - 1, "UINTMAX": 2**64 - 1,
        "SIZE": 2**64 - 1, "ULONG": 2**64 - 1, "UINT": 2**32 - 1, "UID_T": 2**32 - 1, "GID_T": 2**32 - 1}
limits = "".join(f"echo {kind}_MAX={value} {kind}_OFLOW={value + 1}\n" for kind, value in most.items())
for side in ("original", "ours"):
    os.makedirs(f"{work}/{side}/src")
    with open(f"{work}/{side}/src/getlimits", "w") as file:
        file.write("#!/bin/sh\n" + limits)
    os.chmod(file.name, 0o755)
    for one in ours if side == "ours" else ():
        os.symlink(f"{work}/mode/as_the_original.py", f"{work}/{side}/src/{one}")
    open(f"{work}/{side}/config.h", "w").close()
open(log, "w").close()
os.chown(log, 65534, 65534)


def run(job):
    side, test = job
    short = os.path.relpath(test, f"{suite}/tests").replace("/", "-")
    folder = f"{work}/{side}/{short}"
    os.mkdir(folder, 0o755)
    os.chown(folder, 65534, 65534)
    here = {
        "PATH": f"{work}/{side}/src:/usr/bin:/bin", "HOME": folder, "TMPDIR": folder, "srcdir": suite, "top_srcdir": suite, "abs_srcdir": suite, "abs_top_srcdir": suite,
        "abs_top_builddir": f"{work}/{side}", "CONFIG_HEADER": f"{work}/{side}/config.h", "VERSION": version, "PACKAGE_VERSION": version,
        "built_programs": " ".join(os.listdir("/usr/bin")), "LOCALE_FR": "none", "LOCALE_FR_UTF8": "none", "fail": "0", "host_os": "linux-gnu",
        "host_triplet": "x86_64-pc-linux-gnu", "CU_TEST_NAME": short, "AWK": "awk", "EGREP": "grep -E", "PERL": "perl", "SHELL": "/bin/sh", "LC_ALL": "C", "LANGUAGE": "C",
        "TYPED_TEST": short, "TYPED_TOOLS": f"{work}/tools", "TYPED_LOG": log}
    command = ["sh", test] if test.endswith(".sh") else ["perl", "-w", f"-I{suite}/tests", "-MCuSkip", "-MCoreutils", f"-MCuTmpdir qw({short})", test]
    did = subprocess.Popen(["setpriv", "--reuid=65534", "--regid=65534", "--clear-groups", "sh", "-c", 'exec "$@" 9>&2', "sh", *command], env=here, cwd=folder,
                           stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, start_new_session=True)
    try:
        return (did.communicate(timeout=50)[0].decode(errors="replace"), did.returncode)[::-1]
    except subprocess.TimeoutExpired:
        os.killpg(did.pid, signal.SIGKILL)
        did.communicate()
        return "no end", ""


# The tests `stat-free-*` count the calls of the system, and the test mode has some of its own.
tests = sorted(each for one in ours for each in glob.glob(f"{suite}/tests/{one}/*") if each.endswith((".sh", ".pl")) and "stat-free" not in each) + [f"{suite}/tests/misc/time-style.sh"]
with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as several:
    jobs = [(side, test) for test in tests for side in ("original", "ours")]
    results = dict(zip(jobs, several.map(run, jobs)))

with open(log) as file:
    # `ls -d` of the folder of the test is a step of the suite itself, in each test.
    calls = [each for each in map(json.loads, file) if not (each["command"] == "ls" and each["given"][:1] in (["-d"], ["-dgo"]))]
faults, count = [], collections.Counter()
with_ours = {each["test"] for each in calls if each["what"] == "ours"}
for test in tests:
    short = os.path.relpath(test, f"{suite}/tests").replace("/", "-")
    (base, _), (mode, told) = results["original", test], results["ours", test]
    if base != 0:
        count["no test here, also with the original"] += 1
    elif mode != 0:
        faults.append(short)
        print(f"FAULT {short}: {mode}\n{told[-1500:] if '-v' in sys.argv else ''}", end="")
    else:
        count["passed with our tools" if short in with_ours else "passed, all of it by the original"] += 1
seen = set()
for each in calls:
    if each["what"] == "crash":
        faults.append(each["test"])
        print(f"FAULT {each['test']}: {each['ours']} ended with {each['code']}: {each['told']}")
    shape = json.dumps([each["tool"], each["given"], each.get("expected")])
    if each.get("result") == "different" and shape not in seen:
        seen.add(shape)
        faults.append(each["test"])
        print(f"FAULT {each['test']}: {each['command']} {each['given']}\n      expected {each['expected']}\n      got      {each['got']}"[:1500])
print(f"coreutils {version}: {len(tests)} tests;", "; ".join(f"{number} {what}" for what, number in count.items()))
for one in ours:
    did = collections.Counter(each["what"] for each in calls if each["tool"] == one)
    print(f"  {one}: {did['ours']} commands by our tool, {did['original']} given to the original, {did['the same files']} on their files")
for one in ours:
    if not any(each["tool"] == one and each["what"] == "ours" for each in calls):
        faults.append(one)
        print(f"FAULT no command went to our {one}")
if "-k" in sys.argv:
    print(work)
else:
    shutil.rmtree(work)
sys.exit(bool(faults))
