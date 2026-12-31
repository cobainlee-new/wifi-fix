#!/bin/sh
# Wi-Fi Fix: the part that runs in the background (wifi-fix.service). (C) Cobain Lee.
# system.sh install puts it on the console, undo takes it away. It does three things:
#
#   - a signal to the router every minute. A console that sends nothing for some minutes is forgotten by some routers: it
#     still believes it is connected, but nobody answers it any more
#   - when the router stops answering all the same: joining the network again, and if that is not enough, the Wi-Fi started
#     again. Not in a game: there it waits until the game ends
#   - the Bluetooth links of the pads rest between two reports (sniff mode, 20 ms), which leaves the air to the Wi-Fi. In a
#     game they are as usual. Only while the console is connected to a Wi-Fi network
#
# It uses AutoBleem's own programs and writes nothing to the console's storage: what it did is in $LOG, in memory.
# For the tests: MW_ROOT, a folder in place of /; MW_TICK and MW_EVERY, seconds.

R=$MW_ROOT
TICK=${MW_TICK:-4}	# seconds between two looks
EVERY=${MW_EVERY:-60}	# seconds between two signals
TRIES=4			# so many signals without an answer: the connection is dead
LOG=$R/tmp/wifi-fix-keep.txt
NET=$R/sys/class/net
BT=$R/sys/class/bluetooth

note() {
	echo "$(date '+%m-%d %H:%M:%S') $*" >> "$LOG"
	# it runs for days: only the last part is kept
	lines=$((lines + 1))
	[ $lines -lt 400 ] || { tail -n 200 "$LOG" > "$LOG.new" && mv -f "$LOG.new" "$LOG"; lines=200; }
}

# seconds since the start, the time the console was suspended too
clock() { read -r now _ < "$R/proc/uptime"; now=${now%%.*}; }

# WIFI and ROUTER: the Wi-Fi interface with a way out and the router's address; empty when not connected
route() {
	WIFI= ROUTER=
	while read -r dev to via _; do
		[ "$to" = 00000000 ] && [ "$via" != 00000000 ] || continue
		[ -e "$NET/$dev/phy80211" ] || [ -e "$NET/$dev/wireless" ] || continue
		WIFI=$dev
		a=${via%??????} b=${via#??} c=${via#????}
		ROUTER=$((0x${via#??????})).$((0x${c%??})).$((0x${b%????})).$((0x$a))
		return
	done < "$R/proc/net/route"
}

# an App that is running, as AutoBleem's pad program knows it (it runs beside every App): 0 = a game of any kind, 1 = a tool
app_is_game() {
	for p in $1; do
		dir=$(tr '\0' '\n' < "$R/proc/$p/environ" 2>/dev/null | sed -n 's/^AB_APP_DIR=//p')
		[ -f "$dir/app.ini" ] || continue
		tr -d '\r' < "$dir/app.ini" | grep -qiE '^category[[:space:]]*=[[:space:]]*(tools|media)[[:space:]]*$' || return 0
	done
	return 1
}

# PLACE: game or menu. An App that calls itself a tool counts as the menu
place() {
	was=$PLACE PLACE=menu
	if pidof pcsx pcsx-ab retroarch > /dev/null; then
		PLACE=game
	elif p=$(pidof abpadd) && app_is_game "$p"; then
		PLACE=game
	fi
	[ "$PLACE" = "$was" ] || note "$PLACE"
}

# pads rest | pads usual: every Bluetooth link of the console. A pad that connected again has to be told again, so "rest" is
# said at every look; one that rests already takes no notice
pads() {
	[ "$1$pads" = usualusual ] && return
	[ "$pads" = "$1" ] || note "pads: $1"
	pads=$1
	for d in "$BT"/hci*:*; do
		[ -e "$d" ] || continue
		h=${d##*:} dev=${d##*/}
		hex=$(printf '%02x %02x' $((h & 255)) $((h >> 8)))
		if [ "$1" = rest ]; then
			hcitool -i "${dev%%:*}" cmd 0x02 0x0003 $hex 20 00 20 00 01 00 00 00
		else
			hcitool -i "${dev%%:*}" cmd 0x02 0x0004 $hex
		fi > /dev/null 2>&1
	done
}

# the signal; 0 = the router answered. One that does not answer a ping still has to answer for its address
signal() {
	ping -c 1 -W 2 "$ROUTER" > /dev/null 2>&1 && return 0
	arping -q -f -c 2 -w 3 -I "$WIFI" "$ROUTER" > /dev/null 2>&1
}

received() { read -r rx < "$NET/$WIFI/statistics/rx_bytes" || rx=0; } 2>/dev/null
wpa() { wpa_cli -p /var/run/wpa_supplicant -i "$WIFI" "$@" 2>/dev/null; }

# until the router answers, SECONDS at most. A game may start meanwhile
back() {
	clock
	from=$now
	while clock; [ $((now - from)) -lt "$1" ]; do
		signal && { clock; note "back after $((now - from)) s"; return 0; }
		place
		[ $PLACE = menu ] || pads usual
		pause 1
	done
	return 1
}

# as the App's "Restart Wi-Fi": AutoBleem's network service starts wpa_supplicant
restart() {
	wpa terminate > /dev/null
	pause 2
	systemctl restart dhclient.service
	n=0
	while ! pidof wpa_supplicant > /dev/null && [ $n -lt 8 ]; do pause 1; n=$((n + 1)); done
	pidof wpa_supplicant > /dev/null || wpa_supplicant -B -c/etc/wpa_supplicant.conf -i"$WIFI" -Dnl80211,wext > /dev/null 2>&1
}

# the router answered before and does not any more
recover() {
	# not joined: wpa_supplicant looks for the network by itself, or the user left it
	wpa status | grep -q '^wpa_state=COMPLETED' || { bad=0; return; }
	note "the router does not answer: joining again"
	wpa reassociate > /dev/null
	if back 25; then
		bad=0 again=2
	elif [ $PLACE = game ] || pidof abwifi > /dev/null; then
		bad=0		# nothing is stopped in a game, or while someone is in the Wi-Fi menu
	else
		note "still no answer: the Wi-Fi started again"
		restart
		if ! back 45; then
			note "still no answer: next try in $again min"
			clock
			next=$((now + again * 60))
			again=$((again * 2))
			[ $again -le 30 ] || again=30
			return
		fi
		bad=0 again=2
	fi
	clock
	next=$((now + EVERY))
}

# a sleep that a stop can interrupt
pause() { sleep "$1" & wait $!; }

trap 'pads usual; note stop; exit 0' TERM INT
lines=0 PLACE= pads=usual next=0 bad=0 again=2 known= on=
mkdir -p "$R/tmp"
: > "$LOG"
note start
while :; do
	place
	route
	if [ -z "$WIFI" ]; then
		[ -z "$on" ] || note "not connected"
		on= bad=0 next=0
		pads usual
		pause "$TICK"
		continue
	fi
	if [ $PLACE = game ]; then pads usual; else pads rest; fi
	[ "$was" = game ] && [ $PLACE = menu ] && bad=0 next=0	# after a game: a look at once
	clock
	if [ "$now" -ge $next ]; then
		next=$((now + EVERY))
		if signal; then
			[ -n "$on" ] || note "connected, the router $ROUTER answers"
			[ $bad = 0 ] || note "the router answers again"
			on=1 known=$ROUTER bad=0 again=2
		elif [ "$known" = "$ROUTER" ]; then
			received
			[ $bad != 0 ] || first=$rx
			bad=$((bad + 1))
			[ $bad != 1 ] || note "no answer"
			if [ $((rx - first)) -gt 100000 ] || [ "$rx" -lt "$first" ]; then
				bad=0	# much comes in: it is only busy
			elif [ $PLACE = menu ]; then
				[ $bad -lt $TRIES ] && next=0 || recover
			fi
		fi
	fi
	pause "$TICK"
done
