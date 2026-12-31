#!/bin/bash
# Tests of the background part (app/wifi-fix/files/keep.sh) in a made-up console, whose clock only moves when something waits,
# so hours pass in seconds. The router forgets a console that sent nothing for five minutes. Needs nothing but the shell:
#   bash test/keep.sh [SHELL] [scenario...]        SHELL: the one that runs keep.sh (sh)
SH=${1:-sh}; shift; HERE=$(cd "$(dirname "$0")" && pwd); KEEP=${KEEP:-$HERE/../app/wifi-fix/files/keep.sh}
ALL="hold rejoin restart dead ingame tool gameapp away never busy menu suspend newpad nobt otherway stop log"
pass=0; fail=0; TOP=$(mktemp -d /tmp/keep.XXXXXX) || exit 9; trap 'rm -rf "$TOP"' EXIT
export T
ok() { if eval "$2"; then pass=$((pass+1)); echo "ok   $S: $1"; else fail=$((fail+1)); echo "FAIL $S: $1"; tail -n 8 $T/tmp/wifi-fix-keep.txt | sed 's/^/       /'; fi; }

# the console: $T/w is its state, one file for each thing; "t" the clock, "dead" = the router has forgotten it
new() {
	T=$TOP/$S; mkdir -p $T/bin $T/w $T/proc/net $T/sys/class/net/wlan0/phy80211 $T/sys/class/net/wlan0/statistics $T/sys/class/net/rndis0 $T/tmp $T/sys/class/bluetooth/hci0 $T/sys/class/bluetooth/hci0:73 $T/sys/class/bluetooth/hci0:266
	echo 100 > $T/w/t; echo 100 > $T/w/sent; echo COMPLETED > $T/w/state; echo 5000 > $T/sys/class/net/wlan0/statistics/rx_bytes; : > $T/w/run; : > $T/w/calls; : > $T/w/events
	connected 0100A8C0; echo "100.00 300.00" > $T/proc/uptime
	cat > $T/bin/lib <<'L'
for last; do :; done; read -r t < $T/w/t; rxf=$T/sys/class/net/wlan0/statistics/rx_bytes
say() { echo "$t $*" >> $T/w/calls; }
# go SECONDS: the time passes, and what was planned for it happens
go() {
	t=$((t + $1)); echo $t > $T/w/t; echo "$t.00 $t.00" > $T/proc/uptime
	while read -r at what < $T/w/events && [ $at -le $t ]; do sed -i 1d $T/w/events; eval "$what"; done
	[ ! -e $T/w/rate ] || { read -r rate < $T/w/rate; read -r rx < $rxf; echo $((rx + $1 * rate)) > $rxf; }
}
# something is sent to the router: does it answer?
send() {
	read -r sent < $T/w/sent; [ $((t - sent)) -le 300 ] || : > $T/w/dead
	echo $t > $T/w/sent
	[ ! -e $T/w/dead ] && [ ! -e $T/w/deaf ] && [ -s $T/w/way ]
}
connected() { printf 'Iface\tDestination\tGateway \tFlags\nrndis0\t00000000\t0101A8C0\t0003\nwlan0\t00000000\t%s\t0003\t0\nwlan0\t0000A8C0\t00000000\t0001\n' $1 > $T/proc/net/route; echo $1 > $T/w/way; }
apart() { printf 'Iface\tDestination\tGateway \tFlags\n' > $T/proc/net/route; : > $T/w/way; }
L
	stub sleep 'go $1; read -r end < $T/w/end; [ $t -lt $end ] || kill -TERM $PPID'
	stub ping 'say ping $last; send || { go 2; exit 1; }'
	stub arping 'say arping $last; send || { go 3; exit 1; }'
	stub hcitool 'say hcitool "$@"'
	stub pidof 'r=1; while read -r name pid; do for n; do [ $n != "$name" ] || { echo $pid; r=0; }; done; done < $T/w/run; exit $r'
	stub wpa_cli 'case $last in status) echo "wpa_state=$(cat $T/w/state)";; reassociate) say rejoin; [ -e $T/w/hard ] || rm -f $T/w/dead; echo $t > $T/w/sent;; terminate) say terminate; sed -i /^wpa_supplicant/d $T/w/run;; esac'
	stub systemctl 'say systemctl "$@"; [ -e $T/w/broken ] || rm -f $T/w/dead; echo $t > $T/w/sent; [ -e $T/w/nowpa ] || echo "wpa_supplicant 40" >> $T/w/run'
	stub wpa_supplicant 'say wpa_supplicant "$@"; echo "wpa_supplicant 41" >> $T/w/run'
	$T/bin/pidof nothing; [ $? = 1 ] || { echo "FAIL $S: programs cannot run in $T (docker: --tmpfs /tmp:exec)"; fail=99; exit; }
}
stub() { printf '#!/bin/sh\n. $T/bin/lib\n%s\n' "$2" > $T/bin/$1; chmod 755 $T/bin/$1; }
connected() { printf 'Iface\tDestination\tGateway \tFlags\nrndis0\t00000000\t0101A8C0\t0003\nwlan0\t00000000\t%s\t0003\t0\nwlan0\t0000A8C0\t00000000\t0001\n' $1 > $T/proc/net/route; echo $1 > $T/w/way; }
at() { echo "$1 $2" >> $T/w/events; }		# in this order
run() { echo $1 > $T/w/end; PATH=$T/bin:$PATH MW_ROOT=$T timeout 100 $SH "$KEEP" > $T/out 2>&1; RC=$?; }
said() { grep -q "$1" $T/tmp/wifi-fix-keep.txt; }
calls() { grep -c "^[0-9]* $1" $T/w/calls; }
between() { awk -v a=$1 -v b=$2 -v s="$3" '$1 >= a && $1 < b && index($0, s) {n++} END {print n + 0}' $T/w/calls; }
app() { mkdir -p $T/app $T/proc/77; printf '[app]\r\nTitle=x\r\nCategory=%s\r\n' "$1" > $T/app/app.ini; printf 'A=1\0AB_APP_DIR=%s\0B=2\0' $T/app > $T/proc/77/environ; echo "abpadd 77" > $T/w/run; }

scenario() { S=$1; new; case $S in
hold)	# three hours in the menu
	run 10900; ok "the router never forgets it" '[ ! -e $T/w/dead ] && [ $(calls rejoin) = 0 ] && [ $(calls systemctl) = 0 ]'
	ok "about one signal a minute ($(calls ping) in 180 min), no longer gap than 70 s" '[ $(calls ping) -ge 160 ] && [ $(calls ping) -le 181 ] && [ $(awk "/ ping /{if (p && \$1-p > m) m=\$1-p; p=\$1} END {print m}" $T/w/calls) -le 70 ]'
	ok "to the router, by the Wi-Fi" '[ $(calls "ping 192.168.0.1$") = $(calls ping) ]'
	ok "both pads rest, 20 ms" 'grep -q "hcitool -i hci0 cmd 0x02 0x0003 49 00 20 00 20 00 01 00 00 00$" $T/w/calls && grep -q "hcitool -i hci0 cmd 0x02 0x0003 0a 01 20 00 20 00 01 00 00 00$" $T/w/calls'
	ok "nothing said on the way" '[ ! -s $T/out ]';;
rejoin)	at 1000 ': > $T/w/dead'; run 3000; ok "joined again, once, and that was enough" '[ $(calls rejoin) = 1 ] && [ $(calls systemctl) = 0 ] && said "back after" && [ ! -e $T/w/dead ]'
	ok "within two minutes" '[ $(between 1000 1120 rejoin) = 1 ]';;
restart) at 1000 ': > $T/w/dead; : > $T/w/hard'; run 3000; ok "joining was not enough: the Wi-Fi started again" '[ $(calls rejoin) = 1 ] && [ $(calls terminate) = 1 ] && [ $(calls "systemctl restart dhclient.service") = 1 ] && [ $(calls wpa_supplicant) = 0 ] && said "back after"'
	S=restart-by-hand; new; at 1000 ': > $T/w/dead; : > $T/w/hard; : > $T/w/nowpa'; run 3000; ok "no wpa_supplicant from the service: by hand" '[ $(calls "wpa_supplicant -B -c/etc/wpa_supplicant.conf -iwlan0 -Dnl80211,wext") = 1 ]';;
dead)	at 1000 ': > $T/w/dead; : > $T/w/hard; : > $T/w/broken'; run 11800; ok "nothing helps: tried less and less often ($(calls rejoin) times in 3 hours)" '[ $(calls rejoin) -ge 4 ] && [ $(calls rejoin) -le 10 ]';;
ingame)	at 1000 'echo "pcsx 50" > $T/w/run'; at 1300 ': > $T/w/dead'; at 3000 ': > $T/w/run'; run 4000
	ok "as the game starts the pads are as usual, once" '[ $(between 1000 1015 "0x0004 49 00") = 1 ] && [ $(between 1000 3000 0x0004) = 2 ] && [ $(between 1010 3000 0x0003) = 0 ]'
	ok "the signal goes on in the game" '[ $(between 1000 1300 ping) -ge 4 ]'
	ok "nothing is stopped in the game" '[ $(between 1000 3000 rejoin) = 0 ] && [ $(calls systemctl) = 0 ]'
	ok "back within a minute after it" '[ $(between 3000 3060 rejoin) = 1 ] && said "back after"'; ok "and the pads rest again" '[ $(between 3000 3010 0x0003) -ge 2 ]';;
tool)	app Tools; run 1000; ok "in a tool (G-Drive Downloader) the pads rest" '[ $(calls "hcitool.*0x0003") -ge 100 ] && ! said game';;
gameapp) app Games; run 1000; ok "a game that is an App: pads as usual" '[ $(calls hcitool) = 0 ] && said game'; S=gameapp-pe; new; app PE; run 500; ok "a PE mod too" '[ $(calls hcitool) = 0 ]'
	S=gameapp-retroarch; new; echo "retroarch 9" > $T/w/run; run 500; ok "RetroArch too" '[ $(calls hcitool) = 0 ]';;
away)	at 1000 'apart'; at 2000 'connected 0100A8C0'; run 3000; ok "not connected: no signal, the pads as usual" '[ $(between 1010 2000 ping) = 0 ] && [ $(between 1000 1015 0x0004) = 2 ] && [ $(between 1015 2000 hcitool) = 0 ] && said "not connected"'
	ok "nothing done to the Wi-Fi" '[ $(between 1000 2000 rejoin) = 0 ] && [ $(calls systemctl) = 0 ]'
	S=away-looking; new; at 1000 'echo SCANNING > $T/w/state; : > $T/w/deaf'; run 3000; ok "wpa_supplicant is looking for the network: left alone" '[ $(calls rejoin) = 0 ] && [ $(calls systemctl) = 0 ]';;
never)	: > $T/w/deaf; run 5000; ok "a router that never answers: nothing is done" '[ $(calls rejoin) = 0 ] && [ $(calls systemctl) = 0 ] && [ $(calls arping) -ge 50 ]';;
busy)	at 1000 ': > $T/w/deaf; echo 30000 > $T/w/rate'; run 3000; ok "a slow download with lost signals is not cut" '[ $(calls rejoin) = 0 ] && [ $(calls systemctl) = 0 ]';;
menu)	at 1000 ': > $T/w/dead; : > $T/w/hard; echo "abwifi 60" >> $T/w/run'; run 1500; ok "someone in the Wi-Fi menu: joined again, never stopped" '[ $(calls rejoin) -ge 1 ] && [ $(calls systemctl) = 0 ] && [ $(calls terminate) = 0 ]';;
suspend) at 1000 'go 7200'; run 9500; ok "after two hours suspended: back within a minute" '[ $(between 8200 8262 rejoin) = 1 ] && said "back after"';;
newpad)	at 1000 'mkdir $T/sys/class/bluetooth/hci0:12'; run 1100; ok "a pad that connects later rests too" '[ $(between 1000 1010 "0x0003 0c 00") -ge 1 ]';;
nobt)	rm -r $T/sys/class/bluetooth; run 1000; ok "no Bluetooth" '[ $(calls hcitool) = 0 ] && [ $(calls ping) -ge 13 ] && [ ! -s $T/out ]';;
otherway) connected FE02010A; run 500; ok "another router's address" '[ $(calls "ping 10.1.2.254$") = $(calls ping) ] && [ $(calls ping) -ge 5 ]'
	S=otherway-cable; new; rm -r $T/sys/class/net/wlan0/phy80211; run 500; ok "a way out that is not Wi-Fi is not looked at" '[ $(calls ping) = 0 ] && [ $(calls hcitool) = 0 ]';;
stop)	run 500; ok "stopped: ends well, the pads as usual" '[ $RC = 0 ] && [ "$(tail -n 2 $T/w/calls | grep -c 0x0004)" = 2 ] && said stop';;
log)	for i in $(seq 1 700); do at $((100 + i * 10)) 'if [ -s $T/w/run ]; then : > $T/w/run; else echo "pcsx 5" > $T/w/run; fi'; done; run 7300; ok "its notes do not grow for ever" '[ $(wc -l < $T/tmp/wifi-fix-keep.txt) -le 400 ] && [ $(calls hcitool) -gt 500 ]';;
*) echo "no such scenario: $S"; fail=$((fail+1));; esac; }

for s in ${*:-$ALL}; do ( pass=0 fail=0; scenario $s; echo "$pass $fail" > $TOP/$s.n ) > $TOP/$s.o 2>&1 & done; wait
for s in ${*:-$ALL}; do cat $TOP/$s.o; read -r p f < $TOP/$s.n || f=1; pass=$((pass+p)); fail=$((fail+f)); done
echo "keep.sh in $SH: $pass passed, $fail failed"; [ $fail = 0 ]
