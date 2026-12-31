#!/bin/bash
# Tests of the installer on a copy of the console's layers (an empty root below, AutoBleem's files above, overlayfs).
#   docker run --rm --cap-add SYS_ADMIN --security-opt apparmor=unconfined -v <this repository>:/w:ro -v <AutoBleem's files>:/s:ro
#     <image> bash /w/test/run.sh SHELL [install|update|cycle|refuse|cuts|screen|whole ...]
# AutoBleem's files: r/ with the lib/modules, etc, usr/sbin and bin/busybox that its kernel kit puts on the console. The image
# needs python3 and dash; "whole" also runs the console's own program, so it needs qemu-arm (binfmt) and SDL2 for the console.
# The parts (all of them by default) do not need each other: run them at the same time, each in its own container.
SH=${1:-dash}; shift; PARTS=" ${*:-install update cycle refuse cuts screen whole} "; part() { [[ $PARTS == *" $1 "* ]]; }; export MW_KERNEL=4.4.22; pass=0; fail=0
ok() { if eval "$2"; then pass=$((pass+1)); echo "ok   $1"; else fail=$((fail+1)); echo "FAIL $1"; fi; }
mkdir -p /ov /tmp/bin; mount -t tmpfs -o size=400m tmpfs /ov || exit 9
cp /w/test/depmod /tmp/bin/depmod; chmod 755 /tmp/bin/depmod; export PATH=/tmp/bin:$PATH
# everything here is in memory; the real one also waits for Docker's shared folders, which can hang for ever
printf '#!/bin/sh\n' > /tmp/bin/sync; chmod 755 /tmp/bin/sync
# systemctl: what it is told is in /tmp/told, and /tmp/runs is there while the background part runs
cat > /tmp/bin/systemctl <<'C'
#!/bin/sh
echo "$*" >> /tmp/told
case "$1 $2" in "restart wifi-fix.service") [ -e /ov/m/etc/systemd/system/wifi-fix.service ] && : > /tmp/runs ;; "stop wifi-fix.service") rm -f /tmp/runs ;; "is-active wifi-fix.service") [ -e /tmp/runs ] ;; esac
C
printf '#!/bin/sh\n[ -e /tmp/ln-fails ] && exit 1\nexec /bin/ln "$@"\n' > /tmp/bin/ln; chmod 755 /tmp/bin/systemctl /tmp/bin/ln
U=/ov/data/autobleem/rootfs
fresh() {	# a console as the kit leaves it
	umount /ov/m/data /ov/m 2>/dev/null; rm -rf /ov/*; rm -f /tmp/depmod-fails /tmp/ln-fails /tmp/told /tmp/runs
	mkdir -p /ov/sony/{etc,usr/sbin,lib,data,sys/module} $U /ov/data/autobleem/workdir /ov/m
	(cd /s/r && tar c lib/modules etc usr/sbin bin/busybox) | tar x -C $U
	mount -t overlay overlay -o lowerdir=/ov/sony,upperdir=$U,workdir=/ov/data/autobleem/workdir /ov/m && mount --bind /ov/data /ov/m/data || exit 9
	depmod -a -b /ov/m 4.4.22
	A=/ov/app; rm -rf $A; cp -r /w/app/wifi-fix $A
	tree > /tmp/before
}
tree() { (cd $U && find . \( -type c -o -type d \) -printf '%y %p\n' && find . -type f -exec sha256sum {} + && find . -type l -printf '%p %l\n') | grep -v ' \./etc/modprobe.d$' | sort; }
go() { OUT=$(MW_ROOT=/ov/m $SH $A/system.sh "$@" 2>&1); RC=$?; LAST=$(echo "$OUT" | tail -n 1); }
same() { tree > /tmp/after; diff /tmp/before /tmp/after > /tmp/d || { head -5 /tmp/d; false; }; }

if part install; then
fresh; go status; ok "status on a clean console" '[[ $LAST == "Original AutoBleem"* ]] && [[ $OUT == *"state: original"* ]]'
go undo; ok "undo with nothing installed changes nothing" '[ $RC = 0 ] && same'
go install; ok "install" '[ $RC = 0 ] && [[ $LAST == Installed.* ]]'
ok "driver and settings are on the console's storage" 'cmp $A/files/8188eu.ko $U/lib/modules/4.4.22/extra/8188eu.ko && cmp $A/files/wifi-fix.conf $U/etc/modprobe.d/wifi-fix.conf'
ok "the background part is there, starts with the console and runs already" 'cmp $A/files/keep.sh $U/etc/wifi-fix/keep.sh && cmp $A/files/wifi-fix.service $U/etc/systemd/system/wifi-fix.service && [ "$(readlink $U/etc/systemd/system/multi-user.target.wants/wifi-fix.service)" = /etc/systemd/system/wifi-fix.service ] && [ "$(tr "\n" "|" < /tmp/told)" = "daemon-reload|restart wifi-fix.service|" ]'
ok "the checksums are those of the files" '(cd $A/files && sha256sum -c --quiet SHA256SUMS) && [ $(grep -c . $A/files/SHA256SUMS) = 3 ]'
ok "the Bluetooth agent is not touched" 'cmp /s/r/usr/sbin/abbtagent $U/usr/sbin/abbtagent'
ok "the TL-WN725N is in the list for the new driver" 'grep -q "^alias usb:v0BDAp8179.* 8188eu$" /ov/m/lib/modules/4.4.22/modules.alias'
ok "the old driver is out of the list, and kept" '! grep -q " r8188eu$" /ov/m/lib/modules/4.4.22/modules.alias && cmp /s/r/lib/modules/4.4.22/kernel/drivers/staging/rtl8188eu/r8188eu.ko $U/etc/wifi-fix/r8188eu.ko.orig'
ok "no other file changed" '[ "$(tree | diff /tmp/before - | grep "^[<>]" | grep -vcE "8188eu.ko|wifi-fix|r8188eu.ko|modules\.(alias|dep)$")" = 0 ]'
go status; ok "status: the old driver still running, alone or beside the new one" 'mkdir -p /ov/m/sys/module/r8188eu; go status; a=$LAST; mkdir -p /ov/m/sys/module/8188eu; go status; [[ $a == *"still running"* && $LAST == *"still running"* ]]'
rmdir /ov/m/sys/module/r8188eu; go status; ok "status: in use" '[ "$LAST" = "Installed and in use. The connection is kept alive." ] && [[ $OUT == *"state: installed"* ]]'
rm /tmp/runs; go status; ok "status: the background part does not run" '[[ $LAST == *"does not run: unplug"* && $OUT == *"state: installed"* ]]'; rmdir /ov/m/sys/module/8188eu
go install; ok "install again keeps the first original" '[ $RC = 0 ] && cmp /s/r/lib/modules/4.4.22/kernel/drivers/staging/rtl8188eu/r8188eu.ko $U/etc/wifi-fix/r8188eu.ko.orig'
O=/ov/m/lib/modules/4.4.22/kernel/drivers/staging/rtl8188eu/r8188eu.ko; cp /s/r/lib/modules/4.4.22/kernel/drivers/staging/rtl8188eu/r8188eu.ko $O; go status; a=$LAST; go install; go status; ok "AutoBleem put over it again: told, and installed again" '[[ $a == *"old driver is back"* && $LAST == "Installed. No"* ]] && [ ! -e $O ]'
rm -rf /ov/data/autobleem/rootfs/sys; go undo; ok "undo puts every byte back, the background part stopped first" '[ $RC = 0 ] && same && [ "$(tail -n 2 /tmp/told | tr "\n" "|")" = "stop wifi-fix.service|daemon-reload|" ]'

fi
# the cycle: restore, the power cable out, the original again, install, and again. Wi-Fi off and on in between
W=/ov/m/etc/wpa_supplicant.conf; net() { printf 'ctrl_interface=/var/run/wpa_supplicant\nupdate_config=1\n\nnetwork={\n\tssid="casa"\n\tpsk="segredo-1"\n}\n' > $W; printf 'casa\nsegredo-1\n' > /ov/m/etc/autobleem/ssid.cfg; }
stick() { mkdir -p /ov/m/sys/class/net/wlan0/phy80211 /ov/m/sys/class/net/wlan0/device /ov/m/sys/class/rfkill/rfkill0 /ov/m/sys/class/rfkill/rfkill1 /ov/m/sys/module/8188eu /ov/m/sys/drv; ln -sfn ../../module/8188eu /ov/m/sys/drv/module; ln -sfn ../../../drv /ov/m/sys/class/net/wlan0/device/driver
	echo wlan > /ov/m/sys/class/rfkill/rfkill0/type; echo bluetooth > /ov/m/sys/class/rfkill/rfkill1/type; echo 0 | tee /ov/m/sys/class/rfkill/rfkill0/soft > /ov/m/sys/class/rfkill/rfkill1/soft; }
nostick() { rm -rf $U/sys; umount /ov/m/data /ov/m; mount -t overlay overlay -o lowerdir=/ov/sony,upperdir=$U,workdir=/ov/data/autobleem/workdir /ov/m && mount --bind /ov/data /ov/m/data; }	# also the restart
# from 1.0, which had no background part, to this version: the driver is there and runs
if part update; then
old() { fresh; go install; rm /ov/m/etc/wifi-fix/keep.sh /ov/m/etc/systemd/system/wifi-fix.service /ov/m/etc/systemd/system/multi-user.target.wants/wifi-fix.service /tmp/runs /tmp/told; mkdir -p /ov/m/sys/module/8188eu; }
old; go status; ok "over 1.0: told" '[[ $OUT == *"state: update"* && $LAST == *"Install the Wi-Fi fix again to add it." ]]'
go install; a=$LAST; go status; ok "installed again: works at once, nothing to unplug" '[ "$a" = "Installed and in use: nothing to unplug." ] && [ -e /tmp/runs ] && [[ $OUT == *"state: installed"* ]] && cmp $A/files/keep.sh $U/etc/wifi-fix/keep.sh'
go undo; nostick; ok "restored: every byte of the original" '[ $RC = 0 ] && same'
old; go undo; nostick; ok "1.0 restored by this version: every byte of the original" '[ $RC = 0 ] && same'
old; go install; echo "# older" >> /ov/m/etc/wifi-fix/keep.sh; go status; ok "another version of the background part: told" '[[ $OUT == *"state: update"* ]]'
old; mkdir -p /ov/m/sys/module/r8188eu; go install; ok "the old driver still runs: the power cable" '[[ $LAST == "Installed. Now unplug"* ]]'
fi
if part cycle; then
fresh; bad=0
for i in 1 2 3; do
	go install; [ $RC = 0 ] || bad=1; nostick; stick; go status; [[ $OUT == *"state: installed"* ]] || bad=1
	go undo; [ $RC = 0 ] && [[ $LAST == "The original AutoBleem is back. Now unplug"* ]] || bad=1
	go status; [[ $OUT == *"state: undone"* && $LAST == *"until you unplug"* ]] || bad=1
	nostick; go status; [[ $OUT == *"state: original"* ]] || bad=1; same || bad=1
done
ok "the cycle three times: each time the original, byte by byte" '[ $bad = 0 ]'
fresh; go install; stick; go off; R=/ov/m/sys/class/rfkill
ok "off: blocked now and at the next start, the Bluetooth is not" '[ $RC = 0 ] && [[ $LAST == "The Wi-Fi is off."* ]] && [ "$(cat $R/rfkill0/soft)" = 1 ] && [ "$(cat $R/rfkill1/soft)" = 0 ] && grep -qx "blacklist 8188eu" $U/etc/modprobe.d/wifi-fix-off.conf'
go on; ok "on: as before" '[ $RC = 0 ] && [ "$(cat $R/rfkill0/soft)" = 0 ] && [ ! -e /ov/m/etc/modprobe.d/wifi-fix-off.conf ]'
go off; go undo; a=$(cat $R/rfkill0/soft); nostick; ok "restore with the Wi-Fi off: on again, every byte back" '[ $RC = 0 ] && [ "$a" = 0 ] && same'
fresh; stick; go off; go undo; nostick; ok "off without the fix, then restore: every byte back" '[ $RC = 0 ] && same'
fresh; go off; ok "off without a stick: told, nothing changed" '[ $RC = 1 ] && [[ $LAST == "No Wi-Fi stick"* ]] && same'
fresh; net; tree > /tmp/before; go install; go undo; ok "restore keeps the networks" '[ $RC = 0 ] && same && grep -q casa $W'
fresh; net; go install; go undo-all; ok "restore and forget: no network, the rest as AutoBleem has it" '[ $RC = 0 ] && [[ $LAST == *"The saved networks are gone."* ]] && ! grep -rq "casa\|segredo" $U/etc && cmp $W /s/r/etc/wpa_supplicant.conf && [ ! -e /ov/m/etc/autobleem/ssid.cfg ] && [ ! -e $U/etc/wifi-fix ]'
fresh; net; go undo-all; ok "forget on the original" '[ $RC = 0 ] && [[ $LAST == "This is the original"*"are gone." ]] && ! grep -q casa $W'

fi
if part refuse; then
fresh; MW_KERNEL=4.4.23; go install; MW_KERNEL=4.4.22; ok "another kernel: refused" '[ $RC = 1 ] && [[ $LAST == *"Nothing was changed." ]] && same'
fresh; printf x >> $A/files/8188eu.ko; go install; ok "a damaged driver on the stick: refused" '[ $RC = 1 ] && [[ $LAST == *damaged* ]] && same'
fresh; rm $A/files/SHA256SUMS; go install; ok "no checksums: refused" '[ $RC = 1 ] && same'
fresh; touch /tmp/depmod-fails; go install; rm /tmp/depmod-fails; ok "depmod fails: everything back" '[ $RC = 1 ] && [[ $LAST == *"original files are back." ]] && same'
fresh; printf x >> $A/files/keep.sh; go install; ok "a damaged background part on the stick: refused" '[ $RC = 1 ] && [[ $LAST == *"keep.sh"*damaged* ]] && same'
fresh; touch /tmp/ln-fails; go install; rm /tmp/ln-fails; ok "the background part cannot be written: everything back" '[ $RC = 1 ] && [[ $LAST == *"original files are back." ]] && same && [ ! -e /tmp/runs ]'
fresh; umount /ov/m/data; mkdir -p /ov/m/data/autobleem/rootfs; tree > /tmp/before; go install; ok "a layer in memory only: refused, everything back" '[ $RC = 1 ] && [[ $LAST == *"memory only"* ]] && same'
fresh; dd if=/dev/zero of=/ov/fill bs=1M 2>/dev/null; go install; rm -f /ov/fill; ok "storage full: refused" '[ $RC = 1 ] && [[ $LAST == *"almost full"* ]] && same'
fi
# power cut: killed at many moments; then the console must still have a driver, and undo must work
if part cuts; then
bad=0; mid=0
for ms in 0.02 0.05 0.08 0.11 0.14 0.17 0.20 0.24 0.28 0.32 0.37 0.42 0.50 0.60 0.80; do
	fresh; MW_ROOT=/ov/m setsid $SH $A/system.sh install > /dev/null 2>&1 & p=$!; sleep $ms; kill -9 -- -$(ps -o pgid= $p 2>/dev/null | tr -d ' ') 2>/dev/null || kill -9 $p 2>/dev/null; wait $p 2>/dev/null
	tree > /tmp/after; cmp -s /tmp/before /tmp/after || mid=$((mid+1))
	[ -e $U/etc/modprobe.d/wifi-fix.conf ] && ! grep -q " 8188eu$" $U/lib/modules/4.4.22/modules.alias && { bad=1; echo "  $ms: old driver off without the new one"; }
	grep -qE " r?8188eu$" $U/lib/modules/4.4.22/modules.alias || { bad=1; echo "  $ms: no driver at all in the list"; }
	[ -L $U/etc/systemd/system/multi-user.target.wants/wifi-fix.service ] && ! { cmp -s $A/files/keep.sh $U/etc/wifi-fix/keep.sh && cmp -s $A/files/wifi-fix.service $U/etc/systemd/system/wifi-fix.service; } && { bad=1; echo "  $ms: the background part starts, but is not whole"; }
	go undo; depmod -a -b /ov/m 4.4.22; same || { bad=1; echo "  $ms: undo left something"; }
done
ok "power cut at 15 moments ($mid of them with files half way)" '[ $bad = 0 ]'
fi

# the dialog there is without abwifi: a stand-in that answers from a list and writes what it was asked
appdir() { mkdir -p /ov/ab/Apps /ov/ab/Autobleem/rc; cp -r $A /ov/ab/Apps/wifi-fix; S=/ov/ab/Apps/wifi-fix; echo 'AB_APP_DIR=$(cd "$(dirname "$0")" && pwd); AB_ROOT=/ov/ab' > /ov/ab/Autobleem/rc/app_env.sh; }
if part screen; then
fresh; appdir; printf '#!/bin/sh\nexit 3\n' > $S/bin/abwifi
cat > /tmp/dialog <<'D'
#!/bin/bash
cut -f9 "$5" >> /tmp/asked; echo "-- $3" >> /tmp/asked; read -r k < /tmp/keys; sed -i 1d /tmp/keys; exit ${k:-3}
D
chmod 755 /tmp/dialog
screen() { : > /tmp/asked; printf '%s\n' "$@" > /tmp/keys; MW_DIALOG=/tmp/dialog MW_ROOT=/ov/m timeout 60 $SH $S/run.sh; RC=$?; }
screen 100 101 101; ok "screen: install, then cancel: nothing changed" '[ $RC = 0 ] && same'
screen 101; ok "screen: exit" '[ $RC = 0 ] && same'
screen 3; ok "no dialog: ends and changes nothing" '[ $RC = 0 ] && same'
screen 100 100 100 101; ok "screen: install" '[ $RC = 0 ] && grep -q "^Installed. Now" /tmp/asked && [ -e $U/lib/modules/4.4.22/extra/8188eu.ko ]'
cat /tmp/asked > /tmp/shown
screen 103 100 101; ok "screen: report" '[ $RC = 0 ] && grep -q "^Report saved" /tmp/asked && grep -q "== kernel log" $S/last-run.txt && grep -A1 "^== uname -a" $S/last-run.txt | grep -q Linux && ! grep -q "timeout" $S/last-run.txt'
screen 102 100 100 101; ok "screen: undo" '[ $RC = 0 ] && grep -q "^The original AutoBleem is back" /tmp/asked && same'
fresh; s=$(date +%s); (. /dev/stdin; run sleep 30) > /tmp/slow <<< "$(sed -n "/^\tout=/,/^\t}/p" $A/system.sh)"; ok "report: a command that hangs is stopped" 'grep -q "stopped after 8 s" /tmp/slow && [ $(($(date +%s) - s)) -lt 15 ]'
fi
# the App as it is on the stick: the console's own program (the image runs ARM ones), run.sh and system.sh, by its buttons
whole() { K=; t=1500; for k in $1; do case $k in +*) t=$((t + ${k#+}));; *) K="$K,$t:$k"; t=$((t + 250));; esac; done
	AB_WIFI_TEST=1 AB_WIFI_SYSFS=/ov/net AB_WIFI_CTRL=/ov/ctrl AB_WIFI_CONF=/ov/m/etc/wpa_supplicant.conf SDL_VIDEODRIVER=dummy AB_STEP_MS=250 AB_KEYS="${K#,}" AB_QUIT_MS=$((t + 300)) MW_DIALOG=/bin/false MW_ROOT=/ov/m timeout 150 $SH $S/run.sh; RC=$?; }
if part whole; then
fresh; appdir
whole "up up ok ok ok +4000 ok"; ok "whole: installed" '[ $RC = 0 ] && [ -e $U/lib/modules/4.4.22/extra/8188eu.ko ] && grep -q "screen: Installed. Now unplug" $S/last-run.txt'
whole "up up ok down ok up up ok +4000 ok"; ok "whole: the original restored, every byte" '[ $RC = 0 ] && same && grep -q "screen: The original AutoBleem is back" $S/last-run.txt'
fi
echo "$SH: $pass passed, $fail failed"
[ "$SH" = dash ] && part screen && { echo "=== the texts of an install"; cat /tmp/shown; }
umount /ov/m/data /ov/m 2>/dev/null; [ $fail = 0 ]
