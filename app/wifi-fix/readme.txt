================================================================================
                       Wi-Fi Fix - AutoBleem 2 App, v1.0
                              by Cobain Lee
================================================================================

The Wi-Fi settings of your AutoBleem 2 console, and the driver that makes the
TP-Link TL-WN725N v2/v3 (Realtek RTL8188EU, USB ID 0bda:8179) work with it.
Other sticks with that chip may work too; only the TL-WN725N was tried.

For AutoBleem 2.0.0-alpha1.1 on a PlayStation Classic with AutoBleem's kernel
(4.4.22). Flash that first: Apps > ABFlashKit.

FIRST TIME, WITH A TL-WN725N
----------------------------
1. Wi-Fi fix > Install the Wi-Fi fix. Wait for "Installed".
2. Unplug the power cable for 10 seconds. The power button is not enough: it
   only suspends the console, and the old driver stays in use.
3. Start this App again and connect under Networks.
Other Wi-Fi sticks that AutoBleem knows need no fix: use the menu as it is.

THE MENU
--------
Networks              The ones around. Cross connects, Square shows the options
                      of a saved one, Triangle scans again.
Saved networks        Connect or disconnect, change or show the password,
                      connect automatically or not, prefer it when several are
                      around, forget it.
Add a hidden network  Type its name, its security and its password.
Connection            Addresses, channel, speed; Cross tests the router, the
                      names (DNS) and the Internet.
Wi-Fi: On / Off       Off stays off, also after the power was cut, until you
                      turn it on here.
Restart Wi-Fi         When it is stuck.
Wi-Fi fix             Install, restore the original AutoBleem, save a report.

A network is saved only once it connected. The networks are kept where AutoBleem
keeps them, so its own Network screen sees them too. The Wi-Fi goes on after you
leave the App.

BACK TO THE ORIGINAL AUTOBLEEM
------------------------------
1. Wi-Fi fix > Restore the original AutoBleem. Keep your networks, or forget
   them too.
2. Unplug the power cable for 10 seconds.
Every file is as AutoBleem had it. "AutoBleem" on the first screen then says
"Original", and the fix can be installed again. After AutoBleem's kernel is
flashed again, look there too: it says when the fix has to be installed again.

WHAT IT INSTALLS
----------------
In AutoBleem's files on the console (/data/autobleem/rootfs):
- Realtek's driver 5.13.3 (8188eu.ko) in place of the old r8188eu. The old one
  knows only "wireless extensions"; AutoBleem's network programs need nl80211.
- The driver's settings: 20 MHz channels, no power saving.
- Only while the Wi-Fi is off: a file that keeps the driver from starting.
The kernel, the boot partition and Sony's files are not touched.

THE REPORT
----------
last-run.txt in this App's folder. It has no password, but it has the names of
networks and the addresses of your devices. Look through it before you post it.

KNOWN LIMIT
-----------
A DualShock 4 connected over Bluetooth can slow the Wi-Fi down a lot. For big
downloads switch the pad off (hold PS for about 10 seconds) or use a cable.

TO REMOVE
---------
Restore the original AutoBleem first (above), then delete Apps/wifi-fix.

LICENSE
-------
(C) 2026 Cobain Lee. Free software under the GNU General Public License 3.0 or
later, see LICENSE.txt. The source is at
https://github.com/cobainlee-new/wifi-fix
files/8188eu.ko is Realtek's driver, under the GNU General Public License 2,
see files/8188eu-LICENSE.txt. It is github.com/ivanovborislav/rtl8188eu,
revision 163badb, with a small change to its Makefile for this console. Its
complete source is next to this App's zip, on the same page, under Releases.
Text is drawn with stb_truetype by Sean Barrett (public domain). font.ttf is
Red Hat Text Medium, Copyright 2024 The Red Hat Project Authors, under the SIL
Open Font License 1.1 - see font-OFL.txt.
Not made or endorsed by Realtek, TP-Link, Sony or the AutoBleem team. It
changes files on your console: use it at your own risk.
