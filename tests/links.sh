#!/bin/bash
# usage: tests/links.sh WORK-FOLDER    a data folder with links to another one, which never changes. Part of tests/run.sh, whose files it uses
cd "$(dirname "$0")/.." || exit 1
. tests/alone.sh
program=${PS3_POGUE:-$PWD/dist/ps3-pogue/ps3-pogue} ready=$1/ready work=$1/links passed=0 failed=0
check() { if [ "$2" = "$3" ]; then passed=$((passed + 1)); else failed=$((failed + 1)); echo "FAILED: $1: $2, not $3"; fi; }
rm -rf "$work"; mkdir -p "$work"/{first,second/rpcs3/dev_hdd0/game,elsewhere/deep}
first=$work/first second=$work/second
cp -al "$ready/rpcs3" "$ready/cache" "$first/"; echo 0123456789abcdef0123456789abcdef | tr -d '\n' > "$first/console-id"
game=rpcs3/dev_hdd0/game/TEST99911
mkdir -p "$first/$game/USRDIR/deep/deeper" "$first/$game/empty" "$first/$game/gone"
for each in read write create rewrite append replace truncate cut times remove rename onto copied-over full deep/a deep/deeper/b gone; do echo -n "first" > "$first/$game/USRDIR/$each"; done
echo -n first > "$first/$game/gone/c"
touch -d 2001-01-01 "$first/$game/USRDIR"/*
state() { (cd "$1" && find . -printf '%p %y %s %m %T@ %l\n' | sort; find . -type f -readable -print0 | sort -z | xargs -0 sha256sum); }
# as Pogue makes it: whole folders, and in others the files
ln -s "$first/rpcs3/dev_flash" "$second/rpcs3/dev_flash"
ln -s "$first/$game" "$second/$game"
mkdir -p "$second/rpcs3/dev_hdd0/game/TEST99912" "$second/own"; o=rpcs3/dev_hdd0/game/TEST99912
for each in read write remove rename onto; do ln -s "$first/$game/USRDIR/$each" "$second/$o/$each"; done
ln -s "$first/$game/not-there" "$second/$o/dangling"
echo -n own > "$second/own/file"; ln -s ../../../../own "$second/$o/own"
echo -n elsewhere > "$work/elsewhere/deep/file"; ln -s "$work/elsewhere" "$second/$o/elsewhere"
cp -a "$ready/cache" "$second/"
# and files that are the same one on the disk
mkdir "$second/hard" "$second/small"; mkdir "$first/hard"
for each in read write append replace rewrite truncate times remove rename copied-over; do echo -n first > "$first/hard/$each"; ln "$first/hard/$each" "$second/hard/$each"; done
ln "$first/hard/write" "$work/elsewhere/hard"
echo -n own > "$second/hard/alone"; alone=$(stat -c %i "$second/hard/alone")
state "$first" > "$work/before"
u=$game/USRDIR
{ echo "0 pads 1"; while read -r line; do [ -z "$line" ] || echo "+1 file $line"; done
  # nothing can be copied now
  echo "+5 run rm -rf $second/unfinished; touch $second/unfinished"; echo "+60 file write $u/full S"; echo "+5 run rm $second/unfinished"; echo "+60 run mount -t tmpfs -o size=256k none $second/small; head -c 200000 /dev/zero > $second/small/a; ln $second/small/a $second/small/b"
  echo "+60 file write small/a X"; echo "+0 run ls -A $second/small > $work/small; cmp -n 200000 $second/small/b /dev/zero >> $work/small"; echo "+60 quit"; } > "$work/script" << E2
read $u/read first
write $o/write W
write $u/write W
create $u/create C
create $u/new-one N
new $u/deep/new-one N
new $u/read N
rewrite $u/rewrite R
append $u/append +more
replace $u/replace P
truncate $u/truncate 0
truncate $u/cut 2
times $u/times
remove $u/remove
rename $u/rename $u/renamed
write $u/renamed X
rename $u/new-one $u/onto
copy $u/read $u/copied-over
copy $u/read $u/copied-new
folder $u/deep/deeper/folder
folder $u/deep/deeper
write $u/deep/a D
remove-folder $game/empty
remove-folder $game/gone
remove-all $game/gone
write $u/missing X
create $o/dangling L
remove $o/remove
rename $o/rename $o/onto
write $o/own/file O
write $o/elsewhere/deep/file E
create rpcs3/../$u/dots .
read hard/read first
write hard/write W
append hard/append +more
rewrite hard/rewrite R
replace hard/replace P
truncate hard/truncate 2
times hard/times
copy hard/read hard/copied-over
remove hard/remove
rename hard/rename hard/renamed
write hard/alone O
write $o/elsewhere/hard E
E2
HOME=$work/home PS3_POGUE_DATA=$second PS3_POGUE_SCRIPT=$work/script timeout -k 5 200 tests/hidden-desktop.sh x11 \
    "$program" launch "$1/files/programs/Test Program.elf" --windowed > "$work/out" 2> "$work/err"
check "status" $? 0
state "$first" > "$work/after"
check "the first data folder is as it was" "$(diff "$work/before" "$work/after" | head -5)" ""
check "the firmware is still a link" "$(readlink "$second/rpcs3/dev_flash")" "$first/rpcs3/dev_flash"
answer() { check "$1" "$(sed -n "s|.*File: $1.*: ||p" "$second/log.txt")" "$2"; }
answer "new $u/read" "Already exists"; answer "write $u/full" "Not a directory"; answer "remove-folder $game/gone" "Not empty"
answer "folder $u/deep/deeper " "Already exists"; answer "write $u/missing" "Not found"
check "the others are done" "$(grep -c 'File: .*: done' "$second/log.txt")" 40
has() { check "$1" "$(cat "$second/$1" 2>&1)" "$2"; [ -z "$3" ] || check "$1 is a $3" "$(stat -c %F "$second/$1")" "$3"; }
has "$u/read" first "symbolic link"; has "$u/write" Wirst "regular file"; has "$o/write" Wirst "regular file"
has "$u/create" Cirst; has "$u/onto" N; has "$u/deep/new-one" N; has "$u/rewrite" R; has "$u/append" first+more; has "$u/replace" P "regular file"
has "$u/truncate" "" ; has "$u/cut" fi; has "$u/renamed" Xirst; has "$u/copied-over" first "regular file"; has "$u/copied-new" first
has "$u/deep/a" Dirst "regular file"; has "$u/deep/deeper/b" first "symbolic link"; has "$o/dangling" L "regular file"; has "$o/onto" first
has own/file Own; check "a link elsewhere is followed" "$(cat "$work/elsewhere/deep/file")" Elsewhere; has "$u/dots" .
check "times" "$(stat -c %Y "$second/$u/times")" 1
for each in "$u/remove" "$u/rename" "$game/empty" "$game/gone" "$o/remove" "$o/rename"; do check "$each is gone" "$(ls -d "$second/$each" 2> /dev/null)" ""; done
check "links that nothing touched" "$(readlink "$second/$u/gone" "$second/$u/full")" "$first/$u/gone"$'\n'"$first/$u/full"
has hard/write Wirst; has hard/append first+more; has hard/rewrite R; has hard/replace P; has hard/truncate fi; has hard/copied-over first; has hard/renamed first; has hard/alone Own
check "what is only read is still shared" "$(stat -c %i "$second/hard/read")" "$(stat -c %i "$first/hard/read")"
check "a file with one name isn't copied" "$(stat -c %i "$second/hard/alone")" "$alone"
check "one on another disk is copied too" "$(cat "$work/elsewhere/hard")" Eirst
answer "write small/a" "Not enough space on the device"
check "a full disk is told of" "$(grep -c "small/a has another name on the disk, and can't be copied: No space left" "$second/log.txt")" 1
check "and changes nothing" "$(tr '\n' ' ' < "$work/small")" "a b "
check "nothing unfinished" "$(ls "$second/unfinished" 2> /dev/null)" ""
if [ -n "${FIRMWARE:-}" ]; then
    PS3_POGUE_DATA=$second timeout 200 "$program" firmware "$FIRMWARE" > "$work/firmware.json" 2> /dev/null
    check "the firmware is installed" $? 0
    state "$first" > "$work/after"
    check "and the first data folder has its own still" "$(diff "$work/before" "$work/after" | head -5)" ""
    check "the second has one of its own now" "$(find "$second/rpcs3/dev_flash" -type l | wc -l) $(cat "$second/rpcs3/dev_flash/vsh/etc/version.txt" | wc -c)" "0 $(cat "$first/rpcs3/dev_flash/vsh/etc/version.txt" | wc -c)"
fi
echo "$passed $failed" > "$1/links.count"
