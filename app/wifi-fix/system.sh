#!/bin/sh
# Wi-Fi Fix: the part that changes the console. (C) Cobain Lee.
#   system.sh status | install | undo | undo-all | off | on | report
#
# install puts these things into AutoBleem's own system layer (/data/autobleem/rootfs, seen as / while it runs):
#   lib/modules/4.4.22/extra/8188eu.ko   Realtek's nl80211 driver for the RTL8188EU
#   etc/modprobe.d/wifi-fix.conf         the driver's options, and the old wext-only r8188eu on the blacklist
#   etc/wifi-fix/keep.sh                 the part in the background, which keeps the connection alive (see there)
#   etc/systemd/system/wifi-fix.service  starts it with the console, by a link in multi-user.target.wants
# The old driver is kept in $STATE and taken out of the list of drivers, not only blacklisted: a modprobe without
# blacklists (busybox) would load both for the same stick. Undo puts it back.
# The kernel, the boot partition and Sony's files are not touched. Flashing AutoBleem again removes all of it.
#
# undo-all is undo, and the Wi-Fi networks saved on the console go too. off blocks the radio at once, and a file keeps the
# driver from loading at the next start (etc/modprobe.d/wifi-fix-off.conf); on takes both back, and so does undo.
#
# The last line printed is for the screen; status says "state: <word>" before it. Exit 0 = done, anything else = nothing
# changed (or put back). MW_ROOT (the tests): a folder used in place of /.

HERE=$(cd "$(dirname "$0")" && pwd)
R=$MW_ROOT
KVER=4.4.22
MODDIR=$R/lib/modules/$KVER
KO=$MODDIR/extra/8188eu.ko
OLDKO=$MODDIR/kernel/drivers/staging/rtl8188eu/r8188eu.ko
CONF=$R/etc/modprobe.d/wifi-fix.conf
STATE=$R/etc/wifi-fix
KEEP=$STATE/keep.sh
UNIT=$R/etc/systemd/system/wifi-fix.service
WANTS=$R/etc/systemd/system/multi-user.target.wants/wifi-fix.service
LAYER=$R/data/autobleem/rootfs
OFFCONF=$R/etc/modprobe.d/wifi-fix-off.conf
WPACONF=$R/etc/wpa_supplicant.conf
SSIDCFG=$R/etc/autobleem/ssid.cfg

sum_of() { sha256sum "$1" 2>/dev/null | cut -d' ' -f1; }
want_of() { sed -n "s/^\([0-9a-f]\{64\}\)  $1\$/\1/p" "$HERE/files/SHA256SUMS"; }
kernel() { [ -n "$MW_KERNEL" ] && echo "$MW_KERNEL" || uname -r; }

# put SOURCE TARGET MODE: a copy next to the target, checked, then renamed over it - never a half-written file
put() {
	mkdir -p "$(dirname "$2")" && cp -f "$1" "$2.new" && chmod "$3" "$2.new" && sync &&
		[ "$(sum_of "$1")" = "$(sum_of "$2.new")" ] && mv -f "$2.new" "$2" && return 0
	rm -f "$2.new"
	echo "could not write $2"
	return 1
}

index_modules() {
	if [ -n "$R" ]; then depmod -a -b "$R" "$KVER"; else depmod -a "$KVER"; fi
}

installed() { [ -f "$KO" ] && [ -f "$CONF" ]; }

# is the background part there, as this version has it?
kept() { [ -L "$WANTS" ] && same_as_here "$KEEP" keep.sh && same_as_here "$UNIT" wifi-fix.service; }
same_as_here() { [ -n "$(want_of "$2")" ] && [ "$(sum_of "$1")" = "$(want_of "$2")" ]; }

# what is left of the fix, whole or not
traces() { [ -d "$STATE" ] || [ -e "$KO" ] || [ -e "$CONF" ] || [ -e "$UNIT" ] || [ -L "$WANTS" ]; }

make_writable() {
	[ -n "$R" ] && return 0
	mount -o remount,rw /data
	mount -o remount,rw /
	return 0
}

# the radio of every Wi-Fi stick: radio 1 blocks it, radio 0 lets it on again. 0 = there was one to tell
radio() {
	told=1
	for k in "$R"/sys/class/rfkill/*; do
		[ "$(cat "$k/type" 2>/dev/null)" = wlan ] && echo "$1" > "$k/soft" && told=0
	done
	return $told
}

# the first Wi-Fi interface
wlan() {
	for i in "$R"/sys/class/net/*; do
		if [ -e "$i/phy80211" ] || [ -e "$i/wireless" ]; then
			echo "${i##*/}"
			return 0
		fi
	done
	return 1
}

# puts everything back; used by undo and by an install that failed
restore() {
	bad=
	[ ! -e "$OFFCONF" ] || radio 0
	if [ -e "$UNIT" ]; then systemctl stop wifi-fix.service; fi
	rm -f "$WANTS" "$UNIT" "$UNIT.new" "$KEEP" "$KEEP.new"
	systemctl daemon-reload
	rm -f "$CONF" "$CONF.new" "$KO" "$KO.new" "$OFFCONF" "$OFFCONF.new"
	if [ -f "$STATE/r8188eu.ko.orig" ] && [ ! -f "$OLDKO" ]; then
		put "$STATE/r8188eu.ko.orig" "$OLDKO" 644 || bad=1
	fi
	index_modules || echo "depmod failed (AutoBleem runs it again at every start)"
	if [ -e "$KO" ] || [ -e "$CONF" ] || [ -e "$OFFCONF" ] || [ -e "$UNIT" ] || [ -L "$WANTS" ]; then bad=1; fi
	if [ -z "$bad" ]; then rm -rf "$STATE"; fi
	sync
	[ -z "$bad" ]
}

failed() {
	echo "ERROR: $1 - putting everything back"
	if restore; then
		echo "Not installed: $1. The original files are back."
	else
		echo "Not installed: $1. Not everything could be put back: run Undo."
	fi
	exit 1
}

refuse() {
	echo "Not installed: $1. Nothing was changed."
	exit 1
}

do_install() {
	[ "$(kernel)" = "$KVER" ] || refuse "this driver is for kernel $KVER, the console runs $(kernel)"
	for f in 8188eu.ko keep.sh wifi-fix.service; do
		[ -n "$(want_of $f)" ] && [ "$(sum_of "$HERE/files/$f")" = "$(want_of $f)" ] ||
			refuse "the file $f on the stick is damaged, copy the App again"
	done
	[ -d "$LAYER" ] && [ -d "$MODDIR" ] || refuse "AutoBleem's system layer was not found on this console"
	command -v depmod >/dev/null 2>&1 || refuse "the console has no depmod"
	free=$(df -k "$R/data" 2>/dev/null | tail -n 1 | awk '{print $(NF-2)}')
	case "$free" in
	'' | *[!0-9]*) echo "free space on /data: not known" ;;
	*) [ "$free" -ge 8192 ] || refuse "the console's storage is almost full ($free KB free)" ;;
	esac
	make_writable
	# the driver that runs now is this one: the console need not start again for it
	running=
	installed && same_as_here "$KO" 8188eu.ko && [ -d "$R/sys/module/8188eu" ] && [ ! -d "$R/sys/module/r8188eu" ] && running=1

	mkdir -p "$STATE" || refuse "the console's system files cannot be written"
	if [ -f "$OLDKO" ] && [ ! -f "$STATE/r8188eu.ko.orig" ]; then
		put "$OLDKO" "$STATE/r8188eu.ko.orig" 644 || failed "the old driver could not be kept"
	fi
	put "$HERE/files/8188eu.ko" "$KO" 644 || failed "the driver could not be copied"
	# what counts is that it is on the console's storage, not in a layer that is gone at the next start
	[ "$(sum_of "$LAYER/lib/modules/$KVER/extra/8188eu.ko")" = "$(want_of 8188eu.ko)" ] ||
		failed "the system files are kept in memory only on this console"
	index_modules || failed "the list of drivers could not be made"
	grep -q '^alias usb:v0BDAp8179.* 8188eu$' "$MODDIR/modules.alias" || failed "the new driver is not in the list of drivers"
	grep -q 'extra/8188eu.ko:' "$MODDIR/modules.dep" || failed "the new driver is not in the list of drivers"
	# last: only now the old driver goes
	put "$HERE/files/wifi-fix.conf" "$CONF" 644 || failed "the settings could not be written"
	rm -f "$OLDKO"
	index_modules || failed "the list of drivers could not be made"
	grep -q '^alias usb:v0BDAp8179.* r8188eu$' "$MODDIR/modules.alias" && failed "the old driver is still in the list of drivers"
	put "$HERE/files/keep.sh" "$KEEP" 755 && put "$HERE/files/wifi-fix.service" "$UNIT" 644 && mkdir -p "${WANTS%/*}" &&
		ln -sfn /etc/systemd/system/wifi-fix.service "$WANTS" || failed "the background part could not be written"
	sync
	systemctl daemon-reload
	systemctl restart wifi-fix.service || echo "the background part starts with the console"
	if [ -n "$running" ]; then
		echo "Installed and in use: nothing to unplug."
		return
	fi
	echo "Installed. Now unplug the power cable for 10 seconds: the power button only suspends the console."
}

# the networks saved on the console, as the kit has them: none
forget_all() {
	printf 'ctrl_interface=/var/run/wpa_supplicant\nupdate_config=1\n' > "$WPACONF.new" &&
		chmod 600 "$WPACONF.new" && mv -f "$WPACONF.new" "$WPACONF" && rm -f "$SSIDCFG" && return 0
	rm -f "$WPACONF.new"
	return 1
}

do_undo() {
	make_writable
	gone=
	if [ "$1" = all ]; then
		forget_all || { echo "The saved networks could not be deleted. Nothing else was changed."; exit 1; }
		gone=" The saved networks are gone."
	fi
	if ! traces && [ ! -e "$OFFCONF" ]; then
		sync
		echo "This is the original AutoBleem already: the Wi-Fi fix is not installed.$gone"
		exit 0
	fi
	restore || { echo "The original could not be put back completely. Unplug the power cable for 10 seconds, then try again."; exit 1; }
	echo "The original AutoBleem is back.$gone Now unplug the power cable for 10 seconds: the power button only suspends the console."
}

do_off() {
	i=$(wlan) || { echo "No Wi-Fi stick was found. Nothing was changed."; exit 1; }
	mod=$(basename "$(readlink "$R/sys/class/net/$i/device/driver/module" 2>/dev/null)" 2>/dev/null)
	[ -n "$mod" ] || mod=8188eu
	make_writable
	kept=
	mkdir -p "$(dirname "$OFFCONF")" && printf '# Wi-Fi Fix: the Wi-Fi was turned off\nblacklist %s\n' "$mod" > "$OFFCONF.new" &&
		mv -f "$OFFCONF.new" "$OFFCONF" && kept=1
	sync
	radio 1 || ip link set "$i" down 2>/dev/null || ifconfig "$i" down 2>/dev/null ||
		{ rm -f "$OFFCONF" "$OFFCONF.new"; echo "The Wi-Fi could not be turned off."; exit 1; }
	[ -n "$kept" ] && echo "The Wi-Fi is off. It stays off until you turn it on here." || echo "The Wi-Fi is off until the next start."
}

do_on() {
	mod=$(sed -n 's/^blacklist //p' "$OFFCONF" 2>/dev/null)
	make_writable
	rm -f "$OFFCONF"
	sync
	[ ! -e "$OFFCONF" ] || { echo "The Wi-Fi could not be turned on: the console's files cannot be written."; exit 1; }
	radio 0
	wlan > /dev/null || modprobe "${mod:-8188eu}"
	n=0
	while ! i=$(wlan) && [ $n -lt 8 ]; do n=$((n + 1)); sleep 1; done
	[ -n "$i" ] || { echo "The Wi-Fi is on, but no Wi-Fi stick was found. Plug it in."; exit 1; }
	radio 0
	ip link set "$i" up 2>/dev/null || ifconfig "$i" up 2>/dev/null
	echo "The Wi-Fi is on."
}

is() {
	echo "state: $1"
	echo "$2"
}

do_status() {
	if ! traces && [ -d "$R/sys/module/8188eu" ]; then
		is undone "The original AutoBleem is back, but the new driver runs until you unplug the power cable for 10 seconds."
	elif ! installed && traces; then
		is broken "Something was interrupted. Restore the original AutoBleem, then install again."
	elif ! installed; then
		is original "Original AutoBleem: the Wi-Fi fix is not installed."
	elif [ -f "$OLDKO" ]; then
		is again "AutoBleem was installed again and the old driver is back. Install the new one again."
	# first: the old one cannot be unloaded, and while it is there it keeps the stick, even with the new one loaded too
	elif [ -d "$R/sys/module/r8188eu" ]; then
		is waiting "Installed, but the old driver is still running. Unplug the power cable for 10 seconds: the power button only suspends the console."
	elif ! kept; then
		is update "Installed, without the part of this version that keeps the connection alive. Install the Wi-Fi fix again to add it."
	elif [ -d "$R/sys/module/8188eu" ]; then
		if systemctl is-active wifi-fix.service > /dev/null 2>&1; then
			is installed "Installed and in use. The connection is kept alive."
		else
			is installed "Installed and in use, but the part that keeps the connection alive does not run: unplug the power cable for 10 seconds."
		fi
	else
		is installed "Installed. No Wi-Fi stick is using it now."
	fi
}

# for the PC: how the Wi-Fi is doing. No password is written
do_report() {
	# the console has no "timeout": what takes longer than 8 s is stopped here
	out=/tmp/wifi-fix.out
	run() {
		echo "== $*"
		"$@" > "$out" 2>&1 < /dev/null &
		p=$!
		n=0
		while kill -0 $p 2>/dev/null && [ $n -lt 40 ]; do sleep 0.2 2>/dev/null || { sleep 1; n=$((n + 4)); }; n=$((n + 1)); done
		kill $p 2>/dev/null && echo "(stopped after 8 s)"
		tail -n 60 "$out"
		rm -f "$out"
	}
	date
	do_status
	run uname -a
	echo "== modules"; grep -iE "8188|cfg80211|btusb" /proc/modules
	echo "== driver options"; for f in /sys/module/8188eu/parameters/rtw_bw_mode /sys/module/8188eu/parameters/rtw_power_mgnt /sys/module/8188eu/parameters/rtw_ips_mode; do echo "$f $(cat "$f" 2>&1)"; done
	echo "== usb"; for d in /sys/bus/usb/devices/*/idVendor; do d=${d%/idVendor}; echo "${d##*/} $(cat "$d/idVendor"):$(cat "$d/idProduct") $(cat "$d/speed" 2>/dev/null) $(cat "$d/product" 2>/dev/null)"; done
	ls -d /sys/class/net/*/phy80211
	run iw dev
	run iw dev wlan0 link
	run ip addr show wlan0
	echo "== wpa_supplicant"; { ps -ef 2>/dev/null || ps; } | grep -E "wpa_supplicant|dhcpcd" | grep -v grep
	run wpa_cli -p /var/run/wpa_supplicant -i wlan0 status
	run systemctl status dhclient --no-pager
	echo "== background part"; tail -n 60 /tmp/wifi-fix-keep.txt 2>&1
	run systemctl status wifi-fix --no-pager
	run journalctl -b -u dhclient --no-pager
	echo "== kernel log"; dmesg | grep -iE "8188|RTW|cfg80211|wlan|usb [0-9]" | tail -n 150
	echo "Report saved."
}

case $1 in
install) do_install ;;
undo) do_undo ;;
undo-all) do_undo all ;;
off) do_off ;;
on) do_on ;;
status) do_status ;;
report) do_report ;;
*) echo "usage: $0 status|install|undo|undo-all|off|on|report"; exit 2 ;;
esac
