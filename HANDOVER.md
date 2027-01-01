# Handover, 2026-12-31

For the Claude Code session that takes over. `README.md` says what the program is, `PLAN.md` holds the decisions of the owner.

## First steps

1. Unpack the archive. Its folder `typed-userland` is the content of the repository `Asmod4n/typed-userland`, which is there and empty.
2. Commit and push it as it is, on one branch for development. No pull requests.
3. Get lightning-cbor (`Asmod4n/lightning-cbor`, branch `dev`) next to it. The last state that was used is 5653011. Do not change that
   repository from here: report a fault to the owner.
4. Build and test. It needs GCC 16, CMake, Ninja, SQLite (`libsqlite3-dev`) and simdutf (`libsimdutf-dev`):

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++-16 \
      -DLIGHTNING_CBOR_DIR=../lightning-cbor "-DCMAKE_EXE_LINKER_FLAGS=-static-libstdc++ -static-libgcc"
cmake --build build
python3 test/same.py build
python3 test/safe.py build
python3 test/upstream.py build   # as root, and with a network the first time
```

Do not put `build` into PATH for the tests: they use the plain `tail`, `sort` and so on.

## State

The program builds with GCC 16.0.1 and lightning-cbor 5653011, and the tests are green in the build `Release` and with the sanitizers:
`test/same.py` compares each tool with the old command, `test/safe.py` has one check for each promise of safety,
and `test/upstream.py` runs the test suite of coreutils with our ls, stat, du, wc and id behind the old commands. All records go through `cbor::schema` (`PLAN.md` says how). There are tests
for the tags of the formats, and for `lsof`, `vmstat`, `lspci`, `lsusb` and `lsmod`. For the last three, the build makes a second program,
`typed-userland-with-test-system`, which reads the folder `test-system` of the build in the place of `/sys`.

A name or a text that is no UTF-8, such as the subject of an old commit, went out as a text string, and the next tool refused
all records. It now goes out as a byte string. The check is `simdutf::validate_utf8`, so the build needs simdutf always.

## Next steps

1. `ps` was measured: 5.1 ms for 84 processes and 157 threads.
   `where` with SQL takes 13 to 20 ms more than the form with three words, and every tool starts as fast as before (1.4 ms).
   `src/sql.cpp` is the one file that calls SQLite. Each column has a collation of its own, which compares by the kind of the field.
2. clang-tidy 23 finds no fault (`test/clang_tidy.sh`). Run the check with Safe C++ (`safec++ -fsyntax-only`, see `test/safe_cxx.sh` in lightning-cbor).
3. The session works with these tools itself. What it needs often and what has no typed tool yet comes next.

## Rules of the owner that decide most questions

- Safety first, then speed. A wrong use does not compile. No cast that the compiler cannot prove, no pointer step, no bounds check
  and no C function by hand. `src/platform.cpp` is the one file that calls the system, and `src/sql.cpp` the one that calls SQLite.
- What the standard library or lightning-cbor has is not built again. Each check exists once.
- A statement about speed comes from a measurement.
- The owner decides a design, a name with no source, and a question of safety.
- A source gives everything that is cheap to get. The receiver chooses.
- The value of a secret never comes out without `--secrets`. The key decides, and nobody looks into the value.
- For the list of the secrets, never read the source of a foreign program: only its tests, its README, its help and its public
  documentation. The owner has not started this list yet.
- `cat`, `grep`, `sed` and `awk` stay as they are: `cat` is for plain text only. No regular expressions, no work on URLs, no modules for a shell.

## Known gaps

- `systemctl` was never tested, because the test system ran no systemd.
- The entries for curl and mysql in `data/secrets.edn` are not checked against the documentation of these programs.
- An original that works for a tool, such as git, writes its errors as text. A record with its exit code follows.
- The text of a message in the journal is shown as it is, also with a password in it.
- There is no license file. The owner has talked about GPL or LGPL. lightning-cbor is under Apache 2.0, which goes with GPLv3 and not
  with GPLv2.
