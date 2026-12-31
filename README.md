# Wi-Fi Fix

An app for [AutoBleem 2](https://github.com/autobleem2) on the PlayStation Classic. It makes the TP-Link TL-WN725N v2/v3 Wi-Fi stick
(Realtek RTL8188EU, USB ID `0bda:8179`) work with AutoBleem, and gives the console a full Wi-Fi menu for the controller.

![Main screen](docs/main.png)

| | |
|---|---|
| ![Networks around](docs/networks.png) | ![The keyboard](docs/keyboard.png) |
| ![Test of the connection](docs/connection.png) | ![Installing the driver](docs/fix.png) |

*The networks in the pictures are made up.*

## What it does

- **Installs a driver** for the TL-WN725N. AutoBleem's own driver for this chip is too old for AutoBleem's network programs, so the
  stick is found but never connects.
- **Keeps the Wi-Fi connected** in the background: a signal to the router every minute, and a new connection when the router does not
  answer any more. Some routers forget a console that sends nothing for some minutes.
- **Gives the Wi-Fi more room** next to Bluetooth controllers: outside games they rest between two reports.
- **Restores the original AutoBleem** at any time, byte for byte.
- **Wi-Fi menu**: networks around, saved and hidden ones, passwords, which network comes first, Wi-Fi on and off, and a test of the
  connection. It works with other Wi-Fi sticks AutoBleem knows too; they do not need the driver.

## Install

You need AutoBleem 2 (made with alpha 1.1) with AutoBleem's kernel on the console: Apps > ABFlashKit.

1. Download `wifi-fix-v1.1.zip` from [Releases](../../releases) and copy the folder in it into `Apps` on your AutoBleem USB stick.
2. Start Wi-Fi Fix from the Apps tab. Choose *Wi-Fi fix* > *Install the Wi-Fi fix* and wait for "Installed".
3. Unplug the power cable for 10 seconds. The power button is not enough: it only suspends the console.
4. Start the app again and connect under *Networks*.

From version 1.0: copy the new folder over the old one and choose *Install the Wi-Fi fix* once more. It works at once, there is
nothing to unplug.

To go back: *Wi-Fi fix* > *Restore the original AutoBleem*, then unplug the power cable for 10 seconds.

> [!WARNING]
> The driver and the background part are written to AutoBleem's files on the console itself, not to the USB stick. The kernel, the boot
> partition and Sony's files are not touched. Do not unplug the console while it installs. Use it at your own risk.

The [readme](app/wifi-fix/readme.txt) has the details.

## Good to know

- Only the TL-WN725N was tried. Other sticks with the RTL8188EU chip may work too.
- Bluetooth and Wi-Fi share the same air: a DualShock 4 connected over Bluetooth can still slow the Wi-Fi down.
- The report the app can save has no password in it, but it has the names of networks and the addresses of your devices. Look through
  it before you post it.

## Build

With Docker, in the image AutoBleem is built in:

```sh
docker run --rm -v "$PWD:/work" ghcr.io/autobleem2/autobleem-build:latest bash /work/screen/build.sh psc
docker run --rm -v "$PWD:/work" ghcr.io/autobleem2/autobleem-build:latest bash /work/driver/build.sh
```

The first makes the program, `app/wifi-fix/bin/abwifi`. The second makes the driver, `out/8188eu.ko`; it goes to
`app/wifi-fix/files`, with its checksum in `SHA256SUMS`. The tests are `test/run.sh`, `test/keep.sh` and
`screen/test/run_test.sh`; they say at their top what they need.

## Contributors

- [Cobain Lee](https://github.com/cobainlee-new)
- [Claude](https://github.com/claude), the AI by Anthropic

## License

(C) 2026 Cobain Lee. GNU General Public License 3.0 or later, see [LICENSE](LICENSE).

The driver `8188eu.ko` is Realtek's, under the [GNU General Public License 2](app/wifi-fix/files/8188eu-LICENSE.txt). It is
[ivanovborislav/rtl8188eu](https://github.com/ivanovborislav/rtl8188eu), revision `163badb`, with a
[small change](driver/rtl8188eu-console.patch) to its Makefile. It is the same in 1.0 and 1.1; its complete source is in
the [release 1.0](../../releases/tag/v1.0).

It uses [stb_truetype](https://github.com/nothings/stb) (public domain) and the font Red Hat Text
([SIL Open Font License 1.1](app/wifi-fix/font-OFL.txt)).

Not made or endorsed by Realtek, TP-Link, Sony or the AutoBleem team.
