#!/bin/bash
# Tests dist/ps3-pogue with small files of its own (tests/files.py): no games, no sound. About a minute.
# usage: [FIRMWARE=PS3UPDAT.PUP] tests/run.sh    What it made stays in build/tests/ to look at.
# Without FIRMWARE, the console's software as Sony gives it out, nothing is started and only the rest is tested.
cd "$(dirname "$0")/.." || exit 1
. tests/alone.sh
work=$PWD/build/tests files=$PWD/build/tests/files program=${PS3_POGUE:-$PWD/dist/ps3-pogue/ps3-pogue} failed=0 passed=0
rm -rf "$work"; mkdir -p "$work"
python3 tests/files.py "$files" || exit 1
state() { (cd "$files" && find . -printf '%p %s %T@\0' | sort -z | sha256sum); }
before=$(state)
ok() { passed=$((passed + 1)); }
bad() { failed=$((failed + 1)); echo "FAILED: $1"; }
same() { [ "$1" = "$2" ] && ok || bad "$3 is $1, not $2"; } # GOT EXPECTED WHAT
# a value in JSON, of its last line that isn't progress: json FILE EXPRESSION
json() { python3 -I -c 'import json, sys
d = json.loads("\n".join(x for x in open(sys.argv[1]) if not x.startswith("{\"progress")))
print(eval(sys.argv[2]))' "$1" "$2" 2>&1 | tail -1; }
part() { # NAME: what this part passed and failed, told at the end
    echo "$passed $failed" > "$work/$1.count"
}
finish() { wait; for n in "$@"; do
    cat "$work/$n.log"; read -r p f < "$work/$n.count" || { p=0 f=1; echo "FAILED: $n stopped"; }
    passed=$((passed + p)) failed=$((failed + f)); done; }
# an invisible desktop of its own: gamescope's, or Xvfb's
quiet() { tests/hidden-desktop.sh "${SCREEN_KIND:-wayland}" "$@"; }

# ---- what is at a path
info() { # PATH EXPRESSION EXPECTED
    local out; out=$(mktemp -p "$work")
    PS3_POGUE_DATA=${DATA:-$work/none} timeout 60 "$program" info "$files/$1" > "$out" 2> /dev/null
    same "$(json "$out" "$2")" "$3" "info $1: $2"; rm "$out"
}
{ passed=0 failed=0
info folders 'len(d), d[0]["id"], d[0]["name"], d[0]["version"], d[0]["firmware"], d[0]["kind"], d[0]["playable"]' "(1, 'TEST99901', 'Test Game', '01.00', '4.50', 'disc', True)"
info folders 'd[0]["names"]["de"], d[0]["names"]["en"]' "('Testspiel Zwei', 'Test Game')"
info folders '[x.split("/")[-2] for x in d[0]["packages"]]' "['PKG00']"
for each in "" /PS3_GAME /PS3_GAME/USRDIR/EBOOT.BIN; do
    info "folders/Some Release/TEST99901-[Test Game]$each" 'd[0]["path"].split("/")[-1]' "TEST99901-[Test Game]"
done
info strange 'd[0]["path"].split("/")[-1] == "a \"b\" \x27c\x27 ü\n%s"' True
info "programs/Test Program.elf" 'd[0]["kind"], d[0]["name"], d[0]["id"]' "('program', 'Test Program', '')"
info packages/game.pkg 'd[0]["kind"], d[0]["id"], d[0]["name"], d[0]["playable"], d[0]["category"]' "('package', 'TEST99902', 'Installed Game', False, 'HG')"
info broken/no-program 'd[0]["id"], d[0]["playable"]' "('TEST99904', False)"
"$program" info "$files/folders" --icons "$work/icons" > "$work/icons.json"; same "$(json "$work/icons.json" 'open(d[0]["icon"], "rb").read()[1:4].decode()')" PNG "the icon"
if [ -d "$files/images" ]; then
    info "images/Test Game.iso" 'd[0]["id"], d[0]["kind"], d[0]["key"], d[0]["playable"]' "('TEST99901', 'image', 'ok', True)"
    info images/key 'd[0]["key"], d[0]["playable"]' "('ok', True)"
    info images/no-key 'd[0]["key"], d[0]["playable"]' "('missing', False)"
    info images/bad-key 'd[0]["key"], d[0]["playable"]' "('invalid', False)"
fi
part info; } > "$work/info.log" 2>&1 &
{ passed=0 failed=0
for each in noise.iso:not-playstation noise.pkg:damaged noise.elf:not-playstation noise.self:not-playstation noise.txt:not-playstation \
    noise.7z:unsupported-image noise.chd:unsupported-image empty.iso:not-playstation empty.pkg:damaged empty.elf:not-playstation \
    pc.elf:not-playstation cut.pkg:damaged header.pkg:damaged many.pkg:damaged sfo:not-playstation nothing-here.iso:missing; do
    info "broken/${each%:*}" 'd["error"]["code"]' "${each#*:}"
done
info nothing 'd["error"]["code"]' not-playstation
[ -d "$files/images" ] && info images/cut.iso 'd["error"]["code"] if "error" in d else d[0]["playable"]' False
if [ -d "$files/images" ]; then
    from=$EPOCHSECONDS; info images/loop.iso 'd["error"]["code"]' not-playstation
    [ $((EPOCHSECONDS - from)) -lt 5 ] && ok || bad "a folder inside itself takes $((EPOCHSECONDS - from)) s"
fi
"$program" settings > "$work/settings.json"; same "$(json "$work/settings.json" 'all("default" in x for x in d) and len(d) > 8')" True settings
same "$(json "$work/settings.json" '[x for x in d if x["name"] == "player_name"][0]["default"] == ""')" True "player_name in the settings"
mkdir "$work/names"
if ! command -v cc > /dev/null; then echo "(not tried: names.c by itself, which needs a C compiler)"
elif cc -std=gnu11 -Isrc "-DNAMES_LIST=\"$PWD/src/player_names.txt\"" tests/names.c src/names.c -o "$work/names/test" -pthread; then
    unshare --map-current-user -n timeout 60 "$work/names/test" "$work/names" && ok || bad "names.c"
else bad "names.c can't be compiled"; fi
"$program" controllers > "$work/controllers.json"; same "$(json "$work/controllers.json" 'type(d).__name__')" list controllers
"$program" update now 2> /dev/null; same $? 2 "update takes nothing else: its status"
mkdir -p "$work/pogue/a/runtime"; cp "$program" "$work/pogue/a/runtime/ps3-pogue"
same "$("$work/pogue/a/runtime/ps3-pogue" update 2>&1; echo $?)" "ps3-pogue: this one belongs to Pogue, which updates it
1" "update of Pogue's own copy"
"$program" version | grep -q "^ps3-pogue .*RPCS3" && ok || bad version
patches() { # LIST PATH EXPRESSION EXPECTED [--all]
    local data; data=$(mktemp -d -p "$work"); [ -z "$1" ] || { mkdir "$data/patches"; cp "$files/patches/$1patch.yml" "$data/patches/"; }
    PS3_POGUE_DATA=$data timeout 60 "$program" patches "$files/$2" ${5:-} > "$data/out" 2> /dev/null
    same "$(json "$data/out" "$3")" "$4" "patches $1 $2: $3"
}
patches "" folders d "[]"
patches "" "programs/Test Program.elf" d "[]"
patches "" "" 'd["error"]["code"]' several-games
patches "" folders/nothing 'd["error"]["code"]' missing
patches "" broken/noise.iso 'd["error"]["code"]' not-playstation
for each in not-yaml other-version deep; do patches $each/ folders 'd["error"]["code"]' bad-patches; done
patches / folders '[x["name"] for x in d]' "['Better Picture', 'Other Picture', 'Speed']"
patches / folders '[d[0][x] for x in ("description", "author", "version", "for_version", "group", "values")]' "['Makes it \"better\".\\nNeeds nothing.', 'Somebody', '1.1', '01.00', 'Picture', []]"
patches / folders 'd[2]["for_version"], [(x["name"], x["default"], x["whole"], x.get("min"), x.get("max"), x.get("choices")) for x in d[2]["values"]]' \
    "(None, [('Shape', 1.5, False, None, None, [{'name': 'Wide', 'value': 2.25}, {'name': 'As it is', 'value': 1.5}]), ('Times', 2, True, 1, 10, None)])"
patches / folders '[(x["name"], x["for_version"], x["fits"], x["every_game"]) for x in d[3:]]' "[('Newer', '01.05', False, False), ('Of Every Game', None, True, True)]" --all
patches / packages/game.pkg '[x["name"] for x in d]' "['Better Picture']"
patches / patches/kinds '[(x["name"], x["kind"]) for x in d]' \
    "[('21:9 Aspect Ratio Fix', 'widescreen'), ('60FPS Fix', 'frame rate'), ('Bug Fix: Quit to Menu Crash', 'fix'), ('Debug Menu', 'other'), ('Disable Motion Blur', 'picture'), ('Infinite Ammo', 'cheat')]"
patches / patches/kinds '{x["default"] for x in d}' "{False}"
patches / patches/rebuilt '[x["name"] for x in d]' "['Of Its Other Processor']"
patches / patches/rebuilt '[(x["name"], x["fits"]) for x in d]' "[('Of Another Program', False), ('Of Its Other Processor', True), ('Of Every Game', True)]" --all
patches / patches/unreadable '[x["name"] for x in d]' "['Of Another Program', 'Of Its Other Processor']"
for each in "" nonsense "launch" "launch --nonsense x" "info a b" "launch $files/folders --set resolution" patches "launch $files/folders --patch-value a=1" "launch $files/folders --patch a --patch-value b"; do
    # shellcheck disable=SC2086
    "$program" $each > /dev/null 2>&1; same $? 2 "exit status of '$each'"
done
PS3_POGUE_DATA=$work/empty "$program" firmware > "$work/none.json"; same "$(json "$work/none.json" 'd["version"]')" None "no firmware"
for each in noise.PUP:not-firmware empty.PUP:not-firmware cut.PUP:bad-firmware hash.PUP:bad-firmware; do
    PS3_POGUE_DATA=$work/empty timeout 60 "$program" firmware "$files/broken/${each%:*}" > "$work/pup.json" 2> /dev/null
    same "$(json "$work/pup.json" 'd["error"]["code"]')" "${each#*:}" "firmware ${each%:*}"
done
part broken; } > "$work/broken.log" 2>&1 &
wait

# ---- starting programs
fresh() { # FOLDER: a data folder with the firmware in it, which nothing changes
    mkdir -p "$1/rpcs3"; [ ! -d "$work/ready" ] || cp -al "$work/ready/rpcs3/dev_flash" "$1/rpcs3/"
    [ ! -d "$work/ready/cache" ] || cp -a "$work/ready/cache" "$1/"
}
# runs a command, and writes when the program was over (left: it has ended itself, after which only the system closes what it had
# open, and the graphics driver does that for all programs in turn) and when nothing of it was left (ended)
# shellcheck disable=SC2016
timed='now() { echo "${EPOCHREALTIME/[!0-9]/}"; }
"$@" & until p=$(pgrep -P $!) || ! kill -0 $! 2> /dev/null; do sleep 0.05; done
while read -r x < "/proc/$p/stat" && x=(${x##*) }) && [ $((x[6] & 4)) = 0 ]; do sleep 0.05; done 2> /dev/null; now > "$0/left" # (PF_EXITING)
wait $!; s=$?; now > "$0/ended"; exit $s'
# play NAME PATH EXPECTED-STATUS [OPTION...] < SCRIPT, whose @ is the test's own folder
play() {
    local name=$1 path=$2 status=$3; shift 3
    local dir=$work/$name; mkdir -p "$dir"; sed "s#@#$dir/#g" > "$dir/script"
    [ -n "${DATA:-}" ] || fresh "$dir/data"
    # so that a slow computer has every picture whole
    [ "$status" != 0 ] || set -- --set shaders=wait "$@"
    quiet env HOME="$dir" XDG_CONFIG_HOME="$dir/config" XDG_CACHE_HOME="$dir/cache" SDL_AUDIO_DRIVER=dummy PS3_POGUE_DATA="${DATA:-$dir/data}" PS3_POGUE_SCRIPT="$dir/script" \
        LATE_FILE="$dir/late" ${TIMED:+bash -c "$timed" "$dir"} timeout -k 5 280 env ${PRELOAD:+LD_PRELOAD="$PRELOAD"} "$program" launch "$path" --windowed --progress --set core.Audio/Renderer=Null "$@" > "$dir/out" 2> "$dir/err"
    same $? "$status" "$name's exit status"
}
code() { same "$(json "$work/$1/out" 'd["error"]["code"]')" "$2" "$1's code"; }
log() { grep -q -- "$2" "${DATA:-$work/$1/data}/log.txt" && ok || bad "$1: no \"$2\" in log.txt"; }
# how many colours a picture has: a program that draws has many
drawn() { local n; n=$(python3 -I tests/colours.py "$1" 2>&1); [ "${n:-0}" -gt 20 ] 2> /dev/null && ok || bad "$2: $n colours"; }
disc="$files/folders/Some Release/TEST99901-[Test Game]"

play_failing() {
    DATA=$work/empty play no-firmware "$disc" 1 <<< "1 quit"; code no-firmware no-firmware
    play several "$files" 1 <<< "1 quit"; code several several-games
    play setting "$disc" 1 --set resolution=99 <<< "1 quit"; code setting bad-setting
    play setting2 "$disc" 1 --set nothing=1 <<< "1 quit"; code setting2 bad-setting
    play setting3 "$disc" 1 --set core.Video/Nothing=1 <<< "1 quit"; code setting3 bad-setting
    play setting4 "$disc" 1 --set 'lan_peers=10.0.0.1;ls' <<< "1 quit"; code setting4 bad-setting
    play setting5 "$disc" 1 --set 'player_name=Kiri!' <<< "1 quit"; code setting5 bad-setting
    play setting6 "$disc" 1 --set player_name=Abcdefghijklmnop <<< "1 quit"; code setting6 bad-setting
    play player "$disc" 1 --player keyboard=9 <<< "1 quit"; code player bad-player
    play script "$disc" 1 <<< "1 nonsense"; code script bad-script
    play not-installed "$files/packages/game.pkg" 1 <<< "1 quit"; code not-installed not-installed
    [ -d "$files/images" ] && { play no-key "$files/images/no-key" 1 <<< "1 quit"; code no-key no-key; play bad-key "$files/images/bad-key" 1 <<< "1 quit"; code bad-key bad-key; }
    # a file where a folder has to be: a folder without write permission is no hindrance inside the hidden desktop
    fresh "$work/blocked"; rm -rf "$work/blocked/cache"; echo > "$work/blocked/cache"
    DATA=$work/blocked play folder "$disc" 1 <<< "1 quit"; code folder data-folder
}

if [ -n "${FIRMWARE:-}" ]; then
mkdir -p "$work/ready"
PS3_POGUE_DATA=$work/ready timeout 120 "$program" firmware "$FIRMWARE" --progress > "$work/firmware.json" 2> /dev/null
same "$(json "$work/firmware.json" 'd["version"][0]')" 4 "the firmware's version"
grep -c '^{"progress": {"step": "install"' "$work/firmware.json" | { read -r n; [ "$n" -gt 5 ]; } && ok || bad "the firmware's progress"

# once with everything to compile, the console's own modules too: the others start from there
DATA=$work/ready play program "$files/programs/Test Program.elf" 0 <<< "60 shot @1.png
240 quit"
drawn "$work/program/1.png" "a program's picture"

{ passed=0 failed=0
SCREEN_KIND=x11 play starts "$disc" 0 --title "A Game" <<S
0 pads 1
60 shot @1.png
240 shot @2.png
245 menu
260 press down
275 press down
290 run $PWD/tests/screen.sh @menu.png
450 press circle
490 quit
S
drawn "$work/starts/1.png" "the picture"
cmp -s "$work/starts/1.png" "$work/starts/2.png" && bad "the picture doesn't change" || ok
drawn "$work/starts/menu.png" "the menu"
log starts "The game has ended"
play term "$disc" 0 <<< "60 term"; log term "The game has ended"
# repairs: found by the code itself, and nothing else is changed
play lists "$files/programs/lists.elf" 0 <<< "60 shot @1.png
240 quit"
log lists "The physics lists at 0x150010 wait"; drawn "$work/lists/1.png" "a repaired program's picture"
play other-lists "$files/programs/other-lists.elf" 0 <<< "60 quit"
grep -q "Repairs:" "$work/other-lists/data/log.txt" && bad "other code was changed" || ok
printf 'Video:\n  Write Color Buffers: true\n' > "$work/recommended.yml"
play recommended "$disc" 0 --recommended "$work/recommended.yml" --set show_fps=on <<< "60 quit"
grep -q "Write Color Buffers: true" "$work/recommended/data/settings.yml" && ok || bad "the recommended settings"
# patches: only the chosen ones, and nothing about them keeps a game from starting
mkdir -p "$work/patched/data/patches"; cp "$files/patches/patch.yml" "$work/patched/data/patches/"
play patched "$disc" 0 --patch "Better Picture" --patch "Other Picture" --patch "Of Every Game" --patch Speed --patch-value Shape=Wide --patch-value Times=99 --patch-value None=1 --patch Gone <<< "60 shot @1.png
240 quit"
drawn "$work/patched/1.png" "a patched game's picture"
applied() { grep "PAT: Applied patch" "$work/patched/data/log.txt" | grep -o "description='[^']*'" | sort | tr '\n' ' '; }
same "$(applied)" "description='Better Picture' description='Speed' " "the patches applied"
log patched "key='Shape', value=2.25"; log patched "key='Times', value=0x2=2"
log patched 'can.t have Times=99'; log patched 'can.t have None=1'; log patched 'There is no patch "Gone"'; log patched '"Other Picture" is left out'
DATA=$work/patched/data play unpatched "$disc" 0 <<< "60 quit"; same "$(applied)" "" "the patches applied without --patch"
grep -q "PAT: Applied patch" "$work/patched/data/log.old.txt" && ok || bad "the log before isn't kept"
echo "Version: 1.2" > "$work/patched/data/patches/patch.yml"
DATA=$work/patched/data play listless "$disc" 0 --patch "Better Picture" <<< "60 quit"; same "$(applied)" "" "the patches applied without a list"
part one; } > "$work/one.log" 2>&1 &
{ passed=0 failed=0
[ -d "$files/images" ] && { play image "$files/images/key" 0 <<< "60 shot @1.png
240 quit"; drawn "$work/image/1.png" "an encrypted image's picture"; }
play crash "$disc" 1 <<< "60 file append cache/rpcs3/TTY.log last-words
+6 crash"; code crash crashed
log crash "signal 6 (SIGABRT)"; log crash "the game's own output (end of TTY.log)"; log crash "^last-words"
c++ -std=c++17 tests/tail.cpp -o "$work/tail" && "$work/tail" > /dev/null && ok || bad "the end of the game's output"
# the window's first event read by another thread before libdecor looks for it
if cc -shared -fPIC tests/late.c -o "$work/late.so" -ldl; then
    PRELOAD=$work/late.so play late "$disc" 0 <<< "60 quit"; [ -s "$work/late/late" ] && ok || bad "nothing was late"
else bad "tests/late.c doesn't compile"; fi
# SPU programs, made up here: compiled once, then kept (x86_64). What is damaged is compiled again
kept=$work/kept/data; fresh "$kept"
DATA=$kept play kept-0 "$disc" 0 <<< "60 quit"
spu=$(find "$kept/cache/rpcs3/cache/TEST99901" -name "spu-safe-*.dat"); code=${spu%.dat}.code
if [ "$(uname -m)" != x86_64 ]; then :; elif [ -n "$spu" ]; then
python3 -I - "$spu" <<'P'
import struct, sys
with open(sys.argv[1], "ab") as f:
    for i in range(1, 21): # i additions and a return, and in every fifth the clock is read
        words = [0x1c004183] * i + [0x01a00403] * (i % 5 == 0) + [0x35000000]
        f.write(struct.pack(f">HHI{len(words)}I", 0, len(words), 0x400 * i, *words))
P
again() { # NAME HOW-MANY. The 4 with the clock are compiled again if its speed is measured as another
    DATA=$kept play "$1" "$disc" 0 <<< "60 quit"; DATA=$kept log "$1" "Workers built 20 programs, \($2\) of them already compiled"
    grep -qE "isn't kept|Compilation failed|Analyser failed" "$kept/log.txt" && bad "$1: a program wasn't compiled or kept" || ok
}
again kept-1 0; cp "$code" "$work/kept/whole"; again kept-2 '20\|16'
truncate -s -100 "$code"; again kept-3 '19\|16\|15'
printf '\377\377\377\377' | dd of="$code" bs=1 seek=120 conv=notrunc status=none; again kept-4 '19\|16\|15'; again kept-5 '20\|16'
{ head -c 32 "$work/kept/whole"; head -c 50000 /dev/urandom; } > "$code"; again kept-6 0
head -c 50000 /dev/urandom > "$code"; again kept-7 0; again kept-8 '20\|16'
rm "$code"; mkdir "$code"; again kept-9 0
else bad "no file for SPU programs"; fi
# the same data folder twice
fresh "$work/twice"
DATA=$work/twice play twice-1 "$disc" 0 <<< "600 quit" & sleep 5
DATA=$work/twice play twice-2 "$disc" 1 <<< "1 quit"; code twice-2 already-running; wait $!
part two; } > "$work/two.log" 2>&1 &
{ passed=0 failed=0
play_failing
fresh "$work/packages/data"
install() { PS3_POGUE_DATA=$work/packages/data timeout 60 "$program" install "$files/packages/$1.pkg" > "$work/packages/$1.json" 2> /dev/null; same "$(json "$work/packages/$1.json" "$2")" "$3" "installing $1"; }
install game 'd["installed"][0]["id"], d["installed"][0]["version"]' "('TEST99902', '01.00')"
DATA=$work/packages/data info packages/game.pkg 'd[0]["playable"], d[0]["id"]' "(True, 'TEST99902')"
install late 'd["error"]["code"]' wrong-version
install update 'd["installed"][0]["version"]' 01.05
DATA=$work/packages/data info packages/game.pkg 'd[0]["version"], d[0]["update"]' "('01.00', '01.05')"
mkdir "$work/packages/data/patches"; cp "$files/patches/patch.yml" "$work/packages/data/patches/"
PS3_POGUE_DATA=$work/packages/data "$program" patches "$files/packages/game.pkg" > "$work/packages/patches.json"
same "$(json "$work/packages/patches.json" '[(x["name"], x["for_version"]) for x in d]')" "[('Better Picture', None), ('Newer', '01.05')]" "patches for the installed update"
install escape 'd["error"]["code"]' install-failed
[ -z "$(find "$work" -name escaped.txt)" ] && ok || bad "a package wrote outside its folder"
DATA=$work/packages/data play installed "$files/packages/game.pkg" 0 <<< "60 shot @1.png
240 quit"; drawn "$work/installed/1.png" "an installed game's picture"
part three; } > "$work/three.log" 2>&1 &
over() { # NAME FROM LEAST MOST: how long the program went on, in milliseconds. The system then has 25 seconds: a driver closes one program at a time, and here there are many
    local left ended; left=$((($(cat "$work/$1/left") - $2) / 1000)) ended=$((($(cat "$work/$1/ended") - $2) / 1000))
    echo "$1: over after $left ms, gone after $ended ms" >> "$work/times"
    [ $left -ge "$3" ] && [ $left -lt "$4" ] && ok || bad "$1: over after $left ms"
    [ $((ended - left)) -lt 25000 ] && ok || bad "$1: gone only $((ended - left)) ms after it was over"
}
# a part of the program is stuck, and the player ends the game all the same: 3 seconds, and more when the driver, which its drawing thread waits for, is busy with others
{ passed=0 failed=0
stuck() { # PART WAY
    local name=stuck-$1-$2 log=$work/stuck-$1-$2/data/log.txt from
    { passed=0 failed=0; TIMED=1 play "$name" "$disc" 0 <<< "60 later 1500 $2
60 hang $1"; part "$name"; } &
    for ((i = 0; i < 6000; i++)); do grep -qs "Now: $2" "$log" && break; sleep 0.02; done; from=${EPOCHREALTIME/./}
    wait $!; over $name "$from" 0 8000
    read -r p f < "$work/$name.count"; passed=$((passed + p)) failed=$((failed + f))
}
for each in ppu rsx main; do for way in term close; do stuck $each $way; done; done
for way in button menu; do SCREEN_KIND=x11 stuck ppu $way; done
grep -L "Stuck:" "$work"/stuck-*/data/log.txt | grep -q . && bad "nothing was stuck" || ok
grep -l "to get stuck" "$work"/stuck-*/data/log.txt | grep -q . && bad "something wasn't there to get stuck" || ok
part stuck; } > "$work/stuck.log" 2>&1 &
# what opens the menu ends the game once it can't open any more, 10 seconds after the main thread got stuck, and not before
{ passed=0 failed=0
frozen() { # DISPLAY WAY
    local name=frozen-$1-$2 log=$work/frozen-$1-$2/data/log.txt from
    { passed=0 failed=0; SCREEN_KIND=$1 TIMED=1 play "$name" "$disc" 0 <<< "0 pads 1
60 later 1500 $2
60 hang main"; part "$name"; } &
    for ((i = 0; i < 6000; i++)); do grep -qs "Stuck: main" "$log" && break; sleep 0.02; done; from=${EPOCHREALTIME/./}
    wait $!; over $name "$from" 10000 14000
    read -r p f < "$work/$name.count"; passed=$((passed + p)) failed=$((failed + f))
}
for kind in x11 wayland; do for way in open pad; do frozen $kind $way; done; done
# busy for a while only: the menu opens after it, and the game goes on
for way in open pad; do
    play busy-$way "$disc" 0 <<< "0 pads 1
60 later 1000 $way
60 hang main 8000
700 shot @1.png
+30 quit"; log busy-$way "The menu is open"; drawn "$work/busy-$way/1.png" "the picture after a busy while"
done
part frozen; } > "$work/frozen.log" 2>&1 &
{ tests/network.sh "$work"; } > "$work/network.log" 2>&1 &
{ tests/links.sh "$work"; } > "$work/links.log" 2>&1 &
finish info broken one two three stuck frozen network links
# by themselves, as what they press has to arrive in time
tests/players.sh "$work" > "$work/players.log" 2>&1
tests/pointer.sh "$work" > "$work/pointer.log" 2>&1
finish players pointer
# nothing went to RPCS3's own folders
[ -z "$(find "$work"/*/{.config,.cache,config}/rpcs3 2> /dev/null | head -1)" ] && ok || bad "RPCS3's own folders were used"
rm -rf "$work/icon"
# The picture of the window and what the desktop knows it by
mkdir -p "$work/icon"
mkdir -p "$work/icon/data/rpcs3"; cp -al "$work/ready/rpcs3/dev_flash" "$work/icon/data/rpcs3/"
[ ! -d "$work/ready/cache" ] || cp -a "$work/ready/cache" "$work/icon/data/"
env -u VK_DRIVER_FILES HOME="$work/icon" XDG_CONFIG_HOME="$work/icon" XDG_CACHE_HOME="$work/icon/cache" SDL_AUDIO_DRIVER=dummy PS3_POGUE_DATA="$work/icon/data" \
    timeout -k 5 $((400 * ${slower:-1})) tests/hidden-desktop.sh x11 python3 -I tests/icon.py "$program" launch "$files/programs/Test Program.elf" --windowed --set core.Audio/Renderer=Null
case $? in 0) ok ;; 77) echo "(not tried: the window's picture or what the desktop knows it by, which needs an X server with xprop and xwininfo)" ;; *) bad "the window's picture or what the desktop knows it by" ;; esac
else finish info broken; echo "no FIRMWARE given: nothing was started"; fi
same "$(state)" "$before" "what is beside the games"
echo "$passed passed, $failed failed"
[ "$failed" = 0 ]
