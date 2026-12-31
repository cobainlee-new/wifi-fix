#!/bin/bash
# Tries abwifi-host against fake_wpa.py inside the build image, with scripted buttons and screenshots; every scenario by default:
#   docker run --rm --security-opt seccomp=unconfined -v "<mods/wifi-fix>:/work" ghcr.io/autobleem2/autobleem-build:latest bash /work/screen/test/run_test.sh [scenario...]
# "deadrouter" (alone, with --cap-add NET_ADMIN) is not among them: it changes the container's own network
set -u
ALL="original main details saved change changewrong showcoded forget connect auto first hidden restart dead off offboot nostick fix update restore restoreall failed report undone padback"
if [ $# != 1 ] || [ "$1" = all ]; then
	[ $# = 0 ] || [ "${1:-}" = all ] && set -- $ALL
	rm -rf /tmp/res; mkdir -p /tmp/res
	printf '%s\n' "$@" | xargs -P 6 -I{} sh -c 'bash /work/screen/test/run_test.sh {} > /tmp/res/{} 2>&1'
	for s in "$@"; do cat /tmp/res/$s; done | grep -E "^(ok|FAIL)|exit [^0]|Sanitizer|runtime error"
	echo "$(cat /tmp/res/* | grep -c '^ok') ok, $(cat /tmp/res/* | grep -c '^FAIL') failed"
	! cat /tmp/res/* | grep -qE '^FAIL|Sanitizer|runtime error'; exit
fi
S=$1; T=/tmp/t-$S; OUT=/work/out/test-$S
rm -rf $T $OUT; mkdir -p $OUT $T/net/wlan0/device $T/drivers/8188eu $T/ctrl $T/run $T/etc/modprobe.d $T/etc/autobleem $T/sys/class/rfkill/rfkill0 $T/app $T/bin
ln -s $T/drivers/8188eu $T/net/wlan0/device/driver; mkdir $T/net/wlan0/phy80211 $T/net/wlan0/wireless; echo 11:22:33:44:55:66 > $T/net/wlan0/address
echo wlan > $T/sys/class/rfkill/rfkill0/type; echo 0 > $T/sys/class/rfkill/rfkill0/soft; mkdir -p $T/sys/class; ln -s $T/net $T/sys/class/net
CONF=$T/etc/wpa_supplicant.conf
cat > $CONF <<'C'
ctrl_interface=/var/run/wpa_supplicant
update_config=1

network={
	ssid="bluebird-home"
	psk="correct-pass"
}

network={
	ssid="bluebird-office"
	psk="abcdefgh"
}
C
printf 'bluebird-home\ncorrect-pass\n' > $T/etc/autobleem/ssid.cfg
fake() { python3 -u /work/screen/test/fake_wpa.py $T/ctrl wlan0 ${1:-connected} $CONF >> $OUT/fake.log 2>&1 & }
# systemctl restart dhclient.service: dhcpcd's hook starts wpa_supplicant, unless one answers
cat > $T/bin/systemctl <<C
#!/bin/bash
echo "systemctl \$*" >> $OUT/calls
[ -e $T/noservice ] && exit 1
[ -S $T/ctrl/wlan0 ] || (setsid python3 -u /work/screen/test/fake_wpa.py $T/ctrl wlan0 connected $CONF >> $OUT/fake.log 2>&1 < /dev/null &)
C
for p in wpa_supplicant dhcpcd modprobe ip ifconfig; do printf '#!/bin/sh\necho "%s $*" >> %s\n' $p $OUT/calls > $T/bin/$p; done
chmod 755 $T/bin/*; : > $OUT/calls
# system.sh: the real one for on and off; for the rest a stand-in that says what the test wants
cp /work/app/wifi-fix/system.sh $T/app/real.sh
cat > $T/app/system.sh <<C
echo "\$1" >> $OUT/calls
case \$1 in
status) echo "state: \$(cat $T/state)"; echo "Text of \$(cat $T/state)." ;;
off|on) exec sh $T/app/real.sh \$1 ;;
install) sleep 1; [ -e $T/again ] && { . $T/again; exit; }; [ -e $T/fails ] && { echo "The files could not be written. The original files are back."; exit 1; }; echo waiting > $T/state; echo "Installed. Now unplug the power cable for 10 seconds: the power button only suspends the console." ;;
undo|undo-all) sleep 1; echo undone > $T/state; [ \$1 = undo ] || printf 'ctrl_interface=/var/run/wpa_supplicant\nupdate_config=1\n' > $CONF; echo "The original AutoBleem is back. Now unplug the power cable for 10 seconds: the power button only suspends the console." ;;
report) echo "== kernel log"; echo "Report saved" ;;
esac
C
echo installed > $T/state
export AB_WIFI_TEST=1 AB_WIFI_SYSFS=$T/net AB_WIFI_CTRL=$T/ctrl AB_WIFI_CONF=$CONF AB_WIFI_RUN=$T/run AB_WIFI_SSIDCFG=$T/etc/autobleem/ssid.cfg \
	MW_ROOT=$T AB_APP_DIR=$T/app SDL_VIDEODRIVER=dummy PATH=$T/bin:$PATH
pass() { echo "ok   $S: $1"; }; bad() { echo "FAIL $S: $1"; }
ok() { if eval "$2"; then pass "$1"; else bad "$1"; fi; }
said() { grep -qF -- "$1" $OUT/abwifi.log; }
# keys: a list of buttons, "+N" waits N ms more, "@name" takes a picture; one button every 250 ms
AT=1500; KEYS=; SHOTS=
keys() { for k in "$@"; do case $k in +*) AT=$((AT + ${k#+}));; @*) SHOTS="$SHOTS,$AT:$OUT/${k#@}.bmp"; AT=$((AT + 150));; *) KEYS="$KEYS,$AT:$k"; AT=$((AT + 250));; esac; done; }
run() {
	AB_KEYS="${KEYS#,}" AB_SHOTS="${SHOTS#,}" AB_QUIT_MS=$((AT + 500)) timeout 100 setarch -R /work/out/abwifi-host /work/screen/font.ttf 2>> $OUT/abwifi.log
	RC=$?; [ $RC = 0 ] || bad "abwifi exit $RC"; AT=1500; KEYS=; SHOTS=
}
net() { awk -v s="\"$1\"" '/^network=/{b=""} {b=b $0 "\n"} /^}/{if (index(b, "ssid=" s)) printf "%s", b}' $CONF; }	# a network's part of the file
eight() { for i in 1 2 3 4 5 6 7 8; do keys "$@"; done; }
FAKE=connected
case $S in
original)	# the original AutoBleem with the TL-WN725N: only the fix can be used, and it says why
	echo original > $T/state; rm -r $T/net/wlan0/phy80211; FAKE=
	keys @1-main ok +300 @2-blocked up up ok +300 @3-fix;;
main)	# the scan, a password typed (12345678), connected and saved; the others stay as they were
	keys @1-main ok +2600 @2-list down down down down down @3-last ok +300 up @4-keyboard ok right ok right ok right ok right ok right ok right ok right ok @5-typed start +1000 @6-connecting +4500 @7-connected ok +300 @8-list back @9-main;;
details) keys down down down ok +400 @1-details ok +7000 @2-test ok back; export AB_WIFI_TESTHOST=localhost;;
deadrouter)	# joined, but nobody is there any more, and the console has the router's answer from before
	mv $T/net/wlan0 $T/net/eth0; FAKE=; python3 -u /work/screen/test/fake_wpa.py $T/ctrl eth0 connected $CONF >> $OUT/fake.log 2>&1 & sleep 0.6
	D=${ROUTER:-$(hostname -i | sed "s/[0-9]*$/250/")}; python3 /work/screen/test/router.py $D ${OLD-old} || bad "needs NET_ADMIN"; cat /proc/net/arp >> $OUT/abwifi.log
	keys down down down ok +400 @1-details ok +20000 @2-test ok back;;
saved) keys down ok +300 @1-saved ok +300 @2-options down down ok +300 @3-password ok back back;;
change) sed -i 's/abcdefgh/abcdefgX/' $CONF; keys down ok down ok down ok +300 @1-keyboard triangle down right right right right right ok @2-typed start +5000 @3-done ok back;;	# X out, h in
changewrong) keys down ok ok down ok +300 ok start +6000 @1-wrong down ok +300 @2-after;;	# one letter more: wrong
showcoded) sed -i '0,/psk=.*/s//psk=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef/' $CONF; keys down ok ok down down ok +300 @1-coded ok back back;;
forget) keys down ok ok up ok +300 @1-ask up ok +500 @2-list back;;
connect) sed -i '0,/^}/s//\tdisabled=1\n}/' $CONF; FAKE=disconnected; keys down ok @1-saved ok ok +6500 @2-connected ok back;;	# one that is not automatic: it stays so
auto) keys down ok ok down down down ok +300 @1-off back back +200 @2-main down;;
first) keys down ok down ok down down down down ok +300 @1-options back +200 @2-list back;;
hidden) keys down down ok ok +300 ok ok ok ok start down down ok +300 ok ok ok ok ok ok ok ok start @1-form down ok +5000 @2-done ok back;;	# "qqqq", password "qqqqqqqq"
restart) keys down down down down down ok +7000 @1-restarted;;
dead) FAKE=; touch $T/noservice; keys +15000 @1-dead ok +300 @2-told;;
off) keys down down down down ok +2000 @1-off ok +8000 @2-on;;
offboot) echo "blacklist 8188eu" > $T/etc/modprobe.d/wifi-fix-off.conf; FAKE=; mv $T/net/wlan0 $T/away
	printf '#!/bin/sh\necho "modprobe $*" >> %s\nmv %s/away %s/net/wlan0\n' $OUT/calls $T $T > $T/bin/modprobe
	keys @1-off ok @2-blocked down down down down ok +9000 @3-on;;	# switched on again with the Wi-Fi off
nostick) FAKE=; mv $T/net/wlan0 $T/away; keys ok +300 @1-none +4000; (until grep -qs "Plug the Wi-Fi" $OUT/abwifi.log; do sleep 0.2; done; mv $T/away $T/net/wlan0) & keys +4000 @2-plugged;;
fix) echo original > $T/state; rm -r $T/net/wlan0/phy80211; FAKE=; keys up up ok ok +300 @1-ask ok +2000 @2-done ok +300 @3-state back @4-main;;
update) echo update > $T/state; printf 'echo installed > %s/state; echo "Installed and in use: nothing to unplug."\n' $T > $T/again; keys +200 @1-main up up ok +300 @2-state ok +300 @3-ask ok +2000 @4-done ok +300 back @5-main;;
restore) keys up up ok down ok +300 @1-ask up up ok +2000 @2-done ok +300 back @3-main;;
restoreall) keys up up ok down ok +300 up ok +2500 @1-done ok +300 back down down down @2-main;;
failed) echo original > $T/state; touch $T/fails; keys up up ok ok ok +2000 @1-failed ok back;;
report) keys up up ok down down ok +1000 @1-report ok back;;
undone) echo undone > $T/state; keys +200 @1-main up up ok down down down ok +300 @2-text ok back;;
padback) export AB_SYS=$T AB_PADS_BACK_MS=300; I=$T/sys/class/input; : > $T/told
	input() { mkdir -p $I/input$1/event$2 $I/input$1/capabilities; echo "$3" > $I/input$1/capabilities/key; mkfifo $I/input$1/event$2/uevent
		( while [ -d $I ]; do echo "event$2 $(cat $I/input$1/event$2/uevent)" >> $T/told; done ) & }
	input 28 3 "7fdb000000000000 0 0 0 0"; keys +1000; ( sleep 1.2; input 29 4 "2420 10000 0 0 0 0"; input 31 6 "7fdb000000000000 0 0 0 0" ) & ;;
*) echo "FAIL $S: no such scenario"; exit 1;;
esac
[ -n "$FAKE" ] && { fake $FAKE; sleep 0.6; }
run
case $S in
original) ok "said why" 'said "Install the Wi-Fi fix first"'; ok "nothing was started" '! grep -q "systemctl\|supplicant" $OUT/calls';;
main) ok "connected" 'said "Connected to \"Willow\""'; ok "saved with its password" 'net "Willow" | grep -q "psk=\"12345678\""'; ok "the others are there and automatic" '[ $(grep -c "^network" $CONF) = 3 ] && ! grep -q disabled $CONF'; ok "AutoBleem's screen shows it" '[ "$(head -1 $T/etc/autobleem/ssid.cfg)" = "Willow" ]';;
details) ok "tested" 'grep "test: router" $OUT/abwifi.log | grep -q "names ok"';;
deadrouter) ok "its old answer does not count: the router does not answer" 'grep "test: router" $OUT/abwifi.log | grep -q "router ${WANT:-no}, names no, Internet -1"';;
saved) ok "the password shown" 'said "a password shown"'; ok "nothing changed" '! grep -q SAVE_CONFIG $OUT/fake.log';;
change) ok "connected with the new one, and saved" 'said "Connected to \"bluebird-office\"" && net bluebird-office | grep -q "psk=\"abcdefgh\""';;
changewrong) ok "the first connection is not taken for the new password's" 'grep -q "DISCONNECT -> OK" $OUT/fake.log && said "asked: Wrong password"'; ok "the saved password stays" 'net bluebird-home | grep -q "\"correct-pass\""';;
showcoded) ok "told" 'said "coded form"';;
forget) ok "gone from the file" '[ $(grep -c "^network" $CONF) = 1 ] && ! grep -q bluebird-home $CONF'; ok "and from AutoBleem's Network screen" '[ ! -e $T/etc/autobleem/ssid.cfg ]';;
connect) ok "connected" 'said "Connected to \"bluebird-home\""'; ok "still not automatic, the other as it was" 'grep -q "SET_NETWORK 0 disabled 1" $OUT/fake.log && grep -q "ENABLE_NETWORK 1 no-connect" $OUT/fake.log && ! grep -q "ENABLE_NETWORK all" $OUT/fake.log';;
auto) ok "written" 'net bluebird-home | grep -q "disabled=1"'; ok "still connected" '! grep -q "DISCONNECT\|DISABLE_NETWORK" $OUT/fake.log';;
first) ok "written, on one only" 'net bluebird-office | grep -q "priority=1" && [ $(grep -c priority $CONF) = 1 ]';;
hidden) ok "connected and saved" 'said "Connected to \"qqqq\"" && net qqqq | grep -q "psk=\"qqqqqqqq\"" && grep -q "SET_NETWORK 2 scan_ssid 1" $OUT/fake.log';;
restart) ok "stopped, and started by the service" 'grep -q TERMINATE $OUT/fake.log && grep -q "systemctl restart dhclient.service" $OUT/calls && said "The Wi-Fi was restarted"';;
dead) ok "started by hand too, then told" 'grep -q "wpa_supplicant -B.*-iwlan0 -Dnl80211,wext" $OUT/calls && said "did not start"';;
off) ok "off, then on" 'said "The Wi-Fi is off. It stays off" && said "The Wi-Fi is on"'; ok "nothing left behind" '[ "$(cat $T/sys/class/rfkill/rfkill0/soft)" = 0 ] && [ -z "$(ls $T/etc/modprobe.d)" ]';;
offboot) ok "nothing started while off" 'said "Turn the Wi-Fi on first"'; ok "on: the driver loaded, connected" 'grep -q "modprobe 8188eu" $OUT/calls && said "The Wi-Fi is on - connecting" && [ -z "$(ls $T/etc/modprobe.d)" ]';;
nostick) ok "told, then noticed" 'said "Plug the Wi-Fi stick in first" && said "A Wi-Fi stick was plugged in" && grep -q PING $OUT/fake.log';;
fix) ok "installed" 'grep -qx install $OUT/calls && said "Installed. Now unplug"';;
update) ok "asked for the new part, installed at once" 'said "asked: Add the part that keeps the Wi-Fi connected?" && grep -qx install $OUT/calls && said "Installed and in use: nothing to unplug."';;
restore) ok "the networks are kept" 'grep -qx undo $OUT/calls && [ $(grep -c "^network" $CONF) = 2 ]';;
restoreall) ok "the networks are forgotten, by the running Wi-Fi too" 'grep -qx undo-all $OUT/calls && grep -q RECONFIGURE $OUT/fake.log && ! grep -q "^network" $CONF';;
failed) ok "told" 'said "The original files are back."';;
report) ok "in the log" 'said "== kernel log" && said "The report is saved"';;
undone) ok "its text" 'said "Text of undone."';;
padback) sleep 1.5; ok "the new pad announced" '[ "$(tr "\n" "|" < $T/told)" = "event6 remove|event6 add|" ]';;
esac

grep -vE '^\[ *[0-9.]+\] (display|window)' $OUT/abwifi.log | grep -qE "correct-pass|12345678|abcdefg|qqqqqqqq" && bad "a password is in the log"
pkill -f "$T/ctrl" 2>/dev/null; rm -rf $T/sys/class/input
grep -hE "Sanitizer|runtime error" $OUT/abwifi.log
exit 0
