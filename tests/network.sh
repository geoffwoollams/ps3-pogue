#!/bin/bash
# The local network, with small programs of its own (net.py) and two computers made up on this one: network namespaces with a
# cable between them, or a tunnel. They find each other, whatever lies between.
# usage: [OTHER=PROGRAM] tests/network.sh FOLDER    a folder with ready/ in it, as tests/run.sh makes it. Told in the end: PASSED FAILED, in FOLDER/network.count
# OTHER: what the second computer has, such as an older ps3-pogue. The names of the players aren't looked at then
cd "$(dirname "$0")/.." || exit 1
if [ -z "${2:-}" ]; then # the parts at once, each with computers of its own
    rm -rf "$1/network"; mkdir -p "$1/network"
    for parts in "cable outside off web" "copies tunnel named" four $([ -n "${OTHER:-}" ] || echo names); do
        for part in $parts; do unshare -rn tests/network.sh "$1" $part > "$1/network/$part.out" 2>&1 & done; wait
    done
    cat "$1"/network/*.out
    cat "$1"/network/*/count | awk '{ p += $1; f += $2 } END { print p, f }' > "$1/network.count"
    [ "$(cat "$1"/network/*/count | wc -l)" = $([ -n "${OTHER:-}" ] && echo 8 || echo 9) ] && [ "$(cut -d' ' -f2 "$1/network.count")" = 0 ]; exit
fi
. tests/alone.sh
work=$1/network/$2 program=${PS3_POGUE:-$PWD/dist/ps3-pogue/ps3-pogue} failed=0 passed=0 ready=$1/ready
mkdir -p "$work"
ok() { passed=$((passed + 1)); }
bad() { failed=$((failed + 1)); echo "FAILED: $1"; }
same() { [ "$1" = "$2" ] && ok || bad "$3 is $1, not $2"; }
python3 tests/net.py "$work/programs" || exit 1

unshare -n sleep 3000 & other=$!
trap 'kill $other 2> /dev/null; rm -rf "$alone"' EXIT
until [ "$(readlink /proc/$other/ns/net)" != "$(readlink /proc/$$/ns/net)" ]; do sleep 0.05; done
second() { nsenter -t $other -n "$@"; }
ip link set lo up; second ip link set lo up
ip link add cable type veth peer name cable netns $other
ip addr add 10.77.0.1/24 brd + dev cable; ip link set cable up
second ip addr add 10.77.0.2/24 brd + dev cable; second ip link set cable up
tunnel() { # ADDRESS ADDRESS ROUTE: WireGuard over the cable, which has no broadcasts
    local one two where
    one=$(wg genkey) two=$(wg genkey)
    for where in "" second; do $where ip link add wg9 type wireguard; done
    wg set wg9 private-key <(echo "$one") listen-port 5555 peer "$(wg pubkey <<< "$two")" allowed-ips 0.0.0.0/0 endpoint 10.77.0.2:5555
    echo "$two" > "$work/two.key"
    second wg set wg9 private-key "$work/two.key" listen-port 5555 peer "$(wg pubkey <<< "$one")" allowed-ips 0.0.0.0/0 endpoint 10.77.0.1:5555
    ip addr add "$1" dev wg9; ip link set wg9 up; second ip addr add "$2" dev wg9; second ip link set wg9 up
    [ -z "$3" ] || { ip route add "$3" dev wg9; second ip route add "$3" dev wg9; }
    export PS3_POGUE_LAN_INTERFACE=wg9
}

run() { # WHERE NAME PROGRAM [OPTION...]
    local where=$1 name=$2 which=$3 program=$program; shift 3
    [ "$where" = "" ] || program=${OTHER:-$program}
    [ -d "$work/$name/data" ] || { mkdir -p "$work/$name/data/rpcs3"; cp -al "$ready/rpcs3/dev_flash" "$work/$name/data/rpcs3/"; cp -a "$ready/cache" "$work/$name/data/"; }
    $where env NETWORK=same HOME="$work/$name" tests/hidden-desktop.sh x11 env PS3_POGUE_DATA="$work/$name/data" timeout -k 5 400 "$program" launch \
        "$work/programs/$which.elf" --windowed --set core.Audio/Renderer=Null "$@" > "$work/$name/out" 2> "$work/$name/err"
    echo $? > "$work/$name/status"
}
answer() { # NAME PROGRAM EXPRESSION EXPECTED
    [ -f "$work/$1/answers" ] || python3 tests/net.py read "$work/$1/data/rpcs3/dev_hdd0/tmp/net.bin" "$work/programs/$2.json" > "$work/$1/answers"
    same "$(python3 -I -c 'import json, sys; d = json.load(open(sys.argv[1])); print(eval(sys.argv[2]))' "$work/$1/answers" "$3" 2>&1 | tail -1)" "$4" "$1: $3"
}
open_ports() { cat /proc/net/udp /proc/net/tcp | grep -v local_address | awk '{print $2}' | sort | tr '\n' ' '; }
who() { grep -o "This console is .*" "$work/$1/data/log.txt" | grep -oE "10(\.[0-9]+){3}"; }
met() { # HOST'S JOINER'S [JOINER'S-PROGRAM]
    set -- "$1" "$2" "$(who "$1")" "$(who "$2")" "${3:-join}"
    answer "$1" host '[d[x] for x in ("bind", "bind stream", "listen", "bind p2p", "asked", "answered", "large received", "stream received", "stream sent", "p2p received", "p2p sent")]' "[0, 0, 0, 0, 4, 4, 5000, 5, 5, 6, 6]"
    answer "$1" host 'd["bind the same port"]' -48
    answer "$1" host '(d["from"], d["stream from"])' "('$4', '$4')"
    answer "$2" "$5" '[d[x] for x in ("asks", "heard", "large sent", "connect", "stream sent", "stream received", "p2p sent", "p2p received", "from")]' "[4, 4, 5000, 0, 5, 5, 6, 6, '$3']"
}

case $2 in
cable)
same "$(open_ports)" "" "ports before"
run "" quiet quiet & until grep -q "(UDP) is open" "$work/quiet/data/log.txt" 2> /dev/null || [ -e "$work/quiet/status" ]; do sleep 0.2; done
sleep 2; same "$(open_ports)" "00000000:BA0E " "ports of a program without network"; wait $!
same "$(cat "$work/quiet/status")" 0 "the quiet program's status"

run "" host-a host & a=$!; run second join-b join & wait $a $!
met host-a join-b
run second host-b host & a=$!; run "" join-a join & wait $a $!
met host-b join-a
grep -h "Console PSID" "$work"/{host-a,join-b,host-b,join-a}/data/settings.yml | sort | uniq -d | grep -q . && bad "two consoles have the same id" || ok
# a stream that was refused leaves nothing busy, however long its socket is kept: the time used by each thread without a name, but the main one
run "" host-r lone-host & a=$!; run second refused refused & b=$!
while kill -0 $b 2> /dev/null; do
    for pid in $(pgrep -f "^$program launch $work/programs/refused.elf"); do
        for task in /proc/"$pid"/task/*; do [ "${task##*/}" = "$pid" ] || cat "$task/stat"; done 2> /dev/null > "$work/refused/now"
        [ -s "$work/refused/now" ] && mv "$work/refused/now" "$work/refused/threads"
    done; sleep 0.3
done; wait $a $b
answer refused refused 'd["heard"], d["connect"]' "(4, -61)"
same "$(grep "(${program##*/}" "$work/refused/threads" | sed 's/.*) //' | awk '$12 + $13 > 200' | wc -l)" 0 "threads kept busy by a refused stream"
 ;;

# two on one computer, whichever is first
copies)
run "" one host & a=$!
until grep -q "The window is" "$work/one/data/log.txt" 2> /dev/null; do sleep 0.2; done
run "" two join & wait $a $!
met one two
run "" three join & a=$!
until grep -q "The window is" "$work/three/data/log.txt" 2> /dev/null; do sleep 0.2; done
run "" four host & wait $a $!
met four three ;;

# no broadcasts, 30 ms away and a packet in a hundred lost: found by asking every address there
tunnel)
tunnel 10.88.0.1/24 10.88.0.2/24
tc qdisc add dev cable root netem delay 30ms 5ms; second tc qdisc add dev cable root netem delay 30ms 5ms
run "" host-t host & a=$!; run second join-t join & wait $a $!
met host-t join-t ;;

# two on each computer, and no broadcasts. The first on one of them has left again, so nobody is at the first port there
four)
tunnel 10.88.0.1/24 10.88.0.2/24
tc qdisc add dev cable root netem delay 15ms 3ms; second tc qdisc add dev cable root netem delay 15ms 3ms
opened() { for _ in {1..1500}; do grep -q "(UDP) is open" "$work/$1/data/log.txt" 2> /dev/null && return; sleep 0.1; done; bad "$1 has no network"; }
some() { run "$1" "$2" "$3" --set core.Video/Renderer=Null; }
some "" first host & left=$!; opened first
some "" one four-1 & a=$!; opened one; some "" two four-2 & a="$a $!"; opened two
pkill -TERM -f "^$program launch $work/programs/host.elf"; wait $left
some second three four-3 & a="$a $!"; some second four four-4 & a="$a $!"; wait $a
for each in one:four-1 two:four-2 three:four-3 four:four-4; do
    answer "${each%:*}" "${each#*:}" '[d.get("heard %d" % n, n) for n in (1, 2, 3, 4)]' "[1, 2, 3, 4]"
    same "$(cat "$work/${each%:*}/status")" 0 "the status of ${each%:*}"
done
same "$(grep -oh "47630 (UDP) is open" "$work"/{one,two}/data/log.txt)" "" "who has the first port"
# whoever comes later finds them soon
python3 -I - "$work/four/data/log.txt" <<'END' && ok || bad "the last one didn't find the others within 10 s"
import re, sys
log = open(sys.argv[1], errors="replace").read()
at = lambda text: [int(h) * 3600 + int(m) * 60 + float(s) for h, m, s in re.findall(r"(\d+):(\d\d):(\d\d\.\d+)[^\n]*" + text, log)]
sys.exit(not at("Another console")[2:] or at("Another console")[2] - at("The game uses the network")[0] > 10)
END
 ;;

# too many addresses to ask: one of them is told where the other is. Its game asks only once, before anybody is known
named)
tunnel 10.88.0.1/32 10.99.0.2/32 10.80.0.0/12
ip route add 10.99.0.2 dev wg9; tc qdisc add dev cable root netem delay 10ms
run "" host-n host & a=$!; until grep -q "port 5000" "$work/host-n/data/log.txt" 2> /dev/null; do sleep 0.2; done
run second join-n once --set lan_peers=10.88.0.1 & wait $a $!
met host-n join-n once ;;

# no names are looked up, and what others send is looked at closely
outside)
run "" outside outside
answer outside outside '{v for k, v in d.items() if k.startswith(("send ", "connect "))}' "{-65}"
answer outside outside '(d["bind"], d["to itself"], d["from itself"], d["from"], d["to an address"])' "(0, 3, 3, '127.0.0.1', 3)"
run "" hears hears --set player_name=Kiri & a=$!
until grep -q "port 5001" "$work/hears/data/log.txt" 2> /dev/null; do sleep 0.2; done
second python3 tests/net.py attack 10.77.0.1 > "$work/attack" 2>&1 || bad "the attack: $(tail -1 "$work/attack")"; wait $a
same "$(cat "$work/hears/status")" 0 "the status after an attack"
answer hears hears 'sum(v == 6 for k, v in d.items() if k.startswith("heard")), d["from"]' "(4, '10.9.8.7')"
same "$(grep -oP "Names: \K.* is another.*" "$work/hears/data/log.txt")" "Kiri is another player's name, so player 1 is Kiri 3" "the name after an attack"
answer hears hears 'd["stream received"], d["stream from"]' "(6, '10.9.8.7')" ;;

# what the players are called: the same everywhere in a console, and no two alike, also when they start with the same name
names)
some() { run "$@" --set core.Video/Renderer=Null; }
told() { # NAME...: what the game of each was told last, with a "?" if the console contradicted itself
    for each; do python3 tests/net.py names "$work/$each/data/rpcs3/dev_hdd0/tmp/net.bin" 2> /dev/null | python3 -I -c 'import json, sys
last = json.load(sys.stdin)[-1]; print(last[0] + ("" if last[:4] == last[:1] * 4 and not last[4] else "?"))' || echo nothing; done | sort | tr '\n' ','
}
some "" one names --set player_name=Kiri & a=$!; some "" two names --set player_name=Kiri & wait $a $!
same "$(told one two)" "Kiri,Kiri 2," "two copies with one name"
some "" near-1 names --set player_name=Kiri & a=$!; some "" near-2 names --set player_name=kiri & a="$a $!"
some second far-1 names --set player_name=Kiri & a="$a $!"; some second far-2 names --set "player_name=Kiri 2" & wait $a $!
same "$(told near-1 near-2 far-1 far-2 | tr ',' '\n' | tr A-Z a-z | sort -u | grep -c "^kiri\( [2-9]\)\{0,2\}$")" 4 "four copies with one name: $(told near-1 near-2 far-1 far-2)"
for i in first again; do # drawn ones, which stay
    some "" own-1 names & a=$!; some second own-2 names & wait $a $!
    cat "$work"/own-{1,2}/data/player_name | sort | tr '\n' ',' > "$work/$i"
    same "$(told own-1 own-2)" "$(cat "$work/$i")" "names drawn, $i"
done
same "$(cat "$work/first")" "$(cat "$work/again")" "names drawn, the second time"
same "$(tr ',' '\n' < "$work/first" | uniq | grep -cxFf src/player_names.txt)" 2 "drawn names from the list"
some "" alone names --set lan_play=off --set player_name=Kiri; same "$(told alone)" "Kiri," "the name without a network"
 ;;

# the internet: a server and one that looks up names, which only a game hears of that may use it, with or without the local network
web)
second ip addr add 203.0.113.5/32 dev cable; ip route add default via 10.77.0.2
echo "nameserver 127.0.0.1" > "$work/resolv.conf"
second python3 tests/net.py serve "$work/heard" & serves=$!; python3 tests/net.py look-up "$work/heard" & looks=$!
asking() { WORK=$work unshare -m bash -c 'mount --bind "$WORK/resolv.conf" /etc/resolv.conf && exec "$@"' - "$@"; }
OTHER=$program
run asking shut web
answer shut web '{d[x] for x in ("asks", "connect to a number", "sent")}' "{-65}"
answer shut web 'd["told"] < 0 and d["connect"] < 0 and d["received"] < 0' True
same "$(cat "$work/heard" 2> /dev/null)" "" "what was heard of a game without the internet"
for each in "open-1 on" "open-2 off"; do
    run asking "${each% *}" web --set internet=on --set lan_play="${each#* }"
    answer "${each% *}" web '[d[x] for x in ("asks", "told", "connect", "stream sent", "stream received", "connect to a number", "sent", "received")]' "[29, 45, 0, 5, 10, 0, 3, 6]"
    answer "${each% *}" web '(d["from"], d["stream from"])' "('8.8.8.8', '203.0.113.5')"
done
same "$(LC_ALL=C sort "$work/heard" | uniq -c | awk '{print $1, $2, $3}' | paste -sd,)" "4 TCP ,2 UDP 7,2 name " "what was heard"
kill $serves $looks ;;

# switched off: no port at all
off)
run "" off lone-host --set lan_play=off & a=$!
until grep -q "port 5000" "$work/off/data/log.txt" 2> /dev/null; do sleep 0.2; done
sleep 1; same "$(open_ports | tr ' ' '\n' | grep -vc '^0100007F:\|^$')" 0 "ports for others when it is off"
run second off-b lone-join; wait $a
answer off lone-host 'd["asked"] < 0' True ;;
esac
echo "$passed $failed" > "$work/count"
[ "$failed" = 0 ]
