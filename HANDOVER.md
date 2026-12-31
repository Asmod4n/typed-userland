# Handover, 2026-12-31

For the Claude Code session that takes over. `README.md` says what the program is, `PLAN.md` holds the decisions of the owner.

## First steps

1. Unpack the archive. Its folder `typed-userland` is the content of the repository `Asmod4n/typed-userland`, which is there and empty.
2. Commit and push it as it is, on one branch for development. No pull requests.
3. Get lightning-cbor (`Asmod4n/lightning-cbor`, branch `dev`) next to it. The last state that was used is 6c1aeee. Do not change that
   repository from here: report a fault to the owner.
4. Build and test. It needs GCC 16, CMake and Ninja:

```
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=g++-16 \
      -DLIGHTNING_CBOR_DIR=../lightning-cbor "-DCMAKE_EXE_LINKER_FLAGS=-static-libstdc++ -static-libgcc"
cmake --build build
sh test/run.sh build typed-userland
```

Do not put `build` into PATH for the tests: they use the plain `tail`, `sort` and so on.

## State: this is work in progress

The last state that was built and tested completely had 204 of 204 tests, also with the sanitizers for addresses and undefined
behaviour. After it came the changes below. **They were never linked and never tested.** Each source file was compiled alone. The
only errors were missing lines in `src/kinds.inc` for `ps`, `lsof`, `lspci`, `lsusb`, `lsmod` and `vmstat`. The lines are there now, and
these six files were not compiled again after that.

- `src/records.hpp` is new: every record as a struct, each with its tag (`CBOR_DEFINE_TYPE`).
- `src/kinds.inc`, `src/kinds.hpp` and `src/shapes.hpp` are new: the list of the formats, and the check at compile time that a record
  has the fields of its line.
- `ps` has many more fields: users and groups, scheduling, page faults, swap, bytes read and written, the executable. The list of
  the fields came from the table and the enum of ps in Toybox (0BSD); no code was copied.
- `lsof`, `lspci`, `lsusb`, `lsmod` and `vmstat` are new (`src/hardware.hpp` reads /sys, `pci.ids` and `usb.ids`).

## Next steps

1. Make it build, and run the tests. Expect that some tests need a change, because the output of a tool now has a tag before
   each record: `55799(100201({...}))`.
2. Write tests for the tags: `ls`, `stat` and `find` give one number, a filter keeps it, `cut` takes it off, an error has 100101.
3. Write tests for the five new tools. `-DSYSTEM_ROOT=/some/folder` lets `lspci`, `lsusb` and `lsmod` read a copy of `/sys` and
   `/proc/modules`, for a system that has no such devices.
4. Measure `ps` again. With the threads it took 13.2 ms for 92 processes and 765 threads. It now reads one more file and one more link
   for each process.
5. Run clang-tidy (`.clang-tidy`), the sanitizers, and the check with Safe C++ (`safec++ -fsyntax-only`, see `test/safe_cxx.sh` in lightning-cbor).

## Rules of the owner that decide most questions

- Safety first, then speed. A wrong use does not compile. No cast that the compiler cannot prove, no pointer step, no bounds check
  and no C function by hand. `src/platform.cpp` is the one file that calls the system.
- What the standard library or lightning-cbor has is not built again. Each check exists once.
- A statement about speed comes from a measurement.
- The owner decides a design, a name with no source, and a question of safety.
- A source gives everything that is cheap to get. The receiver chooses.
- The value of a secret never comes out without `--secrets`. The key decides, and nobody looks into the value.
- For the list of the secrets, never read the source of a foreign program: only its tests, its README, its help and its public
  documentation. The owner has not started this list yet.
- `grep`, `sed` and `awk` stay as they are. No regular expressions, no work on URLs, no modules for a shell.

## Known gaps

- `systemctl` was never tested, because the test system ran no systemd.
- The entries for curl and mysql in `data/secrets.edn` are not checked against the documentation of these programs.
- An original that works for a tool, such as git, writes its errors as text. A record with its exit code follows.
- The text of a message in the journal is shown as it is, also with a password in it.
- There is no license file. The owner has talked about GPL or LGPL. lightning-cbor is under Apache 2.0, which goes with GPLv3 and not
  with GPLv2.
