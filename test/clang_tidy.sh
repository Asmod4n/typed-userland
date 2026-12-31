#!/bin/bash
# Usage: test/clang_tidy.sh folder-of-lightning-cbor [source file...]   (default: every src/*.cpp)
# Runs clang-tidy 23 with .clang-tidy. It prints each fault once, and exits 1 when there is one or when clang stopped.
set -uo pipefail
library=$(cd "$1" && pwd) || exit 2
shift
cd "$(dirname "$0")/.." || exit 2
[ $# -gt 0 ] || set -- src/*.cpp
export library
check() {
	# shellcheck disable=SC2046
	clang-tidy-23 --quiet "$1" -- -std=c++23 --gcc-install-dir="$(dirname "$(g++-16 -print-libgcc-file-name)")" \
		-D_GLIBCXX_ASSERTIONS -DCBOR_HAS_SIMDUTF -DRECORD=process '-DPROGRAM_NAME="typed-userland"' '-DSECRETS_FILE="secrets.cbor"' '-DSYSTEM_ROOT=""' \
		'-DORIGINAL_TOOLS_DIR="/usr/bin"' '-DORIGINAL_ADMIN_TOOLS_DIR="/usr/sbin"' \
		-isystem "$library/include" -isystem "$library/third_party/pfr/include" \
		$(cat "$library/cmake/limits-of-a-constant-clang.txt") 2>&1 || echo "$1: error: clang-tidy ended with $?"
}
export -f check
faults=$(printf '%s\n' "$@" | xargs -P "$(nproc)" -I{} bash -c 'check {}' | grep -E 'error: ' | sort -u)
[ -z "$faults" ] || { printf '%s\n' "$faults"; exit 1; }
