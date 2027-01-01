#!/bin/sh
# Runs the tools of the folder $1, whose program has the name $2, and compares what they give. Every fault is printed; the exit code is 1 then.
bin=$(cd "$1" && pwd)
program=$2
work=$(mktemp -d)
source_of_the_tests=$(cd "$(dirname "$0")" && pwd)
failed=0
is() { if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "FAULT $1"; printf 'expected: %s\ngot:      %s\n' "$2" "$3"; failed=1; fi; }
refuses() { name=$1; shift; "$@" >"$work/out" 2>"$work/err" </dev/null; is "$name" 2 $?; cat "$work/err"; }

mkdir "$work/d" "$work/d/folder"
printf 'aaaaa' >"$work/d/five"
head -c 2000 /dev/zero >"$work/d/big"
: >"$work/d/empty"
printf 'x' >"$work/d/.hidden"
printf 'xy' >"$work/d/$(printf 'bad\377\033[31mname')"
ln -s nowhere "$work/d/link"
touch -d 2020-05-06T07:08:09Z "$work/d/five"

unset TYPED_PIPE
is "off: ls is the original" "$(/usr/bin/ls -la "$work/d")" "$("$bin/ls" -la "$work/d")"
is "off: sort is the original" "$(printf '10\n9\n' | /usr/bin/sort -n)" "$(printf '10\n9\n' | "$bin/sort" -n)"
"$bin/ls" /not/there >/dev/null 2>&1; is "off: the exit code is the one of the original" 2 $?
is "empty is off" "$(/usr/bin/ls "$work/d")" "$(TYPED_PIPE='' "$bin/ls" "$work/d")"

export TYPED_PIPE=cbor
# The first item without its tag
raw() { "$bin/show" --raw | sed 's/^55799(\(.*\))$/\1/'; }
names() { "$bin/show" --raw | grep -oE "\"name\": h?'[^']*'" | sed 's/^"name": //' | tr '\n' ' '; }
hex() { for n in "$@"; do printf "'%s' " "$n"; done; }
is "sort by size" "$(hex empty five big)" "$("$bin/ls" "$work/d" | "$bin/where" type EQ file | "$bin/where" hidden EQ false | "$bin/where" size NE 2 | "$bin/sort" size | names)"
is "sort -r by size" "$(hex big five)" "$("$bin/ls" "$work/d" | "$bin/where" type EQ file | "$bin/where" size GT 4 | "$bin/sort" -r size | names)"
is "sort: a record without the field stands last" "$(hex link)" "$("$bin/ls" "$work/d" | "$bin/sort" target | names | cut -d' ' -f1 | sed 's/$/ /')"
is "where name eq" "$(hex five)" "$("$bin/ls" "$work/d" | "$bin/where" name EQ five | names)"
is "where type eq" "$(hex folder)" "$("$bin/ls" "$work/d" | "$bin/where" type EQ folder | names)"
is "where modified lt a day" "$(hex five)" "$("$bin/ls" "$work/d" | "$bin/where" modified LT 2021-01-01 | names)"
is "ls has the hidden file" "$(hex .hidden)" "$("$bin/ls" "$work/d" | "$bin/where" hidden EQ true | names)"
cells() { sed 's/  *$//; s/  */ /g' | tail -n +2; }
for f in five folder link; do
	is "ls gives what stat gives: $f" "$(stat -c '%h %i %d %u %g %U %G %s' "$work/d/$f") $(($(stat -c '%b * %B' "$work/d/$f")))" \
		"$("$bin/ls" "$work/d" | "$bin/where" name EQ $f | "$bin/show" links inode device user_id group_id user group size allocated | cells)"
	is "permissions of $f" "$(stat -c %a "$work/d/$f")" "$(printf %o "$("$bin/ls" "$work/d" | "$bin/where" name EQ $f | "$bin/show" permissions | cells)")"
	is "times of $f" "$(TZ=UTC stat -c '%x %y %z' "$work/d/$f" | sed -E 's/\.[0-9]+ .0000//g; s/([0-9]) ([0-9]{2}:[0-9:]+)/\1T\2Z/g')" \
		"$("$bin/ls" "$work/d" | "$bin/where" name EQ $f | "$bin/show" accessed modified changed | cells)"
done
is "the target of a link" nowhere "$("$bin/ls" "$work/d" | "$bin/where" type EQ link | "$bin/show" target | cells)"
is "show of every field has every entry" 7 "$("$bin/ls" "$work/d" | "$bin/show" --all | cells | wc -l)"
is "with the switch: an option gives the original" "$(/usr/bin/ls -l "$work/d" | awk '{print $NF}')" "$("$bin/ls" -l "$work/d" | awk '{print $NF}')"
is "with the switch: options in a script" "$(/usr/bin/id -u) 3" "$("$bin/id" -u) $(printf 'b\na\nc\n' | "$bin/sort" -u | "$bin/wc" -l | tr -d ' ')"
is "show writes no escape character" 0 "$("$bin/ls" "$work/d" | "$bin/show" --all | tr -dc '\033' | wc -c)"
is "no input and no record is the tag with undefined" "d9d9f7f7 d9d9f7f7" "$("$bin/where" size GT 1 </dev/null | od -An -tx1 | tr -d ' \n') $("$bin/sort" size </dev/null | od -An -tx1 | tr -d ' \n')"

"$bin/ls" "$work/d" | cat >"$work/seq"
fault() { name=$1; shift; "$@" >/dev/null 2>"$work/err"; is "$name" 2 $?; cat "$work/err"; }
size=$(wc -c <"$work/seq")
head -c $((size - 1)) "$work/seq" >"$work/cut"
fault "an input that is cut" "$bin/where" size GT 1 <"$work/cut"
fault "an input that is text" "$bin/sort" size <"$0"
fault "a field that no record has" "$bin/where" sise GT 1 <"$work/seq"
fault "a value of the wrong type" "$bin/where" size GT big <"$work/seq"
fault "sort: a field that no record has" "$bin/sort" sise <"$work/seq"
printf '\273\377\377\377\377\377\377\377\377' >"$work/huge"
fault "a count that no memory holds" "$bin/show" --all <"$work/huge"
printf '\242\141a\001\141a\002' >"$work/twice"
is "a key that stands twice: the first counts in every tool" "1 1" "$("$bin/show" <"$work/twice" | cells | cut -d' ' -f1) $("$bin/where" a EQ 1 <"$work/twice" | "$bin/show" a | cells)"
fault "show: a field that no record has" "$bin/show" name sise <"$work/seq"
printf '\241\141a\001\241\141a\141b' >"$work/mixed"
fault "sort: two types in one field" "$bin/sort" a <"$work/mixed"
refuses "an unknown format" env TYPED_PIPE=json "$bin/ls"
"$bin/ls" "$work/d" >/dev/full 2>"$work/err"; is "a full disk" 2 $?; cat "$work/err"

# {"user": {"name": "ann", "ages": [3, 40]}} and the same with "bob" and [5, 20]
printf '\241\144user\242\144name\143ann\144ages\202\003\030\050' >"$work/ann"
printf '\241\144user\242\144name\143bob\144ages\202\005\024' >"$work/bob"
is "where: a path into a map" "$("$bin/show" --raw <"$work/bob")" "$(cat "$work/ann" "$work/bob" | "$bin/where" user.name EQ bob | "$bin/show" --raw)"
is "sort: a path into an array" "$(cat "$work/bob" "$work/ann" | "$bin/show" --raw)" "$(cat "$work/ann" "$work/bob" | "$bin/sort" '$.user.ages[-1]' | "$bin/show" --raw)"
fault "a path that names a map" "$bin/where" user EQ bob <"$work/ann"
fault "a text that is no path" "$bin/where" 'user..name' eq bob <"$work/ann"
fault "a wildcard" "$bin/sort" 'user.ages[*]' <"$work/ann"
printf '\001' >"$work/number"
fault "an item that is no record" "$bin/where" size GT 1 <"$work/number"

is "where passes a record before the input ends" "$(hex five)" "$({ "$bin/ls" "$work/d"; sleep 0.6; } | "$bin/where" name EQ five | { timeout 0.3 head -c 20 | wc -c >"$work/early"; cat >/dev/null; }; [ "$(cat "$work/early")" -gt 0 ] && hex five)"

# The same facts from the GNU tool and from the typed tool
mkdir -p "$work/tree/a/b" "$work/tree/c"; head -c 9000 /dev/urandom >"$work/tree/a/b/one"; ln "$work/tree/a/b/one" "$work/tree/c/again"; head -c 5000 /dev/urandom >"$work/tree/c/two"
is "find: every file" "$(cd "$work" && /usr/bin/find tree | sort)" "$(cd "$work" && "$bin/find" tree | "$bin/show" path | cells | sort)"
is "du: allocated" "$(/usr/bin/du -B1 "$work/tree" | awk '{print $1}' | tail -1)" "$("$bin/du" "$work/tree" | "$bin/tail" -n 1 | "$bin/show" allocated | cells)"
is "du: size" "$(/usr/bin/du -b "$work/tree" | awk '{print $1}' | tail -1)" "$("$bin/du" "$work/tree" | "$bin/tail" -n 1 | "$bin/show" size | cells)"
theirs=$(/usr/bin/df -B1 --output=source,fstype,size,pcent,itotal,ipcent,target / | tail -1 | tr -d % | sed 's/  */ /g')
is "df: the root as df gives it" "$theirs" "$("$bin/df" | "$bin/where" target EQ / | "$bin/tail" -n 1 | "$bin/show" source type size used_percent inodes inodes_used_percent target | cells)"
is "df: the size of the root" "$(/usr/bin/df -B1 --output=size / | tail -1 | tr -d ' ')" "$("$bin/df" | "$bin/where" target EQ / | "$bin/tail" -n 1 | "$bin/show" size | cells)"
is "id: the groups" "$(/usr/bin/id -G | tr ' ' '\n' | sort -n)" "$("$bin/id" | "$bin/show" group_id | cells | sort -n)"
is "uname" "$(/usr/bin/uname -snrm)" "$("$bin/uname" | "$bin/show" system node release machine | cells)"
is "env: the count" "$(/usr/bin/env -0 | tr -dc '\000' | wc -c)" "$("$bin/env" | "$bin/wc" | "$bin/show" records | cells)"
is "env: a value" "a = b" "$(X='a = b' "$bin/env" | "$bin/where" name EQ X | "$bin/show" value | cells)"
is "env with a program is the original" yes "$("$bin/env" A=1 echo yes)"
printf 'one two\n  three\tfour\n\nlast' >"$work/text"
is "wc of a file" "$(/usr/bin/wc "$work/text" | awk '{print $1, $2, $3}')" "$("$bin/wc" "$work/text" | "$bin/show" lines words bytes | cells)"
is "stat" "$(/usr/bin/stat -c '%i %s' "$work/text")" "$("$bin/stat" "$work/text" | "$bin/show" inode size | cells)"
"$bin/stat" "$work/text" /not/there "$work/cut" >"$work/two" 2>"$work/err"; is "stat: one file is missing: the exit code" 2 $?; cat "$work/err"
is "stat: one file is missing: the others come" 2 "$("$bin/wc" <"$work/two" | "$bin/show" records | cells)"
"$bin/who" >"$work/who" 2>/dev/null; is "who ends well where there is a list, and with an error where there is none" "$(test -e /run/utmp && echo 0 || echo 2)" $?

"$bin/ls" "$work/d" | "$bin/sort" size | cat >"$work/sorted"
is "head and tail make the whole" "$("$bin/show" --raw <"$work/sorted")" "$({ "$bin/head" -n 3 <"$work/sorted"; "$bin/tail" -n 4 <"$work/sorted"; } | "$bin/show" --raw)"
is "tac twice is the same" "$(od -An -tx1 "$work/sorted")" "$("$bin/tac" <"$work/sorted" | "$bin/tac" | od -An -tx1)"
is "shuf keeps every record" "$(names <"$work/sorted" | tr ' ' '\n' | sort)" "$("$bin/shuf" <"$work/sorted" | names | tr ' ' '\n' | sort)"
is "uniq by a field" "file folder link" "$("$bin/ls" "$work/d" | "$bin/sort" type | "$bin/uniq" type | "$bin/show" type | cells | tr '\n' ' ' | sed 's/ $//')"
is "uniq of whole records" 7 "$(cat "$work/seq" "$work/seq" | "$bin/sort" inode | "$bin/uniq" | "$bin/wc" | "$bin/show" records | cells)"
is "cut" '{"size": 5, "user": "root"}' "$("$bin/ls" "$work/d" | "$bin/where" name EQ five | "$bin/cut" size user | raw)"
is "where has" "$(hex five)" "$("$bin/ls" "$work/d" | "$bin/where" name HAS iv | names)"
fault "where has on a number" "$bin/where" size HAS 5 <"$work/seq"
printf 'name       size\nLICENSE    11358\nREADME.md  6476\n' >"$work/table"
for t in head tail tac wc uniq shuf show; do fault "text is no input for $t" "$bin/$t" <"$work/table"; done
fault "head: no count" "$bin/head" -n x <"$work/seq"
fault "cut: a field that no record has" "$bin/cut" sise <"$work/seq"
is "cat and tee pass records" "$(od -An -tx1 "$work/seq")" "$(cat "$work/seq" | tee "$work/copy" | od -An -tx1)"

# A file is for a person: it gets EDN, and the tools read it again
"$bin/ls" "$work/d" >"$work/list.edn"
is "a file gets one line of text for each record" "7 7" "$(wc -l <"$work/list.edn") $(grep -c '{.*}' "$work/list.edn")"
is "a name in a file is text" 1 "$(grep -c "\"name\": 'five'" "$work/list.edn")"
is "a time in a file is text" 1 "$(grep -c "dt'2020-05-06T07:08:09" "$work/list.edn")"
is "a file of EDN holds the same records" "$("$bin/ls" "$work/d" | od -An -tx1)" "$("$bin/head" -n 99 <"$work/list.edn" | od -An -tx1)"
printf '[{"n": 1, "t": "a"}, {"n": 3, "t": "c"},\n {"n": 2, "t": "b"}]\n' >"$work/array.json"
printf '{"n": 1}\n\n{"n": 3}\n{"n": 2}\n' >"$work/lines.json"
is "an array of JSON is one record for each element" "3 2 1 " "$("$bin/sort" -r n <"$work/array.json" | "$bin/show" n | cells | tr '\n' ' ')"
is "lines of JSON" "1 2 3 " "$("$bin/sort" n <"$work/lines.json" | "$bin/show" n | cells | tr '\n' ' ')"
is "a comment and an address in EDN" 1 "$(printf '# mine\n{"ip": IP%s} / home /\n' "'192.0.2.1'" | "$bin/show" --raw | grep -c "IP'192.0.2.1'")"
printf '{"n": 1}\n{"n": ' >"$work/cut.json"; fault "a text that is cut" "$bin/show" n <"$work/cut.json"
is "elements that are no maps" '$ 1 [2, 3] x ' "$(printf '[1, [2, 3], "x"]' | "$bin/show" | sed 's/  *$//' | tr '\n' ' ')"
is "the records before a fault come" "1" "$("$bin/head" -n 1 <"$work/cut.json" | "$bin/show" n | cells)"
{ printf '{"n": 1}\n{"n"'; sleep 0.6; printf ': 2}\n'; } | "$bin/where" n GE 1 | { timeout 0.3 head -c 7 >"$work/early"; cat >"$work/later"; }
is "where passes a line of JSON before the input ends" "7 2" "$(wc -c <"$work/early" | tr -d ' ') $(cat "$work/early" "$work/later" | "$bin/wc" | "$bin/show" records | cells)"
is "a text in small blocks" "$("$bin/show" --raw <"$work/lines.json")" "$({ printf '{"n'; sleep 0.1; printf '": 1}\n\n{"n": '; sleep 0.1; printf '3}\n{"n": 2'; sleep 0.1; printf '}'; } | "$bin/show" --raw)"
{ printf '{"n": "'; head -c 5000000 /dev/zero | tr '\0' a; printf '"}'; } >"$work/long.json"; fault "an item of text that is too long" "$bin/show" n <"$work/long.json"
{ printf '\331\331\367'; cat "$work/seq"; } >"$work/tagged"
is "a tag that says CBOR is read and dropped" "$(od -An -tx1 "$work/seq")" "$("$bin/head" -n 99 <"$work/tagged" | od -An -tx1)"
is "the tag in the middle of the input" 14 "$(cat "$work/seq" "$work/tagged" | "$bin/wc" | "$bin/show" records | cells)"
is "the tag in two blocks" 7 "$({ printf '\331'; sleep 0.2; printf '\331\367'; "$bin/ls" "$work/d"; } | "$bin/wc" | "$bin/show" records | cells)"
is "the tag needs no switch" 7 "$(TYPED_PIPE='' "$bin/sort" size <"$work/tagged" | "$bin/wc" | "$bin/show" records | cells)"
printf '\331\205\330\261\n\330\243\n' >"$work/arabic"
is "Arabic text starts like the tag and is text" "$(/usr/bin/sort <"$work/arabic")" "$(TYPED_PIPE='' "$bin/sort" <"$work/arabic")"
is "a tag before a number" "1" "$(printf '\331\331\367\001' | "$bin/show" | cells)"
is "blank text is no record" "" "$(printf ' \n\n' | "$bin/show")"

# Every key and every value that CBOR has
cat >"$work/any.edn" <<'END'
{"ip": IP'192.0.2.1', "l": [1, [2, "x"]], "u": undefined, "b": 36893488147419103232, 7: "seven", h'ff': true, [1, 2]: 1001({1: "y"}), "a b": 5.5}
{"ip": IP'192.0.2.2', "l": [], "u": 1, "b": 5, -1: "minus"}
END
any() { "$bin/head" -n 9 <"$work/any.edn" | "$@"; }
is "show --all with every kind" "2 9" "$(any "$bin/show" --all | cells | wc -l) $(any "$bin/show" --all | head -n 1 | sed 's/   */\n/g' | grep -c .)"
is "a field for each kind of key" "seven true 1001({1: \"y\"}) 5.5" "$(any "$bin/show" 7 "h'ff'" '[1, 2]' '"a b"' | cells | head -n 1)"
is "a value of each kind" "IP'192.0.2.1' [1, [2, \"x\"]] undefined 36893488147419103232" "$(any "$bin/show" ip l u b | cells | head -n 1)"
is "where with an address" "1" "$(any "$bin/where" ip EQ "IP'192.0.2.1'" | "$bin/wc" | "$bin/show" records | cells)"
is "where ne with a list" "IP'192.0.2.1'" "$(any "$bin/where" l NE '[]' | "$bin/show" ip | cells)"
is "where with a key that is a number" "IP'192.0.2.2'" "$(any "$bin/where" -1 EQ minus | "$bin/show" ip | cells)"
is "cut keeps the kinds and the order" '{"u": undefined, 7: "seven", "ip": IP'"'192.0.2.1'"'}' "$(any "$bin/cut" u 7 ip | raw | head -n 1)"
is "uniq by a list" 2 "$(any "$bin/uniq" l | "$bin/wc" | "$bin/show" records | cells)"
is "tac and tail with items that are no maps" '"x" [2, 3] ' "$(printf '1 [2, 3] "x"' | "$bin/tail" -n 2 | "$bin/tac" | raw | tr '\n' ' ')"
printf '{"l": [1]} {"l": [2]}' >"$work/lists.edn"; fault "lists have no order" "$bin/sort" l <"$work/lists.edn"
is "an escape in a list does not reach the terminal" 0 "$(printf '{"l": ["\\u001b[31m"]}' | "$bin/show" l | grep -c "$(printf '\033')")"

# Only the source needs the switch
cat >"$work/sql.edn" <<'EDN'
{"size": 5, "name": "five", "ip": IP'192.0.2.5', "b": true, "f": 1.5, "u": {"n": "ann"}, "big": 18446744073709551615, "group": 1}
{"size": 300, "name": "B%x", "ip": IP'198.51.100.1', "b": false, "f": 0.5, "u": {"n": "bob"}, "big": 4, "group": 2, "opt": 7, "tx": "z"}
EDN
sql() { "$bin/where" "$1" <"$work/sql.edn" | "$bin/show" size | cells | tr '\n' ' '; }
sql_is() { is "sql: $2" "$1" "$(sql "$2")"; }
sql_fault() { fault "sql: $1" "$bin/where" "$1" <"$work/sql.edn"; }
sql_is "300 " "size > 9"
sql_is "5 " "size between 5 and 299 and name like 'f%'"
sql_is "300 " "not (size = 5 or name = 'five')"
sql_is "" "name like 'F%'"
sql_is "300 " "name like '%\\%%'"
sql_is "5 " "ip like '192.0.2.0/24'"
sql_is "5 " "ip = '192.0.2.5'"
sql_is "5 300 " "ip in ('192.0.2.5', '198.51.100.1', '192.0.2.7')"
sql_is "5 300 " "size in (300, 9, 10, 5)"
sql_is "300 " "tx in ('x', 'y', 'z')"
sql_is "5 " "b"
sql_is "5 " "b = true and f > 1"
sql_is "5 " "\"u.n\" = 'ann' and \"group\" = 1"
sql_is "5 " "big > 5 and big = '18446744073709551615'"
sql_is "300 " "opt = 7"
sql_is "5 " "opt is null"
sql_is "300 " "size * 2 > 100 -- and more"
sql_is "300 " "length(name) = 3"
sql_is "" 0
for wrong in "size > 'big'" "1 = 2 or size > 'big'" "not (size > 'big')" "size between 5 and 'x'" "opt in (7, 8, 9)" "size like '5%'" \
	"1 or sise > 5" "\"sise\" > 5" "u.n = 'ann'" "rowid > 1" "\"\"" "size > ?" "size > 5 and" "1) order by (size" "1); select (1" "exists(select 1 from r)" \
	"(select 1 from sqlite_master)" "load_extension('x')" "count(*) > 1" "name like 'f%' escape 'x'"; do sql_fault "$wrong"; done
sql_is "300 " "cast(size as text) like '3%'"
sql_is "5 " "b = '1'"
sql_is "5 " "ip glob '192*'"
sql_is "300 " "((size > 9)) and (name > 'A')"
for wrong in "1) union all select (1" "1)) union all select ((1" "1))) union all select (((1" "1), (2" "name = x'66697665'" "ip = '192.0.2.0/24'"; do sql_fault "$wrong"; done
{ echo '{"n": "mmmm", "g": 0}'; yes '{"n": "zz", "g": 0}' | head -n 9000; for n in aaaa bbbb cccc mmmm yyyy; do echo "{\"n\": \"$n\", \"g\": 1}"; done; } >"$work/late"
is "sql: a list that is first needed late" 5 "$("$bin/where" "g = 1 and n in ('aaaa', 'bbbb', 'cccc', 'mmmm', 'yyyy')" <"$work/late" | "$bin/wc" | "$bin/show" records | cells)"
cat >"$work/app.log" <<'LOG'
2026-12-17 05:00:00,250 INFO 192.0.2.5 login (ann)
2026-12-17T05:15:00Z ERROR from 198.51.100.1:443 std::bad_alloc 1.2.3.4.5
2026-12-17 23:30:00+01:00 WARN [2001:db8::1]:80 it's late
no time and 192.0.2.256 is no address
LOG
in_the_log() { "$bin/where" "$@" <"$work/app.log" | "$bin/show" number | cells | tr '\n' ' '; }
while IFS='|' read -r expected condition; do is "log: $condition" "$expected" "$(in_the_log "$condition")"; done <<'END'
1 |ip(text) like '192.0.2.0/24'
1 2 |ip(text) like '0.0.0.0/0'
3 |ip(text) = '2001:db8::1'
4 |ip(text) is null
1 2 |clock(text) between '05:00' and '05:15:00'
2 |clock(text) = '05:15:00'
1 |clock(text) = '05:00:00.25'
3 |day(text) = '2026-12-17' and clock(text) > '20:00'
1 2 |clock(text) between '05:00' and '16:00' and text not like '%WARN%'
END
fault "log: no text has an address" "$bin/where" "ip(s) = '1.2.3.4'" <<'END'
{"s": "nothing"}
END
arg() { "$bin/where" "$@" <"$work/sql.edn" | "$bin/show" size | cells | tr '\n' ' '; }
is "sql: a ? in a text" "" "$(arg "name = 'what?'")"
for f in "f = '1.5'" "f > '1.4' and f < '1.6'"; do is "sql: $f" "5 " "$(arg "$f")"; done
is "sql: a word of SQL is no other spelling" 1 "$(printf '{"a": 1, "A": 2, "N": 3}' | "$bin/where" "a = 1 AND 'N' = 'N'" 2>/dev/null | "$bin/wc" | "$bin/show" records | cells)"
for wrong in "size > :s" "size > :0" 'size > $s' "size > @s" "size > ?"; do fault "sql: a text holds its values: $wrong" "$bin/where" "$wrong" <"$work/sql.edn"; done
fault "sql: a value behind a text" "$bin/where" "size > ?" 4 <"$work/sql.edn"
fault "sql: two texts of SQL" "$bin/where" "name = 'five'" "size > 5" <"$work/sql.edn"
for f in '1=1 or size' "1=1 or name = 'x' --" '(size' '? = ? or 1=1' '1=1 or ?' ':n'; do
	fault "sql: no SQL in the place of a field: $f" "$bin/where" "$f" EQ 5 <"$work/sql.edn"
	fault "sql: no SQL in the place of a field: $f and" "$bin/where" "$f" AND size GT 0 <"$work/sql.edn"
	fault "sql: no SQL in the place of a field: $f isnull" "$bin/where" "$f" isnull <"$work/sql.edn"
done
for wrong in "fts3_tokenizer('a')" "length(zeroblob(900000000)) > 5" "sqlite_version() > '3'" "randomblob(5) = 1" "name = ?1" "f in (1, 2, 3)" \
	"ip = IP'192.0.2.0/24'" "ip = [1]" "ip = {\"a\": 1}" "ip = '[1]'" "IP'192.0.2.5' in (ip, ip)" "+size > h'35'" "date(name) = DT'2026-12-17T05:00:00Z'" "IP'1.2.3.4' = IP'1.2.3.4'" \
	"coalesce(ip, IP'1.2.3.4') = 'x'" "opt in (IP'192.0.2.9', IP'192.0.2.8', IP'192.0.2.7')" "size in (with recursive c(x) as (select 1 union all select x + 1 from c) select x from c)"; do sql_fault "$wrong"; done
fault "a day that nanoseconds cannot count" "$bin/where" "modified < '9999-12-31'" <"$work/seq"
fault "a day that nanoseconds cannot count, with three words" "$bin/where" modified GT 1600-01-01 <"$work/seq"
cat >"$work/values.edn" <<'EDN'
{"n": 1, "ip": IP'192.0.2.5', "d": h'ff01', "l": [1, [2, "]"]], "t": DT'2026-12-17T05:00:00Z', "m": {"b": 2, "a": 1}, "s": "it's", "w": "192.0.2.5", "z": h'', "o": "ann"}
{"n": 2, "ip": IP'2001:db8::1', "d": h'00', "l": [], "t": 0("2026-12-18T05:00:00+01:00"), "m": {}, "s": "h'ff01'", "w": "x", "z": h'41', "o": h'616e6e'}
EDN
edn() { "$bin/where" "$1" <"$work/values.edn" | "$bin/show" n | cells | tr '\n' ' '; }
while IFS='|' read -r expected condition; do is "sql with EDN: $condition" "$expected" "$(edn "$condition")"; done <<'END'
1 |ip = IP'192.0.2.5'
1 2 |ip in (IP'192.0.2.5', IP'2001:db8::1',IP'192.0.2.7')
1 |ip like IP'192.0.2.0/24'
1 |d = h'ff01'and n=1
2 |h'00' = d
1 |l = [1, [2, "]"]]
2 |l in ([], [3], [4, 5])
1 |m = {"b": 2, "a": 1}
1 |t between DT'2026-12-17T00:00:00Z' and DT'2026-12-17T23:59:59Z'
2 |t = 0("2026-12-18T04:00:00Z")
1 |s = 'it''s'
2 |s = 'h''ff01''' /* h'zz [ */ -- [ {
1 |z = h''
1 2 |o = h'616e6e'
1 2 |s like'%'
END
for wrong in "n = h'35'" "w = IP'192.0.2.5'" "s = [1]" "ip = h'ff'" "l = [1" "d = x'ff01'" "d = foo'ff01'" "n = ?" "n = :a" "n = h'" "s = 'open" "n like [1]"; do
	fault "sql with EDN: $wrong" "$bin/where" "$wrong" <"$work/values.edn"
done
printf '{"a": 1, "A": 2}\n' >"$work/spelling"
fault "sql: two spellings that are both fields" "$bin/where" "a = 1 and A = 1" <"$work/spelling"
is "sql: two spellings, and one is a text" 1 "$(printf '{"a": "A"}' | "$bin/where" "a = 'A'" | "$bin/wc" | "$bin/show" records | cells)"
is "sql: a secret is NULL" "'/x' null" "$(MYSQL_PWD=hunter2 FOR_THE_TEST=/x "$bin/env" | "$bin/where" "name = 'FOR_THE_TEST' and value like '/%'" | "$bin/show" --raw | grep -o "'/x'") $(MYSQL_PWD=hunter2 "$bin/env" | "$bin/where" "name = 'MYSQL_PWD' and value is null" | "$bin/wc" | "$bin/show" records | cells | sed 's/^1$/null/')"
is "sql: datetime()" "$(hex five)" "$("$bin/ls" "$work/d" | "$bin/where" "modified = datetime('2020-05-06 07:08:09')" | names)"
printf '{"n": 1, "t": 0("2026-12-17T05:10:00.5+01:00")} {"n": 2, "t": 1(1797000000)}' >"$work/times"
is "sql: a time with an offset" 1 "$("$bin/where" "time(t) = '04:10:00' and t = '2026-12-17T04:10:00.5Z'" <"$work/times" | "$bin/show" n | cells)"
is "where eq with an address as it is written" 1 "$(printf "{\"a\": IP'192.0.2.1'}" | "$bin/where" a EQ 192.0.2.1 | "$bin/wc" | "$bin/show" records | cells)"
printf '{"a": 1}\n{"a": "x"}\n' >"$work/kinds"
fault "sql: a field of two kinds" "$bin/where" "a = 1" <"$work/kinds"
fault "where with two words" "$bin/where" size GT <"$work/sql.edn"
is "sql: a day and a range of the clock" "$(hex five)" "$("$bin/ls" "$work/d" | "$bin/where" "date(modified) = '2020-05-06' and time(modified) between '07:00' and '07:15'" | names)"
is "sql: a time" "$(hex five)" "$("$bin/ls" "$work/d" | "$bin/where" "modified < '2021-01-01'" | names)"
is "sql: the exact second" "$(hex five)" "$("$bin/ls" "$work/d" | "$bin/where" "modified = '2020-05-06T07:08:09Z'" | names)"
fault "sql: a text that is no time" "$bin/where" "modified < 'yesterday'" <"$work/seq"
is "sql: no input" "d9d9f7f7" "$("$bin/where" "size > 1" </dev/null | od -An -tx1 | tr -d ' \n')"
fault "sql: an input that is cut" "$bin/where" "size > 1" <"$work/cut"
is "sql: a record passes before the input ends" yes "$({ "$bin/ls" "$work/d"; sleep 0.6; } | "$bin/where" "name = 'five'" | { timeout 0.3 head -c 20 | wc -c >"$work/early"; cat >/dev/null; }; [ "$(cat "$work/early")" -gt 0 ] && echo yes)"
unset TYPED_PIPE
is "one switch at the start of the line" "big five empty " "$(TYPED_PIPE=cbor "$bin/ls" "$work/d" | "$bin/where" type EQ file | "$bin/where" hidden EQ false | "$bin/where" size NE 2 | "$bin/sort" -r size | "$bin/head" -n 3 | "$bin/show" name | cells | tr '\n' ' ')"
is "no match and then a field" "" "$(TYPED_PIPE=cbor "$bin/ls" "$work/d" | "$bin/where" size GT 999999999 | "$bin/sort" size | "$bin/uniq" type | "$bin/show" 2>&1)"
is "no match and then a count" 0 "$(TYPED_PIPE=cbor "$bin/ls" "$work/d" | "$bin/where" size GT 999999999 | "$bin/wc" | "$bin/show" records | cells)"
mkdir "$work/nothing"
is "an empty folder" "d9d9f7f7" "$(TYPED_PIPE=cbor "$bin/ls" "$work/nothing" | od -An -tx1 | tr -d ' \n')"
is "nothing before something" 7 "$({ TYPED_PIPE=cbor "$bin/ls" "$work/nothing" | cat; cat "$work/seq"; } | "$bin/wc" | "$bin/show" records | cells)"
is "no record in a file" "55799(undefined)" "$(TYPED_PIPE=cbor "$bin/ls" "$work/nothing" >"$work/none.edn"; cat "$work/none.edn")"
is "EDN with the tag needs no switch" "7 7 0" "$("$bin/sort" size <"$work/list.edn" | "$bin/wc" | "$bin/show" records | cells) $(cat "$work/list.edn" | "$bin/sort" size | "$bin/wc" | "$bin/show" records | cells) $("$bin/tac" <"$work/none.edn" | "$bin/wc" | "$bin/show" records | cells)"
is "EDN with no tag is text" "$(/usr/bin/tac "$work/lines.json")" "$("$bin/tac" <"$work/lines.json")"
is "the tag stands once, before the first record" "1 1" "$(grep -c 55799 "$work/list.edn") $(head -n 1 "$work/list.edn" | grep -c '^55799(100202({')"
is "show writes no CBOR" "" "$("$bin/show" </dev/null | od -An -tx1)"
printf '\247 2\n\247 1\n\253x\n' >"$work/latin1"
is "Latin-1 text that starts like a map is text" "$(/usr/bin/sort <"$work/latin1" | od -An -tx1)" "$("$bin/sort" <"$work/latin1" | od -An -tx1)"
is "show reads CBOR with no tag" "" "$("$bin/show" a <"$work/twice" >/dev/null 2>"$work/err"; cat "$work/err")"
is "text goes to the GNU tool with its first byte" "$(printf '10\n9\n' | /usr/bin/sort)" "$(printf '10\n9\n' | "$bin/sort")"
is "a file of text goes to the GNU tool" "$(/usr/bin/head -n 1 <"$work/text")" "$("$bin/head" -n 1 <"$work/text")"
is "JSON is text for sort without the switch" "$(/usr/bin/sort <"$work/lines.json")" "$("$bin/sort" <"$work/lines.json")"
is "JSON needs no switch for show" "1 3 2 " "$("$bin/show" n <"$work/lines.json" | cells | tr '\n' ' ')"
is "no input" "" "$("$bin/sort" </dev/null; printf '' | "$bin/tail")"
is "no wait for an input that is not read: a file" 4 "$(sleep 0.6 | timeout 0.4 "$bin/sort" "$work/text" | wc -l)"
is "no wait for an input that is not read: an option" 3 "$(sleep 0.6 | timeout 0.4 "$bin/shuf" -i 1-3 | wc -l)"
"$bin/sort" size </dev/null >/dev/null 2>"$work/err"; is "no input and a field: the GNU tool looks for a file" 2 $?; cat "$work/err"
export TYPED_PIPE=cbor

on_a_terminal() { script -qec "$1" /dev/null </dev/null | tr -d '\r'; }
is "terminal: without the switch ls is as always" "$(on_a_terminal "/usr/bin/ls -la --color=auto $work/d")" "$(on_a_terminal "env -u TYPED_PIPE $bin/ls -la --color=auto $work/d")"
is "terminal: a source gives EDN" "$("$bin/ls" "$work/d" | "$bin/show" --raw)" "$(on_a_terminal "$bin/ls $work/d")"
is "terminal: the end of a pipe gives EDN, without a switch of its own" "$("$bin/ls" "$work/d" | "$bin/where" name EQ five | "$bin/show" --raw)" "$(on_a_terminal "$bin/ls $work/d | env -u TYPED_PIPE $bin/head -n 99 | $bin/where name EQ five")"
is "terminal: no control character comes through" 0 "$(on_a_terminal "$bin/ls $work/d" | LC_ALL=C tr -d '\n\040-\176' | wc -c)"

# ps against the ps of the system, with a process that stands still
cp /usr/bin/sleep "$work/a) R 1 (b"
"$work/a) R 1 (b" 60 & still=$!
sleep 0.1; kill -STOP $still
one() { "$bin/ps" | "$bin/where" id EQ $still | "$bin/show" "$@" | cells; }
theirs() { /usr/bin/ps -o "$1" -p $still | tail -n 1 | sed 's/^ *//; s/ *$//; s/  */ /g'; }
is "ps: numbers and names" "$(theirs pid=,ppid=,user=,uid=,sid=,pgid=,nlwp=,ni=,vsz=)" "$(one id parent user user_id session process_group threads nice virtual_size | awk '{$9 /= 1024; print}')"
is "ps: a name with brackets" "a) R 1 (b stopped" "$(one name state)"
is "ps: the arguments are a list" "['$work/a) R 1 (b', '60']" "$(one arguments)"
their_start=$(date -d "$(theirs lstart=)" +%s); our_start=$(date -d "$(one started)" +%s)
is "ps: the start, to one second" yes "$([ $((their_start - our_start)) -le 1 ] && [ $((our_start - their_start)) -le 1 ] && echo yes)"
is "ps: every process" yes "$([ "$("$bin/ps" | "$bin/where" id EQ 1 | "$bin/wc" | "$bin/show" records | cells)" = 1 ] && [ "$("$bin/ps" | "$bin/wc" | "$bin/show" records | cells)" -gt 3 ] && echo yes)"
is "ps: with arguments it is the original" "$(/usr/bin/ps -o pid= -p $still)" "$("$bin/ps" -o pid= -p $still)"
is "ps: the terminal" "$(on_a_terminal "/usr/bin/ps -o tty= -p \$\$; true" | tr -d ' ' | sed 's/[0-9]*$//')" "$(on_a_terminal "$bin/ps | $bin/where id EQ \$\$ | $bin/show terminal" | cells | sed 's/[0-9]*$//')"
kill -KILL $still

# Secrets
tag=1397048146
ps_of() { # runs a program with this name and these arguments, and gives its arguments as ps has them
	name=$1; shift; printf '#!/bin/sh\nsleep 60 & echo $! >"%s"; wait\n' "$work/child" >"$work/$name"; chmod +x "$work/$name"
	"$work/$name" "$@" & asked=$!; sleep 0.1
	"$bin/ps" $show_secrets | "$bin/where" id EQ $asked | "$bin/show" arguments | cells | sed "s|.*/$name'||; s/]\$//; s/^, //"
	kill -KILL $asked "$(cat "$work/child")"; wait $asked 2>/dev/null
}
show_secrets=
is "curl: a key and the next word" "'-u', $tag(null), '-m', '5'" "$(ps_of curl -u bob:hunter2 -m 5)"
is "curl: attached, and behind other letters" "['-u', $tag(null)], '-sSu', $tag(null), '-oupload'" "$(ps_of curl -ubob:hunter2 -sSu bob:hunter2 -oupload)"
is "curl: the long form and a short form of it" "['--user=', $tag(null)], '--proxy-us', $tag(null)" "$(ps_of curl --user=bob:hunter2 --proxy-us bob:hunter2)"
is "mysql: -p takes only what is attached" "['-p', $tag(null)], '-p', 'shop'" "$(ps_of mysql -phunter2 -p shop)"
is "a program that is not in the list" "'--api-token', $tag(null), ['--db.password=', $tag(null)], '--password-file', '/etc/word', '--port', '80'" "$(ps_of unknown --api-token hunter2 --db.password=hunter2 --password-file /etc/word --port 80)"
is "a program that another one starts" "'mysql', ['-p', $tag(null)]" "$(ps_of sudo mysql -phunter2)"
is "a command in one text" "'-c', $tag(null)" "$(ps_of shell -c 'exec mysql -phunter2 shop')"
is "a variable before a program" "['PGPASSWORD=', $tag(null)], 'psql'" "$(ps_of env PGPASSWORD=hunter2 psql)"
is "a URL is shown as it is" "'clone', 'https://bob:word@example.com/?token=1', '--url=https://bob:#1@h'" "$(ps_of git clone 'https://bob:word@example.com/?token=1' '--url=https://bob:#1@h')"
show_secrets=--secrets
is "ps --secrets" "'-u', $tag(h'626f623a68756e74657232')" "$(ps_of curl -u bob:hunter2)"
value_of() { "$bin/env" $show_secrets | "$bin/where" name EQ "$1" | "$bin/show" value | cells; }
show_secrets=
export MYSQL_PWD=hunter2 SOME_API_KEY=hunter2 DATABASE_URL=postgres://bob:word@db/shop EDITOR=vi
is "env: the list, the name, and a URL as it is" "$tag(null) $tag(null) postgres://bob:word@db/shop vi" "$(value_of MYSQL_PWD) $(value_of SOME_API_KEY) $(value_of DATABASE_URL) $(value_of EDITOR)"
is "env: the folder is no password" "$(pwd)" "$(value_of PWD)"
is "env: no byte of a secret comes out" 0 "$("$bin/env" | grep -c hunter2)"
is "env > file: no byte of a secret comes out" 0 "$("$bin/env" >"$work/env.edn"; "$bin/printenv" >>"$work/env.edn"; grep -c hunter2 "$work/env.edn")"
is "env | cat > file: no byte of a secret comes out" 0 "$("$bin/env" | cat >"$work/env.cbor"; grep -c hunter2 "$work/env.cbor")"
show_secrets=--secrets
is "env --secrets" "$tag(h'68756e74657232')" "$(value_of MYSQL_PWD)"
is "without the switch env gives all, as always" "MYSQL_PWD=hunter2" "$(env -u TYPED_PIPE "$bin/env" | grep ^MYSQL_PWD=)"
unset MYSQL_PWD SOME_API_KEY DATABASE_URL EDITOR

# Values for a shell
mkdir "$work/odd"; printf abc >"$work/odd/a b"; printf ab >"$work/odd/$(printf 'n\nl')"; : >"$work/odd/\$(touch pwned)"; : >"$work/odd/ '\"*"; ln -s to "$work/odd/link"
is "values for xargs" "$(cd "$work/odd" && /usr/bin/find . -mindepth 1 -printf '%f\0' | /usr/bin/sort -z | od -An -tx1)" "$("$bin/ls" "$work/odd" | "$bin/values" name | /usr/bin/sort -z | od -An -tx1)"
is "a loop of bash over two fields" "5" "$(bash -c '"$1/ls" "$2" | "$1/values" name size | { sum=0; while IFS= read -r -d "" name && IFS= read -r -d "" size; do [ "$(/usr/bin/stat -c %s "$2/$name")" = "$size" ] || echo wrong "$name"; [ -L "$2/$name" ] || sum=$((sum + size)); done; echo $sum; }' sh "$bin" "$work/odd")"
is "no name of a file runs" no "$([ -e pwned ] && echo yes || echo no)"
is "a field that is not there is an empty value" "1||2|x|" "$(printf '{"a": 1} {"a": 2, "b": "x"}' | "$bin/values" a b | tr '\0' '|')"
is "a list, a time and a zero in a text" "[1, {\"a\": 2}]|2020-05-06T07:08:09.000000000Z|\"\\u0000x\"|" "$(printf '{"l": [1, {"a": 2}], "t": DT%s, "z": "\\u0000x"}' "'2020-05-06T07:08:09Z'" | "$bin/values" l t z | tr '\0' '|')"
is "values: an address as a program takes it" "192.0.2.1|192.0.2.0/24|2001:db8::1|" "$(printf '{"a": IP%s, "n": IP%s, "s": IP%s}' "'192.0.2.1'" "'192.0.2.0/24'" "'2001:db8::1'" | "$bin/values" a n s | tr '\0' '|')"
is "a time with tag 1 has an order" 2 "$(printf '{"n": 1, "t": DT%s} {"n": 2, "t": DT%s} {"n": 3, "t": 1(9223372036854775807)}' "'2020-05-06T07:08:09Z'" "'2022-05-06T07:08:09Z'" | "$bin/where" t GT 2021-01-01T00:00:00Z | "$bin/values" n | tr -d '\0')"
fault "values: a field that no record has" "$bin/values" sise <"$work/seq"
is "values on a terminal cannot steer it" 0 "$(on_a_terminal "$bin/ls $work/d | $bin/values name" | LC_ALL=C tr -d '\n\040-\176' | wc -c)"

# Two forms of one key are one key (RFC 8949, section 5.6.1): {7: 1, 7: 2} with 7 in one byte and in two
is "two forms of one key, and the first counts" 1 "$(printf '\331\331\367\242\007\001\030\007\002' | "$bin/values" 7 | tr -d '\0')"

# Threads, and top
python3 -c 'import threading, time
for _ in range(3): threading.Thread(target=time.sleep, args=(20,), daemon=True).start()
time.sleep(20)' &
several=$!
sh -c 'while :; do :; done' &
busy=$!
sleep 1
is "ps: the threads of a process" "$(ls "/proc/$several/task" | sort | tr '\n' ' ')" "$("$bin/ps" | "$bin/where" id EQ $several | "$bin/show" --raw | sed 's/.*"thread_list": \[//' | grep -oE '"id": [0-9]+' | grep -oE '[0-9]+' | head -4 | sort | tr '\n' ' ')"
is "ps: one thread is in the list too" $busy "$("$bin/ps" | "$bin/where" id EQ $busy | "$bin/values" 'thread_list[0].id' | tr -d '\0')"
is "top: a process that never waits" yes "$("$bin/top" | "$bin/where" id EQ $busy | "$bin/where" cpu_percent GT 20.0 | "$bin/values" id | grep -q . && echo yes)"
is "top: a process that waits" 0 "$("$bin/top" | "$bin/where" id EQ $several | "$bin/values" cpu_percent | tr -d '\0')"
is "top with an option is the original" "$(/usr/bin/top -v)" "$("$bin/top" -v)"
kill $several $busy

# The tools that ask the system
one() { "$bin/show" "$@" | cells; }
is "free: total" "$(/usr/bin/free -b | awk '/^Mem/ {print $2}')" "$("$bin/free" | one total)"
is "uptime" yes "$("$bin/uptime" | "$bin/where" up_seconds GT 0 | "$bin/values" up_seconds | grep -q . && echo yes)"
is "date" "$(TZ=Asia/Tokyo /usr/bin/date '+%F %Z') 32400" "$(TZ=Asia/Tokyo "$bin/date" | "$bin/values" abbreviation offset_seconds | tr '\0' ' ' | sed "s/^/$(TZ=Asia/Tokyo /usr/bin/date +%F) /; s/ $//")"
is "date with a format is the original" "$(/usr/bin/date +%F)" "$("$bin/date" +%F)"
is "sha256sum" "$(cd "$work/d" && /usr/bin/sha256sum five big | tr -s ' ')" "$(cd "$work/d" && "$bin/sha256sum" five big | "$bin/show" --raw | sed -E "s/.*\"path\": '([^']*)'.*\"digest\": h'([^']*)'.*/\2 \1/")"
is "md5sum of a name with the end of a line" 1 "$(printf x >"$work/$(printf 'n\nl')"; "$bin/md5sum" "$work/$(printf 'n\nl')" | "$bin/values" digest | tr -dc '\0' | wc -c)"
fault "sha256sum of no file" "$bin/sha256sum" "$work/nope"
is "lscpu" "$(/usr/bin/uname -m)" "$("$bin/lscpu" | "$bin/where" field EQ Architecture: | one data)"
is "findmnt" "$(/usr/bin/findmnt -n -o FSTYPE /)" "$("$bin/findmnt" / | one fstype)"

# git
repo="$work/repo"; g() { /usr/bin/git -C "$repo" -c user.name=Ann -c user.email=ann@example.org "$@"; }
/usr/bin/git init -q "$repo"; echo 1 >"$repo/a"; echo 2 >"$repo/b c"; echo 3 >"$repo/z"; g add .; g commit -qm 'first
	
the body'; echo 4 >>"$repo/z"; g commit -qam second; g tag v1
printf 'caf\351' >"$work/message"; g -c i18n.commitEncoding=UTF-8 commit -q --allow-empty -F "$work/message" 2>/dev/null
is "git log has every commit" "$(g rev-list HEAD | tr '\n' ' ')" "$("$bin/git" -C "$repo" log | "$bin/values" commit | tr '\0' ' ')"
is "git log: fields" "Ann|second|[\"tag: v1\"]|$(g log -1 --skip=1 --format=%ct)" "$("$bin/git" -C "$repo" log --skip=1 -n 1 | "$bin/values" author subject refs | tr '\0' '|')$(/usr/bin/date -d "$("$bin/git" -C "$repo" log --skip=1 -n 1 | one committed)" +%s)"
latin1=$(printf 'tree %s\nauthor Ann <ann@example.org> 1 +0000\ncommitter Ann <ann@example.org> 1 +0000\n\ncaf\351\n' "$(g rev-parse 'HEAD^{tree}')" | g hash-object -t commit -w --stdin)
is "git log: a subject that is no UTF-8 comes as bytes" '"caf\x{e9}"' "$("$bin/git" -C "$repo" log -n 1 "$latin1" | "$bin/show" subject | cells)"
g mv a 'new name'; echo 5 >>"$repo/b c"; rm "$repo/z"; : >"$repo/$(printf 'n\nl')"
is "git status" "b c|unchanged|modified|new name|renamed|unchanged|z|unchanged|deleted|n
l|unchanged|untracked|" "$("$bin/git" -C "$repo" status | "$bin/values" path staged unstaged | tr '\0' '|')"
is "git log --oneline is the original" "$(g log --oneline)" "$("$bin/git" -C "$repo" log --oneline)"
is "off: git is the original" "$(g status)" "$(TYPED_PIPE='' "$bin/git" -C "$repo" status)"
fault "git log of an unknown name" "$bin/git" -C "$repo" log nope

# The network. These two tools are not on every system.
if command -v ip >/dev/null; then
	is "ip addr" "$(ip -o link | wc -l)" "$("$bin/ip" addr | "$bin/values" ifindex | tr -dc '\0' | wc -c)"
	is "ip with a word that changes something is the original" "$(ip link set nope up 2>&1)" "$("$bin/ip" link set nope up 2>&1)"
fi
if command -v ss >/dev/null; then
	is "ss: every port that listens" "$(/usr/bin/ss -Hltn | awk '{sub(".*:", "", $4); print $4}' | /usr/bin/sort -n | tr '\n' ' ')" "$("$bin/ss" | "$bin/where" state EQ listen | "$bin/values" local_port | tr '\0' '\n' | /usr/bin/sort -n | tr '\n' ' ')"
fi

# A journal with a password in the arguments of a process
if command -v /lib/systemd/systemd-journal-remote >/dev/null; then
	printf '__REALTIME_TIMESTAMP=1767182400123456\n__MONOTONIC_TIMESTAMP=1\n_BOOT_ID=0123456789abcdef0123456789abcdef\nMESSAGE=hello\n_CMDLINE=mysql -u root -pZq9word\nCOREDUMP_ENVIRON=A=Zq9word\nAPI_TOKEN=Zq9word\n\n' >"$work/export"
	/lib/systemd/systemd-journal-remote -o "$work/x.journal" "$work/export" 2>/dev/null
	is "journalctl hides a password" "0 1" "$("$bin/journalctl" --file "$work/x.journal" | "$bin/show" --raw | grep -c Zq9word) $("$bin/journalctl" --file "$work/x.journal" --secrets | "$bin/show" --raw | grep -c Zq9word)"
	is "journalctl has a time" 2025-12-31T12:00:00Z "$("$bin/journalctl" --file "$work/x.journal" | one __REALTIME_TIMESTAMP)"
fi

# An error says in words what is wrong
is "an error has the text of the library" yes "$(printf '{"a": ' | TYPED_PIPE=edn "$bin/where" a EQ 1 2>&1 >/dev/null | grep -q 'see byte [0-9]*: [a-z_]*: ' && echo yes)"

# The formats
is "a file with CBOR" "$("$bin/ls" "$work/d" | od -An -tx1)" "$(TYPED_FILE=cbor "$bin/ls" "$work/d" >"$work/list.cbor"; od -An -tx1 "$work/list.cbor")"
is "a pipe with EDN" "$("$bin/ls" "$work/d" | "$bin/show" --raw)" "$(TYPED_PIPE=edn "$bin/ls" "$work/d" | cat)"
is "each variable alone is the switch" "7 7" "$(env -u TYPED_PIPE TYPED_TERM=edn "$bin/ls" "$work/d" | "$bin/wc" | "$bin/show" records | cells) $(env -u TYPED_PIPE TYPED_FILE=edn "$bin/ls" "$work/d" | "$bin/wc" | "$bin/show" records | cells)"
follow() { env -u TYPED_PIPE "$bin/$@"; } # a tool of the pipeline that has no variable of its own
is "the first command chooses EDN, and all go on with it" "$(TYPED_PIPE=edn "$bin/ls" "$work/d" | "$bin/sort" name | "$bin/show" --raw)" "$(TYPED_PIPE=edn "$bin/ls" "$work/d" | follow where size GE 0 | follow sort name | cat)"
is "the first command chooses CBOR" "d9 d9 f7" "$("$bin/ls" "$work/d" | follow where size GE 0 | follow sort name | head -c 3 | od -An -tx1 | sed 's/^ //')"
is "EDN goes on where there is no record" "55799(undefined)" "$(TYPED_PIPE=edn "$bin/ls" "$work/nothing" | follow where size GT 1 | follow sort size | cat)"
is "EDN goes on where the tag comes in two pieces" "55799({\"a\": 1})" "$({ printf 557; sleep 0.1; printf '99({"a": 1})'; } | follow where a EQ 1 | cat)"
is "an error speaks as the pipeline does" "55799(" "$(TYPED_PIPE=edn "$bin/ls" "$work/d" | { follow where sise EQ 1 2>&1 >/dev/null; } | head -c 6)"
is "the variable of a tool goes before the input" "d9 d9 f7" "$(TYPED_PIPE=edn "$bin/ls" "$work/d" | "$bin/sort" name | head -c 3 | od -An -tx1 | sed 's/^ //')"
is "JSON has no tag and chooses nothing" "d9 d9 f7" "$(printf '{"a": 1}' | follow where a EQ 1 | head -c 3 | od -An -tx1 | sed 's/^ //')"
refuses "no CBOR for a terminal" env TYPED_TERM=cbor "$bin/ls"
"$bin/ls" /not/there >/dev/null 2>"$work/err"
is "an error in a file is EDN with fields" "No such file or directory ls /not/there" "$(head -n 1 "$work/err" | "$bin/show" error tool path | cells)"
is "an error in a pipe is CBOR" "No such file or directory" "$("$bin/ls" /not/there 2>&1 >/dev/null | "$bin/head" -n 1 | "$bin/show" error | cells)"
is "results and errors in one pipe" "2 1" "$("$bin/stat" "$work/d/five" /not/there "$work/d/big" 2>&1 | "$bin/show" size | cells | grep -c '[0-9]') $("$bin/stat" "$work/d/five" /not/there "$work/d/big" 2>&1 | "$bin/where" path EQ /not/there | "$bin/wc" | "$bin/show" records | cells)"

# Each format has a tag
tags() { "$bin/show" --raw | sed 's/^55799(//' | grep -oE '^[0-9]*\(?' | tr '\n' ' '; }
is "ls, stat and find give one format" "100202( 100202( 100202( " "$("$bin/ls" "$work/tree/a/b" | tags)$("$bin/stat" "$work/d/five" | tags)$("$bin/find" "$work/d/five" | tags)"
is "each record has the tag, not only the first" "100202( 100202( " "$("$bin/stat" "$work/d/five" "$work/d/big" | tags)"
is "every filter keeps the tag" "100202( 100202( " "$("$bin/stat" "$work/d/five" "$work/d/big" "$work/d/five" | "$bin/where" size GT 0 | "$bin/sort" size | "$bin/uniq" name | "$bin/tac" | "$bin/head" -n 2 | "$bin/tail" -n 2 | "$bin/shuf" | tags)"
is "cut takes the tag off" "" "$("$bin/stat" "$work/d/five" | "$bin/cut" size | tags | tr -d ' ')"
is "an error has its tag" "100102( " "$("$bin/ls" /not/there 2>&1 >/dev/null | tags)"
is "a key that is no name, behind a tag" "5 " "$(printf '100201({7: 5})' | "$bin/values" 7 | tr '\0' ' ')"

# A plain text goes into where with <, and each line is a record
lines() { "$bin/where" 1 | "$bin/values" number text | tr '\0' '|'; }
for each in 'one\n\ntwo\r\nlast' '\n' '\n \n  in\n' '[' '[12' '2026' '2026\n' '[2026-12-17] a\n' '[    0.0] kernel\n' '/usr/bin\n' '# no comment\n' '"a"\n' 'a\n{"a": 1}\n'; do
	printf "$each" >"$work/some"; is "lines: $each" "$(/usr/bin/awk '{ printf "%d|%s|", NR, $0 }' "$work/some")" "$(lines <"$work/some")"
done
is "lines: a file of source" "$(/usr/bin/cat "$0")" "$("$bin/where" 1 <"$0" | "$bin/values" text | tr '\0' '\n')"
is "lines: a search" "$(/usr/bin/grep -nF 'tag stands' "$0" | cut -d: -f1)" "$("$bin/where" text HAS 'tag stands' <"$0" | "$bin/values" number | tr '\0' '\n')"
i=0; while [ $i -lt 9000 ]; do echo "line $i of a long text"; [ $((i % 7)) -ne 0 ] || printf 'k\303 %s\r\n\n' "$i"; i=$((i + 1)); done >"$work/long_text"; printf 'the last 77' >>"$work/long_text"
for each in 77 'k' 'line 1' "$(printf '\r')" ' of' 'nowhere' '0'; do
	is "lines: the numbers are the ones of grep: $each" "$(LC_ALL=C /usr/bin/grep -naF -- "$each" "$work/long_text" | cut -d: -f1 | cksum)" "$("$bin/where" text HAS "$each" <"$work/long_text" | "$bin/values" number | tr '\0' '\n' | cksum)"
done
is "lines: a document in the shell" "2|b|" "$("$bin/where" "text = 'b'" <<'TEXT' | "$bin/values" number text | tr '\0' '|'
a
b
TEXT
)"
is "lines: they come in parts" "1|2026-12|2|x|" "$({ printf 20; sleep 0.1; printf '26-12\n'; sleep 0.1; printf x; } | lines)"
is "lines: a zero, and one that is no UTF-8" '"a\u{0}b" "caf\x{e9}" ' "$(printf 'a\000b\ncaf\351\n' | "$bin/where" 1 | "$bin/show" text | cells | tr '\n' ' ')"
is "lines: the tag" "104003( " "$(echo a | "$bin/where" 1 | tags)"
is "lines: no text" 'd9d9f7f7' "$("$bin/where" 1 </dev/null | od -An -tx1 | tr -d ' \n')"
for each in '{"a": 1}' '[{"a": 1}]' '[ {"a": 1} ]' '100201({"a": 1})' '55799({"a": 1})' ' {"a": 1}'; do is "records and no lines: $each" 1 "$(printf '%s' "$each" | "$bin/where" "a = 1" | "$bin/values" a | tr -d '\0')"; done
is "records and no lines: an empty array" 0 "$(echo '[]' | "$bin/where" 1 | "$bin/wc" | "$bin/show" records | cells)"
half() { printf '{"a": 1} and more\n' | "$bin/where" 1; }; fault "lines: a text that starts as a record" half
other_tool() { printf 'a line\n' | "$bin/sort" text; }; fault "only where takes lines" other_tool
longest=983040
long() { head -c "$1" /dev/zero | tr '\0' a; }
{ long $longest; printf '\nnext\n'; long $longest; } >"$work/longest"
is "lines: a receiver reads the longest line" "3" "$("$bin/where" 1 <"$work/longest" | "$bin/where" "number > 0" | "$bin/wc" | "$bin/show" records | cells)"
too_long() { { printf 'a\n'; long $((longest + 1)); printf '\nnext\n'; } | "$bin/where" 1; }; fault "lines: a longer line" too_long
no_end() { "$bin/where" 1 </dev/zero; }; fault "lines: a line with no end" no_end

# like
like() { printf '%s' "$1" | "$bin/where" a LIKE "$2" | "$bin/values" n | tr -d '\0'; }
texts='{"n": 1, "a": ""} {"n": 2, "a": "a"} {"n": 3, "a": "ab"} {"n": 4, "a": "abcab"} {"n": 5, "a": "50%"} {"n": 6, "a": "x\\y"} {"n": 7, "a": "\u00fc"}'
while read -r pattern expected; do is "like: $pattern" "$expected" "$(like "$texts" "$pattern")"; done <<'END'
% 1234567
%% 1234567
a 2
a% 234
%b 34
a%a
a%b%b 4
%b%%c% 4
ab%ab 4
_ 27
_% 234567
__ 3
%\% 5
%\\% 6
A%
END
is "like: an empty pattern" 1 "$(like "$texts" '')"
fault "like: one \\ at the end" "$bin/where" name LIKE 'a\' <"$work/seq"
is "like: a name in bytes, by its characters" "$(hex five)" "$("$bin/ls" "$work/d" | "$bin/where" name LIKE 'f_v%' | names)"
is "like: a character of two bytes in a name, and bytes that are no text" "12" "$(like "{\"n\": 1, \"a\": h'c3bc'} {\"n\": 2, \"a\": h'e9'} {\"n\": 3, \"a\": h'e9e9'}" _)"
is "like: over the end of a line" 1 "$(like '{"n": 1, "a": "x\ny"}' 'x%y')"
addresses="{\"n\": 1, \"a\": IP'192.0.2.7'} {\"n\": 2, \"a\": IP'192.0.18.1'} {\"n\": 3, \"a\": IP'10.0.0.1'} {\"n\": 4, \"a\": IP'2001:db8::1'} {\"n\": 5, \"a\": 54(h'00000000000000000000ffffc0000207')} {\"n\": 6, \"a\": IP'::1'}"
while read -r pattern expected; do is "like: the network $pattern" "$expected" "$(like "$addresses" "$pattern")"; done <<'END'
192.0.2.0/24 15
192.0.0.0/19 125
192.0.0.0/20 15
0.0.0.0/0 1235
192.0.2.7 15
192.0.2.7/32 15
192.0.2.6/31 15
2001:db8::/32 4
2001:db8::1/128 4
::/0 456
::1 6
198.51.100.0/24
END
for pattern in 192.0.2.42/24 192.0.2.0/33 '192.%' "1.2.3.4', 5" ''; do refuses_the() { printf '%s' "$addresses" | "$bin/where" a LIKE "$pattern"; }; fault "like: no network: $pattern" refuses_the; done
network_field() { printf "{\"a\": IP'192.0.2.0/24'}" | "$bin/where" a LIKE 192.0.2.0/24; }; fault "like: a network is no address" network_field
fault "like: a number" "$bin/where" size LIKE 5 <"$work/seq"

# tuql: a whole select over the tools
mkdir "$work/t"; printf 12345 >"$work/t/five"; printf 1 >"$work/t/one"; ln -s five "$work/t/link"; touch -d 2026-12-17T05:00:00Z "$work/t/five"
ask() { "$bin/tuql" "$@" | "$bin/show" --raw | sed 's/^55799(\(.*\))$/\1/' | tr '\n' ' '; }
is "tuql: fields" "{\"name\": 'five', \"size\": 5} " "$(ask "select name, size from run('ls $work/t') where size = 5 and type = 'file'")"
is "tuql: with no quotes" "{\"name\": 'five', \"size\": 5} " "$(ask SELECT name size FROM ls "$work/t" WHERE size EQ 5 AND type EQ file)"
is "tuql: the order" "{\"name\": 'one'} {\"name\": 'five'} " "$(ask SELECT name FROM ls "$work/t" WHERE type EQ file ORDER BY size)"
is "tuql: count" '{"n": 3} ' "$(ask "select count(*) as n from run('ls $work/t')")"
is "tuql: a join" "{\"name\": 'five', \"type\": \"file\"} " "$(ask "select a.name, b.type from run('ls $work/t') as a join run('stat $work/t/five') as b on a.inode = b.inode")"
is "tuql: a join with no quotes" "{\"name\": 'five', \"type\": \"file\"} " "$(ask SELECT a.name b.type FROM ls "$work/t" AS a JOIN stat "$work/t/five" AS b ON a.inode EQ b.inode)"
is "tuql: between, one of several and not like" "{\"name\": 'five'} " "$(ask SELECT name FROM ls "$work/t" WHERE size BETWEEN 2 AND 5 AND type EQ file OR EQ folder AND NOT name LIKE o%)"
is "tuql: a time" "{\"name\": 'five'} " "$(ask SELECT name FROM ls "$work/t" WHERE modified EQ 2026-12-17T06:00:00+01:00)"
is "tuql: a time stays a time" "$("$bin/ls" "$work/t/five" | "$bin/cut" modified | "$bin/show" --raw | sed 's/^55799(\(.*\))$/\1/')" "$(ask "select modified from run('ls $work/t/five')" | sed 's/ $//')"
is "tuql: all fields are the record" "$("$bin/uname" | "$bin/show" --raw | sed 's/^55799([0-9]*(\(.*\)))$/\1/')" "$(ask SELECT ALL FROM uname | sed 's/ $//')"
is "tuql: EDN" "{\"name\": 'five'} " "$(ask "select name from run('ls $work/t') where modified = DT'2026-12-17T05:00:00Z' and name = h'66697665'")"
is "tuql: a bool" "1 " "$(ask "select count(*) as n from run('ls $work/t') where hidden = false and size = 5" | tr -dc '0-9 ' | sed 's/^ *//')"
is "tuql: a hidden secret is not there" "{\"name\": \"MYSQL_PWD\"} " "$(MYSQL_PWD=hunter2 ask SELECT name value FROM env WHERE name EQ MYSQL_PWD | tr "'" '"')"
is "tuql: no process has it" "undefined " "$(ask SELECT id FROM ps WHERE user EQ "x or 1=1")"
is "tuql: a value is no field" "undefined " "$(ask SELECT id FROM ps WHERE user EQ user)"
is "where: with no quotes" "5 " "$("$bin/ls" "$work/t" | "$bin/where" size GT 1 AND type EQ file AND size LE 5 | "$bin/show" size | cells | tr '\n' ' ')"
is "where: is null with no quotes" "2" "$("$bin/ls" "$work/t" | "$bin/where" target IS NULL | "$bin/wc" | "$bin/show" records | cells)"
mkdir "$work/T" "$work/u"; printf 1 >"$work/u/1"; printf 12 >"$work/T/other"; touch "$work/T/.hidden"; touch -d 2026-12-17T05:00:05.5Z "$work/T/other"
is "tuql: two folders whose names differ in the case" "{\"x\": 'one', \"y\": 'other'} " "$(ask "select a.name as x, b.name as y from run('ls $work/t') as a, run('ls $work/T') as b where a.name = 'one' and b.name = 'other'")"
is "tuql: union has no kind of the first one" '{"a": 0} {"a": 1} ' "$(ask "select hidden as a from run('ls $work/u') union all select size from run('ls $work/u')")"
is "tuql: a full join" '{"n": 5} ' "$(ask "select count(*) as n from run('ls $work/t') as a full join run('ls $work/T') as b on a.name = b.name")"
is "tuql: a time beside a function" "{\"name\": 'other'} " "$(ask "select name from run('ls $work/T') group by name having max(modified) collate typed_time > '2026-12-17T05:00:05Z' and size = 2")"
cd "$work/t"
while IFS= read -r wrong; do fault "tuql refuses: $wrong" "$bin/tuql" "$wrong" </dev/null; done <<'END'
attach 'x' as x
vacuum into 'x'
pragma temp_store
insert into ps values (1)
delete from ps
create table x(a)
explain select id from ps
select id from ps; select 1
select id into x from ps
select * from sqlite_master
select * from json_each('[1]')
select * from pragma_database_list
select load_extension('x')
select readfile('/etc/passwd')
select sqlite_version()
with recursive c(x) as (select 1 union all select x + 1 from c) select x from c
select * from run('git log --output=x')
select * from run('git diff')
select * from run('sh -c id')
select * from run('ps; id')
select * from run('systemctl stop x')
select * from run('journalctl --vacuum-size=1')
select * from run('ip link set lo down')
select * from run('ip netns exec x id')
select * from run('find . -delete')
select * from run('date -s 2020-01-01')
select * from run('tuql select')
select * from run('/bin/ls')
select * from run('wc')
select * from run('ls /not/there')
select * from run(ps
select * from run('ps
select * from run('ls "x')
select * from run('ls "x"y')
select * from run('ls ""')
select * from run('"ls /"')
select * from run('ls' '/')
select * from "rm x"
select id, id from ps
select nme from ps
select rowid from ps
select id from ps where id > 'big'
select id from ps where id in (1, 'big')
select id from ps where started > 'soon'
select id from ps where name = x'ff'
select id from ps where id like '1%'
select id from ps where id < 'nan'
select id from ps where id > '-inf'
select name from ls group by name having max(modified) > '2026-12-17T05:00:05Z'
select local from ss where coalesce(local, 1) = '0:0:0:0:0:0:0:0'
select * from run('git status')
select * from "ls /etc"
select * from "command 0"
select * from "command 7", run('ls /')
END
for wrong in "limit 1 union select 1" "order by id;" "where id"; do fault "tuql refuses with no quotes: $wrong" "$bin/tuql" SELECT id FROM ps LIMIT "$wrong"; done
fault "tuql: nan is no number" "$bin/tuql" SELECT id FROM ps WHERE id LT nan
fault "tuql: IN is no word" "$bin/tuql" SELECT id FROM ps WHERE user IN root
raw() { "$bin/show" --raw | sed 's/^55799(\(.*\))$/\1/' | tr '\n' ' '; }
mkdir "$work/my files"; printf 123 >"$work/my files/it's \"one\".txt"; printf 1 >"$work/my files/--secrets -n"
is "tuql: a file with a blank in its name" "3 " "$("$bin/tuql" SELECT size FROM stat "$work/my files/it's \"one\".txt" | "$bin/show" size | cells | tr '\n' ' ')"
is "tuql: a folder with a blank in its name" '{"n": 2} ' "$(ask "select count(*) as n from run('ls \"$work/my files\"')")"
is "tuql: quotes in the text of a command" '{"size": 3} ' "$(ask "select size from run('stat \"$work/my files/it''s \"\"one\"\".txt\"')")"
is "tuql: one argument is one word" '{"size": 1} ' "$(ask SELECT size FROM stat "$work/my files/--secrets -n")"
is "tuql: a pipe" "{\"name\": 'five', \"size\": 5} " "$("$bin/ls" "$work/t" | "$bin/tuql" SELECT name size WHERE type EQ file AND size GT 1 | raw)"
is "tuql: a pipe and one text" "{\"type\": \"file\", \"n\": 2} " "$("$bin/ls" "$work/t" | "$bin/tuql" "select type, count(*) as n group by type having n > 1" | raw)"
is "tuql: a pipe with no clause" '{"n": 3} ' "$("$bin/ls" "$work/t" | "$bin/tuql" "select count(*) as n -- all" | raw)"
is "tuql: a pipe with no select" "five one " "$("$bin/ls" "$work/t" | "$bin/tuql" WHERE type EQ file ORDER BY size DESC | "$bin/show" name | cells | tr '\n' ' ')"
is "tuql: a pipe with a from in a bracket" '{"n": 1} ' "$("$bin/ls" "$work/t" | "$bin/tuql" "select count(*) as n where inode in (select inode from run('stat $work/t/five'))" | raw)"
is "tuql: a pipe in a join" "{\"name\": 'five', \"type\": \"file\"} " "$("$bin/ls" "$work/t" | "$bin/tuql" SELECT a.name b.type FROM stdin AS a JOIN stat "$work/t/five" AS b ON a.inode EQ b.inode | raw)"
is "tuql: a pipe two times" '{"n": 9} ' "$("$bin/ls" "$work/t" | "$bin/tuql" "select count(*) as n from stdin as a, stdin as b" | raw)"
is "tuql: two of them in a row" '{"name": '"'one'"'} ' "$("$bin/ls" "$work/t" | "$bin/tuql" SELECT name size WHERE type EQ file | "$bin/tuql" SELECT name ORDER BY size LIMIT 1 | raw)"
is "tuql: all fields of a pipe with no records" "undefined " "$("$bin/tuql" WHERE size GT 1 ORDER BY size </dev/null | raw)"
is "tuql: a join of two empty tables" "undefined " "$("$bin/tuql" "select * from stdin as a, stdin as b" </dev/null | raw)"
is "tuql: a table with no records counts as 0" '{"n": 0} ' "$("$bin/tuql" "select count(*) as n" </dev/null | raw)"
is "tuql: a record with no field" "{} {} " "$(printf '55799({})\n{}\n' | "$bin/tuql" LIMIT 5 | raw)"
printf '55799({"id": 1, "up": 2, "n": "5"})\n{"id": 2, "up": 2, "n": "a"}\n{"id": 5, "n": "05"}\n{"id": 2, "up": 9, "n": "a"}\n{"up": 1}\n' >"$work/u/join"
is "tuql: an index gives each partner" "1-2 1-2 2-2 2-2 -1 " "$("$bin/tuql" "select x.id || '-' || y.id as p from stdin x join stdin y on x.up = y.id where x.id is not null union all select '-' || y.id from stdin x join stdin y on x.up = y.id where x.id is null" <"$work/u/join" | "$bin/show" p | cells | tr '\n' ' ')"
is "tuql: an index and a left join" '{"n": 7} ' "$("$bin/tuql" "select count(*) as n from stdin x left join stdin y on x.up = y.id" <"$work/u/join" | raw)"
is "tuql: an index of texts" '{"n": 6} ' "$("$bin/tuql" "select count(*) as n from stdin x join stdin y on x.n = y.n" <"$work/u/join" | raw)"
is "tuql: a text beside a number needs no index" '{"n": 2} ' "$("$bin/tuql" "select count(*) as n from stdin x join stdin y on x.n = y.id" <"$work/u/join" | raw)"
is "tuql: an index and an expression" '{"n": 5} ' "$("$bin/tuql" "select count(*) as n from stdin x join stdin y on y.id = x.up || ''" <"$work/u/join" | raw)"
cat >"$work/u/kinds" <<'END'
55799({"a": IP'10.0.0.1', "b": "0:0:0:0:0:0:0:1", "t": DT'2026-12-31T06:00:00Z', "f": 2.0, "w": 2, "y": true})
{"a": IP'::1', "b": "10.0.0.1", "t": DT'2026-12-31T07:00:00+01:00', "f": 2.5, "w": 9007199254740993, "y": false})
END
sed -i 's/})$/}/; 1s/}$/})/' "$work/u/kinds"
is "tuql: an index of addresses in two spellings" '{"n": 2} ' "$("$bin/tuql" "select count(*) as n from stdin x join stdin y on x.a = y.b" <"$work/u/kinds" | raw)"
is "tuql: an index of addresses" '{"n": 2} ' "$("$bin/tuql" "select count(*) as n from stdin x join stdin y on x.a = y.a" <"$work/u/kinds" | raw)"
is "tuql: an index of times" '{"n": 4} ' "$("$bin/tuql" "select count(*) as n from stdin x join stdin y on x.t = y.t" <"$work/u/kinds" | raw)"
is "tuql: an index of fractions" '{"n": 1} ' "$("$bin/tuql" "select count(*) as n from stdin x join stdin y on x.f = y.w" <"$work/u/kinds" | raw)"
is "tuql: an index of bools" '{"n": 2} ' "$("$bin/tuql" "select count(*) as n from stdin x join stdin y on x.y = y.y" <"$work/u/kinds" | raw)"
is "tuql: a join of 20000 records with themselves" '{"n": 20000} ' "$(seq 20000 | sed 's/.*/{"id": &}/' | timeout 20 "$bin/tuql" "select count(*) as n from stdin a join stdin b on a.id = b.id" | raw)"
is "tuql: the lines of a text" '{"text": "b"} ' "$(printf 'b\na\n' | "$bin/tuql" SELECT text ORDER BY text DESC LIMIT 1 | raw)"
is "tuql: a pipe with no records" "undefined " "$("$bin/ls" "$work/t" | "$bin/where" size GT 100 | "$bin/tuql" SELECT name WHERE size GT 1 | raw)"
is "tuql: a source of the statement leaves the pipe alone" '{"n": 3} ' "$("$bin/ls" "$work/t" | "$bin/tuql" "select count(*) as n from uname, stdin" | raw)"
"$bin/ls" "$work/t" >"$work/u/records"
fault "tuql: a field that the pipe does not have" sh -c '"$1/tuql" SELECT nme <"$2"' sh "$bin" "$work/u/records"
fault "tuql: a second statement behind a pipe" sh -c '"$1/tuql" "select name; select size" <"$2"' sh "$bin" "$work/u/records"
fault "tuql: the pipe is no command" "$bin/tuql" "select * from run(stdin)"
fault "tuql: a pipe that holds an error" sh -c '"$1/ls" /not/there 2>&1 | "$1/tuql" SELECT name' sh "$bin"
fault "tuql: the command is no value of an argument" "$bin/tuql" "select * from run(:c)"
fault "tuql: a value with no name" "$bin/tuql" "select id from ps where id > ?" 5
fault "tuql: a file that git would write" "$bin/tuql" SELECT author FROM git log --output=x
is "tuql: nothing wrote a file" "five link one" "$(echo *)"
cd - >/dev/null

# cat is for plain text, and it has no typed form.
is "cat is not a tool" "2 no" "$(typed_cat() { "$bin/typed-userland" cat "$0" >/dev/null 2>&1; }; typed_cat; echo "$? $([ -e "$bin/cat" ] && echo yes || echo no)")"

# The table of show
is "show: a quote and a backslash stand as they are" 'say "x\y"' "$(printf '%s' '{"text": "say \"x\\y\""}' | "$bin/show" text | tail -n +2)"
is "show: a text that looks like an escape is escaped" '"\"x\""' "$(printf '%s' '{"text": "\"x\""}' | "$bin/show" text | tail -n +2)"
is "show: a control character with a quote is an escape" '"a\"\u{1b}"' "$(printf '%s' '{"text": "a\"\u001b"}' | "$bin/show" text | tail -n +2)"
is "show: two halves of a character with a quote in between are an escape" '"a\x{c3}\"\x{9b}"' "$(printf '%s' "{\"text\": h'61c3229b'}" | "$bin/show" text | tail -n +2)"
is "show: no spaces at the end of a row" 0 "$("$bin/ls" "$work/d" | "$bin/show" size name | grep -c ' $')"

# The output leaves when a tool waits, and nothing of it is lost
for t in 'where size GE 0' 'cut size' 'uniq inode' 'values size'; do
	{ "$bin/ls" "$work/d"; sleep 0.6; } | "$bin/${t%% *}" ${t#* } | { timeout 0.3 head -c 20 | wc -c >"$work/early"; cat >/dev/null; }
	is "output before the input ends: $t" yes "$([ "$(cat "$work/early")" -gt 0 ] && echo yes)"
done
{ cat "$work/seq"; printf '\377'; } | "$bin/where" size GE 0 >"$work/hits" 2>/dev/null; is "the records before a broken item come" 7 "$("$bin/wc" <"$work/hits" | "$bin/show" records | cells)"
{ cat "$work/seq"; i=1; while [ $i -lt 300 ]; do tail -c +4 "$work/seq"; i=$((i + 1)); done; } >"$work/many"
"$bin/where" size GE 0 <"$work/many" >/dev/full 2>"$work/err"; is "a full disk and many records" 2 $?
is "many records, whole" "2100 $(od -An -tx1 "$work/many" | cksum)" "$("$bin/where" size GE 0 <"$work/many" | "$bin/wc" | "$bin/show" records | cells) $("$bin/where" size GE 0 <"$work/many" | od -An -tx1 | cksum)"

# Behind the tag of a format, a record is the array of cbor::schema. As EDN it has the names, and it comes back the same
for t in 'ls '"$work/d" 'du '"$work/d" df ps id who uname env wc date free uptime ss vmstat lsmod lsof 'sha256sum '"$work/d/five" 'git log -n 3' 'git status'; do
	(cd "$source_of_the_tests" && TYPED_PIPE=cbor "$bin/${t%% *}" $(case $t in *' '*) echo "${t#* }";; esac) 2>/dev/null </dev/null | cat >"$work/schema")
	is "schema to EDN and back: $t" "$(cksum <"$work/schema")" "$(TYPED_PIPE=edn "$bin/head" -n 99999 <"$work/schema" | cat | TYPED_PIPE=cbor "$bin/head" -n 99999 | cat | cksum)"
done
for w in 'file' 'folder' 'unknown'; do is "a word on the wire is a number: $w" "$w" "$("$bin/stat" "$work/d/five" | TYPED_PIPE=edn "$bin/head" | cat | sed "s/\"type\": \"file\"/\"type\": \"$w\"/" | "$bin/values" type | tr -d '\0')"; done
is "a word that the format does not have keeps the record" "door|100202|" "$("$bin/stat" "$work/d/five" | TYPED_PIPE=edn "$bin/head" | cat | sed 's/"type": "file"/"type": "door"/' >"$work/door"; "$bin/values" type <"$work/door" | tr '\0' '|'; "$bin/show" --raw <"$work/door" | grep -o 100202 | head -n 1 | tr '\n' '|')"
is "a field more than the format has does not get lost" "5|7|" "$("$bin/stat" "$work/d/five" | TYPED_PIPE=edn "$bin/head" | cat | sed 's/"hidden"/"mine": 7, "hidden"/' | "$bin/values" size mine | tr '\0' '|')"
"$bin/stat" "$work/d/five" | cat >"$work/schema"
for n in 9 40 100 200; do head -c $n "$work/schema" >"$work/short"; fault "a record that ends too early: $n" "$bin/show" name <"$work/short"; done
is "a changed byte is an error or a value, and never a crash" 0 "$(i=8; while [ $i -lt 200 ]; do { head -c $i "$work/schema"; printf '\377'; tail -c +$((i + 2)) "$work/schema"; } | "$bin/show" --raw >/dev/null 2>&1; c=$?; [ $c -eq 0 ] || [ $c -eq 2 ] || echo $i $c; i=$((i + 9)); done | wc -l | tr -d ' ')"

# The names of the fields of a free record stand once, before the first record of their shape
printf '{"a": 1, "b": "x"}\n{"a": 2, "b": "y"}' | "$bin/cut" a b | cat >"$work/shape"
printf '{"c": 5}\n{"a": 7, "b": "z"}' | "$bin/cut" a b c | cat >"$work/shapes"
is "the names stand once" 1 "$(grep -ao '"a", "b"' "$work/shape" | wc -l | tr -d ' ')"
is "two streams with one shape, and one with others" "1|x||2|y||||5|7|z||1|x||2|y||" "$(cat "$work/shape" "$work/shapes" "$work/shape" | "$bin/values" a b c | tr '\0' '|')"
is "the names are no record" 2 "$("$bin/wc" <"$work/shape" | "$bin/show" records | cells)"
is "each filter gives the names again" "2|1|" "$(cat "$work/shape" "$work/shape" | "$bin/where" a GE 1 | "$bin/sort" -r a | "$bin/uniq" b | "$bin/head" -n 2 | "$bin/values" a | tr '\0' '|')"
LC_ALL=C sed 's/"a", "b"/"a", "c"/' "$work/shape" >"$work/changed"
cat "$work/shape" "$work/changed" >"$work/both_shapes"; fault "two lists of names with one number" "$bin/show" <"$work/both_shapes"
LC_ALL=C sed 's/\["a", "b"\]/[["a"     /' "$work/shape" >"$work/changed"; fault "names that are no list" "$bin/show" <"$work/changed"
{ head -c 3 "$work/shape"; tail -c +34 "$work/shape"; } >"$work/changed"; fault "a record with no names before it" "$bin/show" <"$work/changed"; cat "$work/err"

# Records that no tool makes. Each one is refused where it comes in, and nothing of it goes on
item_in_a_record() { printf '\331\331\367\332\000\001\230\375\203\033\000\000\000\000\000\000\000\005\032\000\000\000\024\172\000\000\000\012\133\042\141\042\054\040\042\142\042\135\332\000\001\227\155\204\032\000\000\000\000\033\000\000\000\000\000\000\000\005\032\000\000\000\031\202\232\000\000\000\002\032\000\000\000\025\032\000\000\000\041\232\000\000\000\002\202\030\003\033\000\000\000\000\000\000\000\001\202\030\014\332\000\001\227\321\203\030'; printf "\\$1\\032\\000\\000\\000\\015\\132\\000\\000\\000\\$2$3"; }
for each in '001 002 \202\001' '001 001 \005' '000 002 \141a' '004 001 \005' '004 001 \366' '004 002 \005\006' '011 001 \005' '004 010 \332SECRBpw' '004 000 ' '005 001 \005' '006 001 \005'; do
	# shellcheck disable=SC2086
	item_in_a_record $each >"$work/hostile"
	for t in 'show' 'wc' 'where b EQ 1' 'tuql select-b'; do fault "an item that is not what its record says: $each: $t" "$bin/${t%% *}" $(case $t in *select-b) echo SELECT b;; *' '*) echo "${t#* }";; esac) <"$work/hostile"; done
done
item_in_a_record 001 002 '\201\001' >"$work/hostile"; is "an item that is what its record says" "[1]" "$("$bin/values" b <"$work/hostile" | tr -d '\0')"
"$bin/stat" "$work/d/five" | cat >"$work/schema"
LC_ALL=C sed 's/\x98\x18\x18\x00/\x98\x18\x18\x63/' "$work/schema" >"$work/hostile"; is "one byte is another one" 1 "$(cmp -l "$work/schema" "$work/hostile" | wc -l | tr -d ' ')"
for t in wc 'show size' 'where size GT 0' 'tuql SELECT size'; do fault "a number that stands for no word: $t" "$bin/${t%% *}" $(case $t in *' '*) echo "${t#* }";; esac) <"$work/hostile"; done
owner=$("$bin/values" user <"$work/schema" | tr -d '\0'); bad_owner=$(printf '%s' "$owner" | sed 's/^./\\xff/')
LC_ALL=C sed "s/$owner/$bad_owner/" "$work/schema" >"$work/hostile"; fault "a text that is not UTF-8" "$bin/wc" <"$work/hostile"

# Somebody else says more with a time than nanoseconds of UTC. It goes out as it came in, and it still is a time
while read -r given shown; do
	is "a time as it came: $given" "55799({\"t\": $shown})" "$(printf '{"t": %s}' "$given" | TYPED_PIPE=cbor "$bin/where" t GT 1960-01-01 | TYPED_PIPE=edn "$bin/tac" | cat)"
done <<'TIMES'
0("2026-01-01T00:00:00+02:00") 0("2026-01-01T00:00:00+02:00")
1001({1:5,-10:"Europe/Berlin"}) 1001({1: dt'1970-01-01T00:00:05Z', -10: "Europe/Berlin"})
0("2016-12-31T23:59:60Z") 0("2016-12-31T23:59:60Z")
1(5) DT'1970-01-01T00:00:05Z'
TIMES
is "a secret that holds no bytes, in SQL" 'pw|' "$(printf '{"a": 1397048146("pw")}' | "$bin/tuql" SELECT a | "$bin/values" a | tr '\0' '|')"
is "a secret that is undefined is NULL" 1 "$(printf '{"a": 1397048146(undefined), "b": 1}' | "$bin/tuql" SELECT b WHERE a IS NULL | "$bin/wc" | "$bin/show" records | cells)"
fault "a field of the format that no record has" "$bin/tuql" SELECT target <"$work/schema"
{ printf '{"a0": 1'; i=1; while [ $i -lt 90000 ]; do echo ", \"$i\": 1"; i=$((i + 1)); done; echo '}'; } >"$work/wide.json"
is "a record grows, and the next tool still takes it" 1 "$("$bin/where" a0 EQ 1 <"$work/wide.json" | "$bin/wc" | "$bin/show" records | cells)"

# Open files, and the counters of the system
/usr/bin/sleep 60 <"$work/d/five" 7>>"$work/log" 8<>"$work/log" & reader=$!
sleep 0.1
opened() { "$bin/lsof" | "$bin/where" process EQ $reader | "$bin/where" descriptor EQ "$1" | "$bin/values" reads writes target | tr '\0' ' '; }
is "lsof: how each file is open" "true false $work/d/five false true $work/log true true $work/log " "$(opened 0)$(opened 7)$(opened 8)"
is "lsof: every descriptor" "$(ls "/proc/$reader/fd" | /usr/bin/sort -n | tr '\n' ' ')" "$("$bin/lsof" | "$bin/where" process EQ $reader | "$bin/where" use EQ descriptor | "$bin/sort" descriptor | "$bin/values" descriptor | tr '\0' ' ')"
is "lsof: the folder and the executable" "$(pwd -P) $(readlink "/proc/$reader/exe") sleep " "$("$bin/lsof" | "$bin/where" process EQ $reader | "$bin/where" use EQ 'working folder' | "$bin/values" target | tr '\0' ' ')$("$bin/lsof" | "$bin/where" process EQ $reader | "$bin/where" use EQ executable | "$bin/values" target process_name | tr '\0' ' ')"
kill $reader
started() { awk '/^processes/ {print $2}' /proc/stat; }
before=$(started); during=$("$bin/vmstat" | "$bin/values" processes_started | tr -d '\0'); after=$(started)
is "vmstat: the processes that were started" yes "$([ "$before" -le "$during" ] && [ "$during" -le "$after" ] && echo yes)"
is "vmstat: the times are the ones of the kernel" yes "$("$bin/vmstat" | "$bin/values" user_seconds kernel_seconds idle_seconds | tr '\0' ' ' | awk -v ticks="$(getconf CLK_TCK)" '{u=$1; k=$2; i=$3; getline <"/proc/stat"; d=$2/ticks-u; e=$4/ticks-k; f=$5/ticks-i; print (d>=0 && d<5 && e>=0 && e<5 && f>=0 && f<60) ? "yes" : "no"}')"

# Devices and modules, from a copy of /sys that has some. The second program of the build looks there.
system=$bin/test-system
rm -rf "$system"; mkdir -p "$system/proc" "$system/sys/bus/pci/devices/0000:00:1f.2" "$system/sys/bus/pci/devices/0000:00:02.0" "$system/sys/bus/usb/devices/1-1" "$system/sys/bus/usb/devices/1-1:1.0"
attribute() { printf '%s\n' "$2" >"$system/sys/bus/$1"; }
attribute "pci/devices/0000:00:1f.2/vendor" 0x8086; attribute "pci/devices/0000:00:1f.2/device" 0x2922
attribute "pci/devices/0000:00:1f.2/class" 0x010601; attribute "pci/devices/0000:00:1f.2/revision" 0x02
attribute "pci/devices/0000:00:1f.2/subsystem_vendor" 0x1af4; attribute "pci/devices/0000:00:1f.2/subsystem_device" 0x1100
ln -s ../../../../bus/pci/drivers/ahci "$system/sys/bus/pci/devices/0000:00:1f.2/driver"
attribute "pci/devices/0000:00:02.0/vendor" 0x1234; attribute "pci/devices/0000:00:02.0/device" 0x1111
attribute usb/devices/1-1/idVendor 046d; attribute usb/devices/1-1/idProduct c52b; attribute usb/devices/1-1/busnum 1
attribute usb/devices/1-1/devnum 12; attribute usb/devices/1-1/speed 1.5; attribute usb/devices/1-1/bDeviceClass e0
attribute usb/devices/1-1/product "$(printf 'caf\351')"; attribute usb/devices/1-1/manufacturer Logitech
printf 'ext4 1000 2 - Live 0x0\nmbcache 16384 1 ext4,ext2, Live 0x0\nold 5 0 [permanent], Unloading 0x0\n' >"$system/proc/modules"
mkdir -p "$system/usr/share/misc" "$system/usr/share/hwdata"
printf '# a list\n1234  Other\n\t2922  Wrong\n8086  Intel Corporation\n\t2918  LPC\n\t2922  82801IR SATA\n\t\t1af4 1100  A board\n9999  Last\n' >"$system/usr/share/misc/pci.ids"
printf '046d  Logitech, Inc.\n\tc52b  Unifying Receiver\n' >"$system/usr/share/hwdata/usb.ids"
of_the_copy() { tool=$1; shift; "$bin/$program-with-test-system" "$tool" | "$bin/values" "$@" | tr '\0' '|'; }
is "lspci: the numbers" "0000:00:02.0|4660|4369|0|0||||0000:00:1f.2|32902|10530|67073|2|6900|4352|ahci|" "$(of_the_copy lspci slot vendor_id device_id class_id revision subsystem_vendor_id subsystem_device_id driver)"
is "lspci: a name comes from the lines of its vendor" "Other||Intel Corporation|82801IR SATA|" "$(of_the_copy lspci vendor device)"
is "lsusb: a device and not its interfaces" "1-1|1|12|1133|50475|224|1.5|Logitech|Logitech, Inc.|Unifying Receiver|" "$(of_the_copy lsusb port bus number vendor_id product_id class_id megabits_per_second manufacturer vendor_name product_name)"
is "lsusb: a name that is no UTF-8 comes as bytes" 1 "$("$bin/$program-with-test-system" lsusb | "$bin/show" --raw | grep -c "\"product\": h'636166e9'")"
is "lsmod" 'ext4|1000|2|[]|live|mbcache|16384|1|["ext4", "ext2"]|live|old|5|0|[]|unloading|' "$(of_the_copy lsmod name size uses used_by state)"
is "devices and modules have their tags" "103702( 103702( 103802( 103602( 103602( 103602( " "$(for t in lspci lsusb lsmod; do "$bin/$program-with-test-system" $t | tags; done)"

# One program
is "the program ls is ls with the switch" "$("$bin/ls" "$work/d" | "$bin/show" --raw)" "$(env -u TYPED_PIPE "$bin/$program" ls "$work/d" | "$bin/show" --raw)"
is "the program does not give the switch to a child" "" "$(env -u TYPED_PIPE "$bin/$program" env sh -c 'echo $TYPED_PIPE')"
is "the program with an option of the GNU tool" "$(/usr/bin/ls -l "$work/d")" "$(env -u TYPED_PIPE "$bin/$program" ls -l "$work/d")"
refuses "the program with no tool" "$bin/$program"
refuses "the program with an unknown tool" "$bin/$program" nothing
ln -s "$bin/$program" "$work/other"; refuses "a link with an unknown name" "$work/other"

# Mistakes that a stream of records brings and a text does not have
for each in 'wc -l' 'sort -u' 'sort -k 2' 'shuf -n 1' 'head -c 5' 'tail -c 5' 'uniq -c' 'cut -c 1' 'tac -b' 'wc -l -'; do
	"$bin/ls" "$work/d" | env -u TYPED_PIPE "$bin/"$each >"$work/o" 2>"$work/e"; is "records and an option for a text: $each" "2 0" "$? $(grep -c . "$work/o")"
done
is "an option that reads no input does not wait for it" "a 1 " "$(sleep 3 | (timeout 2 env -u TYPED_PIPE "$bin/shuf" -e a; timeout 2 env -u TYPED_PIPE "$bin/sort" --version | grep -c ^sort) | tr '\n' ' ')"
is "wc -l of a text that starts as EDN" 2 "$(printf '55799(1)\n2\n' | env -u TYPED_PIPE "$bin/wc" -l)"
printf '\331\331\367\332\000\001\206\237\201\001\332\000\001\255\260\201\001' >"$work/others"; is "a tag of somebody else with an array" 2 "$("$bin/head" <"$work/others" | "$bin/wc" | "$bin/show" records | cells)"
printf '\331\331\367\332\000\001\207\273\201\001' >"$work/newer"; fault "a record of a version that nobody knows" "$bin/head" <"$work/newer"
fault "uniq by a field that no record has" "$bin/uniq" typo <"$work/schema"

# A field, a value and a word of the language have places of their own
mkdir "$work/v"; for n in x or and '?' 'x or 1=1' '(' null 'size gt 0' "a'b" true 5 'run(ps)' '"name"' -- name; do printf 1 >"$work/v/$n"; done
"$bin/ls" "$work/v" >"$work/values"
for n in x or and '?' 'x or 1=1' '(' null 'size gt 0' "a'b" true 5 'run(ps)' '"name"' -- name; do
	is "a value stays a value: $n" "$n|$n|$n|$n|$n|$n|" "$(for how in where 'where size GE 0 AND' "tuql SELECT name WHERE"; do "$bin/"$how name EQ "$n" <"$work/values" | "$bin/values" name; done | tr '\0' '|'; "$bin/where" name EQ no OR EQ "$n" <"$work/values" | "$bin/values" name | tr '\0' '|'; "$bin/where" name BETWEEN "$n" AND "$n" <"$work/values" | "$bin/values" name | tr '\0' '|'; "$bin/where" name STARTS "$n" AND name ENDS "$n" AND size GE 0 <"$work/values" | "$bin/values" name | grep -zxF -e "$n" | tr '\0' '|')"
done
for n in '1=1 or name' .5 current_timestamp size,1 'name or 1=1' 1 true null "name' or 1=1 --" '(name'; do
	fault "no value in the place of a field: where $n" "$bin/where" "$n" EQ x <"$work/values"
	fault "no value in the place of a field: select $n" "$bin/tuql" SELECT "$n" <"$work/values"
	fault "no value in the place of a field: order by $n" "$bin/tuql" SELECT name ORDER BY "$n" <"$work/values"
	fault "no value in the place of a number: limit $n" "$bin/tuql" SELECT name LIMIT "x$n" <"$work/values"
done
is "is null and is not null" "0 $(ls -A "$work/v" | wc -l)" "$("$bin/where" name IS NULL AND size GE 0 <"$work/values" | "$bin/wc" | "$bin/show" records | cells) $("$bin/where" hidden IS NOT NULL AND size GE 0 <"$work/values" | "$bin/wc" | "$bin/show" records | cells)"
fault "no word of the language is a field" "$bin/where" LIKE EQ x <"$work/values"
for n in AND OR EQ NOT IS NULL IN LIMIT ':0' '.param' 'a%' '50\%' 'a_b'; do
	printf '{"a": "%s", "b": 1} {"a": "aXb", "b": 1}' "$(printf %s "$n" | sed 's/\\/&&/g')" >"$work/words"
	is "a value with the name of a word stays a value: $n" "$n|$n|$n|$n|$n|" "$(for how in EQ HAS STARTS ENDS LIKE; do [ $how = LIKE ] && set -- b EQ 1 AND a EQ "$n" OR EQ none || set -- a $how "$n"; TYPED_PIPE=edn "$bin/where" "$@" <"$work/words" | "$bin/values" a | tr '\0' '|'; done)"
	is "and with another condition: $n" "$n|$n|$n|" "$(for how in HAS STARTS ENDS; do TYPED_PIPE=edn "$bin/where" b EQ 1 AND a $how "$n" <"$work/words" | "$bin/values" a | tr '\0' '|'; done)"
done
is "fields with the names of words" "1 2 3" "$(echo '{"order": 1, "from": 2, "select": 3}' | TYPED_PIPE=edn "$bin/tuql" SELECT order from select WHERE from EQ 2 AND order LT 5 ORDER BY select | "$bin/show" | cells)"
is "a comparison with no field belongs to the field before it" "b d " "$(printf '{"u":"a","n":9} {"u":"b","n":9} {"u":"c","n":9} {"u":"b","n":1} {"u":"d","n":9}' | TYPED_PIPE=edn "$bin/where" n GT 5 AND u EQ b OR EQ d | "$bin/values" u | tr '\0' ' ')"
is "a pipe is a bracket" "a c " "$(printf '{"n":"a","s":9,"l":1} {"n":"b","s":1,"l":1} {"n":"c","s":1,"l":9}' | TYPED_PIPE=edn "$bin/where" s GT 5 OR l GT 5 | TYPED_PIPE=edn "$bin/where" n NE b | "$bin/values" n | tr '\0' ' ')"
for wrong in 'size gt 5' 'size -gt 5' 'size = 5' 'size GT 5 and name EQ x' 'size IN 5' 'size GT' 'size GT 5 AND' 'size GT 5 6' 'GT 5' 'AND size GT 5' 'size NOT GT 5' 'size GT 5 OR NOT EQ 7' 'size IS 5' 'size BETWEEN 1 OR 5' 'name, EQ x' 'size GT 5 OR links GT 5 AND user EQ root' 'size GT 5 AND LT 9 OR EQ 1' 'user NE a OR NE b' 'user EQ a AND EQ b' 'name IS TRUE' 'name GLOB x'; do fault "no condition: $wrong" "$bin/where" $wrong <"$work/values"; done
for wrong in 'select name' 'SELECT' 'SELECT WHERE size GT 5' 'SELECT name, size' 'SELECT name , size' 'SELECT name from ls' 'SELECT name LIMIT x' 'SELECT name ORDER size' 'SELECT ALL name' 'WHERE size GT 1 SELECT name' 'SELECT name AS' 'name size' 'SELECT name GROUP BY name' 'SELECT name UNION SELECT user'; do fault "no statement: $wrong" "$bin/tuql" $wrong <"$work/values"; done
is "a path in a longer condition" 1 "$(echo '{"a": {"b": 1}, "c": 2}' | TYPED_PIPE=edn "$bin/where" a.b EQ 1 AND c EQ 2 | "$bin/wc" | "$bin/show" records | cells)"
fault "a field of logic is a number in a statement" "$bin/tuql" SELECT name WHERE hidden EQ false <"$work/values"
fault "an empty part fits nothing" "$bin/where" name HAS "" <"$work/values"
fault "an empty part fits nothing, beside a condition" "$bin/where" name STARTS "" AND size GT 0 <"$work/values"
is "a name of a word of SQL keeps the type" "$("$bin/tuql" SELECT modified <"$work/values" | raw | sed 's/modified/union/g')" "$("$bin/tuql" SELECT modified AS union <"$work/values" | raw)"
is "a field of logic in a statement" "$(ls -A "$work/v" | wc -l) " "$("$bin/tuql" SELECT name WHERE hidden EQ 0 <"$work/values" | "$bin/wc" | "$bin/show" records | cells | tr '\n' ' ')"
is "a field with the name of a word of the language" "1 2" "$(echo '{"ORDER": 1, "LIMIT": 2, "n": 3}' | TYPED_PIPE=edn "$bin/tuql" SELECT ,ORDER ,LIMIT WHERE ,LIMIT EQ 2 AND n GT 1 ORDER BY ,ORDER | "$bin/show" | cells)"
is "such a field in a condition" "3 3 " "$(for how in ',LIMIT EQ 2' 'n EQ 3 AND ,LIMIT EQ 2'; do echo '{"LIMIT": 2, "n": 3}' | TYPED_PIPE=edn "$bin/where" $how | "$bin/show" n | cells; done | tr '\n' ' ')"
mkdir "$work/w"; for n in LIMIT WHERE ,x ORDER; do mkdir "$work/w/$n"; printf 1 >"$work/w/$n/in $n"; done
for n in LIMIT WHERE ,x ORDER; do is "a folder from a variable is no word of the language: $n" "in $n" "$(cd "$work/w" && "$bin/tuql" SELECT name FROM ls ,"$n" LIMIT 1 | "$bin/values" name | tr -d '\0')"; done
is "a new name with the name of a word" '{"FROM": 3}' "$(echo '{"n": 3}' | TYPED_PIPE=edn "$bin/tuql" SELECT n AS ,FROM | raw | sed 's/ $//')"
is "a value keeps its comma" ",x " "$("$bin/ls" "$work/w" | "$bin/where" name EQ ,x | "$bin/values" name | tr '\0' ' ')"
for wrong in 'name EQ ,LIMIT' 'size GT 0 AND name EQ ,LIMIT' ', EQ 5' 'name , EQ x' ',,name EQ x' 'size BETWEEN ,LIMIT AND 5' 'LIMIT EQ 2'; do fault "no condition: $wrong" "$bin/where" $wrong <"$work/values"; done
is "the error names the capitals" 1 "$("$bin/where" size gt 5 <"$work/values" 2>&1 >/dev/null | grep -ac 'write GT and not gt')"
is "words of SQL that are names of fields" "1 2 3 4 5" "$(echo '{"offset": 1, "index": 2, "table": 3, "from_": 4, "key": 5}' | TYPED_PIPE=edn "$bin/tuql" SELECT offset index table from_ key WHERE offset GE 1 ORDER BY index DESC | "$bin/show" | cells)"
is "limit and offset" "$(ls -A "$work/v" | LC_ALL=C sort | sed -n 3,4p | tr '\n' '|')" "$("$bin/tuql" SELECT name ORDER BY name LIMIT 2 OFFSET 2 <"$work/values" | "$bin/values" name | tr '\0' '|')"
# Every shell takes the quotes away in its own way, and the program gets the same words.
for shell in dash bash zsh fish; do
	command -v "$shell" >/dev/null || { echo "left out: $shell is not here"; continue; }
	is "$shell: a value stays a value, and a name stays a name" "x or 1=1|1|refused" "$($shell -c "
		'$bin/where' name EQ 'x or 1=1' <'$work/values' | '$bin/values' name | tr '\\0' '|'
		'$bin/where' size GE 0 AND name EQ \"size gt 0\" <'$work/values' | '$bin/wc' | '$bin/show' records | tail -n 1 | tr -d ' ' | tr '\\n' '|'
		'$bin/tuql' SELECT '1=1 or name' <'$work/values' >/dev/null 2>&1 || echo refused" 2>/dev/null | tr -d '\n')"
done
# The folder has files with the names of fields and of a number
mkdir "$work/names"; for n in user name size 2 zzz; do echo precious >"$work/names/$n"; done
in_names() { (cd "$work/names" && env -u TYPED_PIPE "$bin/"$1 <"$work/values" | "$bin/wc" | "$bin/show" records | cells); }
is "a file with the name of a field is no field" "$(ls -A "$work/v" | wc -l) 1 2 1 $(ls -A "$work/v" | wc -l) $(ls -A "$work/v" | wc -l)" "$(for c in 'sort size' 'uniq user' 'head -n 2' 'uniq user size' 'uniq user name' 'cut name'; do in_names "$c"; done | tr '\n' ' ' | sed 's/ $//')"
is "uniq writes over no file" precious "$(cat "$work/names/name")"
is "the files of a text tool stay files" "precious precious precious " "$(cd "$work/names" && for c in 'sort size' 'uniq user' 'tac name'; do echo text | env -u TYPED_PIPE "$bin/"$c; done | tr '\n' ' ')"
is "a file is not the input, and nobody waits for that" "precious precious precious precious " "$(cd "$work/names" && sleep 3 | (for c in 'sort zzz' 'head name' 'sort size name'; do timeout 1 env -u TYPED_PIPE "$bin/"$c; done | tr '\n' ' '))"

# The Tab key. The first line names the links to the program, and the line of the shell comes behind it.
tab() { shell=$1; printf '%s\n%s' "ls ps df sort where cut tuql show wc" "$2" | env -u TYPED_PIPE "$bin/$program" complete "$shell" | cut -f1 | tr '\n' ' '; }
in_the_shell() { tab "$1" "$2" >/dev/null; printf '%s\n%s' "ls sort" "$2" | env -u TYPED_PIPE "$bin/$program" complete "$1" >/dev/null; echo $?; }
is "tab: the words of a field" "unknown running sleeping waiting for a device stopped traced zombie dead idle " "$(tab zsh 'TYPED_PIPE=cbor ps | where state EQ ')"
is "tab: cut leaves its fields only" "-r name size " "$(tab zsh 'TYPED_PIPE=cbor ls | cut size name | sort ' | tr ' ' '\n' | sort | tr '\n' ' ' | sed 's/^ //')"
is "tab: wc gives its own fields" "-r records bytes " "$(tab fish 'TYPED_PIPE=edn ls "a b" 2>/dev/null | wc | sort ')"
is "tab: behind a condition" "AND OR " "$(tab zsh 'TYPED_PIPE=cbor ls | where size GT 5 ')"
is "tab: the last part of a line counts" "true false " "$(tab zsh 'a; b && echo $(TYPED_PIPE=cbor ls | where hidden EQ ')"
is "tab: the clauses of tuql" "WHERE ORDER LIMIT " "$(tab zsh 'tuql SELECT name FROM ps ')"
is "tab: a field stands once behind select" 0 "$(tab zsh 'tuql SELECT ALL FROM ps ORDER BY name ' | grep -c '\bname\b')"
is "tab: only links to the program stand behind a pipe" "cut show sort tuql wc where typed-userland " "$(tab zsh 'TYPED_PIPE=cbor ls | ')"
for line in 'ls | sort ' 'TYPED_PIPE=text ls | sort ' 'TYPED_PIPE=cbor ls -l | sort ' "TYPED_PIPE=cbor ls | sort 'n" 'TYPED_PIPE=cbor ls | sort >' 'TYPED_PIPE=cbor ps | sort ' 'cat <<E | sort ' 'TYPED_PIPE=cbor ls | sort `' ')' 'TYPED_PIPE=cbor ls | grep x | sort '; do
	is "tab: the shell does it: $line" 1 "$(in_the_shell zsh "$line")"
done
is "tab: an endless line ends" 1 "$(yes | env -u TYPED_PIPE "$bin/$program" complete zsh >/dev/null; echo $?)"
is "tab: many brackets" 1 "$(in_the_shell zsh "$(printf '%060000d' 0 | tr 0 '(')")"
refuses "completion for a shell that has none" "$bin/$program" completion dash
is "ls with the option of its usual alias" "$("$bin/ls" "$work/d" | "$bin/show" --raw)" "$("$bin/ls" --color=auto "$work/d" | "$bin/show" --raw)"
is "a field that is a word of SQL" 7 "$("$bin/ls" "$work/d" | "$bin/where" group NE nobody AND size GE 0 | "$bin/show" name | cells | wc -l)"
is "one record for each value without quotes" "$(id -gn)" "$("$bin/ls" "$work/d" | "$bin/tuql" SELECT DISTINCT group | "$bin/show" group | cells)"
python3 "$source_of_the_tests/completion.py" "$bin" "$work/d" || failed=1
python3 "$source_of_the_tests/pitfalls.py" "$bin" || failed=1

echo "the files stay in $work"
exit $failed
