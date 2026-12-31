#!/bin/sh
# Wi-Fi Fix - an AutoBleem 2 App for the PlayStation Classic. (C) Cobain Lee.
# The screen is bin/abwifi: the Wi-Fi settings, and the driver's install and undo (system.sh does those). Should it not
# start, AutoBleem's own question dialog (abdialog) offers the install and the undo. The log is last-run.txt.

. "$(dirname "$0")/../../Autobleem/rc/app_env.sh"
cd "$AB_APP_DIR" || exit 1
LOG=$AB_APP_DIR/last-run.txt
[ -f "$LOG" ] && mv -f "$LOG" "$AB_APP_DIR/last-run.prev.txt"
echo "Wi-Fi Fix 1.1 - $(date)" > "$LOG"

[ -d /tmp/lib ] && LD_LIBRARY_PATH="/tmp/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" && export LD_LIBRARY_PATH
SDL_AUDIODRIVER=dummy
export SDL_AUDIODRIVER AB_APP_DIR
unset AB_DEBUG_PORT

# from RAM: the stick may be busy, or pulled out
RUN_DIR=/tmp/wifi-fix
mkdir -p "$RUN_DIR"
if cp -f "$AB_APP_DIR/bin/abwifi" "$RUN_DIR/abwifi.new" 2>> "$LOG" && chmod 755 "$RUN_DIR/abwifi.new" && mv -f "$RUN_DIR/abwifi.new" "$RUN_DIR/abwifi"; then
	"$RUN_DIR/abwifi" "$AB_APP_DIR/font.ttf" >> "$LOG" 2>&1 < /dev/null
	rc=$?
	sync
	[ $rc = 0 ] && exit 0
	echo "abwifi ended with $rc" >> "$LOG"
fi

DIALOG=${MW_DIALOG:-$AB_ROOT/Autobleem/bin/autobleem/abdialog}
ASK=/tmp/wifi-fix.ask

# ask BUTTONS LINE...: the letter pressed (X O S T), nothing when no question could be shown
ask() {
	only=$1
	shift
	: > "$ASK"
	for l in "$@"; do printf 'FTEXT\t640\t120\t12\t-\t255\t255\t255\t%s\n' "${l:- }" >> "$ASK"; done
	"$DIALOG" choice -only "$only" -file "$ASK" >> "$LOG" 2>&1 < /dev/null
	rc=$?
	rm -f "$ASK"
	case $rc in
	100) KEY=X ;;
	101) KEY=O ;;
	102) KEY=S ;;
	103) KEY=T ;;
	*) KEY=; echo "the dialog ended with $rc" >> "$LOG" ;;
	esac
}

# work ACTION: in a session of its own, so leaving the App (Start+Select, Reset) cannot stop it half way
work() {
	echo "--- $1" >> "$LOG"
	setsid sh "$AB_APP_DIR/system.sh" "$1" >> "$LOG" 2>&1 < /dev/null
	sync
	MESSAGE=$(tail -n 1 "$LOG")
}

while :; do
	work status
	ask XSTO "$MESSAGE" " " "Cross: install the Wi-Fi driver" "Square: restore the original AutoBleem" \
		"Triangle: save a report on the stick" "Circle: exit"
	case $KEY in
	X)
		ask XO "Installs a Wi-Fi driver for the TP-Link TL-WN725N, and a part that keeps the Wi-Fi connected in the background, in the console's AutoBleem files. The kernel is not touched, and the original can be put back at any time." " " \
			"The screen can go dark for a few seconds." " " "Cross: install" "Circle: cancel"
		[ "$KEY" = X ] || continue
		work install
		;;
	S)
		ask XO "Put AutoBleem back as it was before the Wi-Fi fix?" " " "Cross: restore" "Circle: cancel"
		[ "$KEY" = X ] || continue
		work undo
		;;
	T) work report ;;
	*) exit 0 ;;
	esac
	ask X "$MESSAGE" " " "Cross: OK"
	[ -n "$KEY" ] || exit 0
done
