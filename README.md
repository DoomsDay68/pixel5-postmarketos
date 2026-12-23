# postmarketOS on Google Pixel 5 (redfin) — unofficial

[Українською](README.uk.md) · [Installation](INSTALL.md)

An experimental port with the LineageOS 4.19 kernel, a light touch interface and
settings for using the phone as a small home server.

> **Unofficial.** Not affiliated with or supported by postmarketOS, Google or
> LineageOS. Much of it was written with an AI assistant (Claude). Please do not
> submit it to postmarketOS and do not report its problems there.
>
> **Installation erases the phone.** Tested on one device only. No warranty.
> Not suitable as your only phone: calls, including emergency calls, are untested.

## Status (23 December 2026)

| Feature | State | Notes |
|---|---|---|
| Boot, reboot, power off | ✅ works | about 30–35 s until SSH |
| Screen, touch | ✅ works | software rendering, no GPU acceleration |
| Interface | ✅ works | labwc, panels, on-screen keyboard, manual rotation; English and Ukrainian |
| Automatic screen-off | ✅ works | 5 minutes by default; it does not ask for a password |
| Wi-Fi | ✅ works | tested with WPA2; the driver logs a lot |
| Bluetooth | 🟡 partly | controller starts; no real device paired yet |
| USB network, SSH | ✅ works | `172.16.42.1` |
| USB-C hub | ✅ works | Ethernet, keyboard, disk, charging; USB 2.0 speed with our hub |
| ext4, NTFS, exFAT | ✅ works | mounted by hand |
| Battery level, charge limits | ✅ works | 50–75 %, runs from the cable; level may be off by ~6 % |
| Rear light sensor | ✅ works | relative 0–100, not lux |
| GPS | 🟡 partly | worked on the development system; no position yet after a clean installation, cause unknown |
| Docker | ✅ works | cgroup v1, iptables-legacy; see `docker/` |
| Speaker | ✅ works | lower speaker, mono, with the factory protection and calibration |
| Upper speaker | ❔ silent on our phone | our display was replaced; the speaker is attached to it |
| Microphone | ✅ works | main one; other microphones untested |
| First-start wizard | ✅ works | the network stays closed until it is finished |
| Calls, SMS, mobile data | ❔ untested | modem runs, no telephony software installed |
| Cameras | ❌ no | |
| Video over USB-C | ❌ no | disabled in the device tree |
| Automatic rotation | ❌ no | use the button |
| NFC, fingerprint, vibration, suspend | ❔ untested | |

## System load

Idle, interface and Docker running, no containers, Wi-Fi connected. One phone,
short measurements (15–20 s), so treat these as a guide.

| | Screen on | Screen off |
|---|---|---|
| CPU, all 8 cores | ~0.3 % | ~0.1 % |
| Battery draw | ~275 mA (≈1.1 W) | ~95 mA (≈0.4 W) |

Screen brightness was 38 %. The sound service is included; it added little. Watts are calculated from the current at about 4 V.

| Resource | In use |
|---|---|
| RAM | ~490 MB of 7.4 GB; ~6.9 GB available |
| of which programs | ~275 MB: Docker with containerd ~120, interface ~105, the rest ~50 |
| Swap | 0 |
| Storage | 1.3 GB of 105 GB |

## Commands

| Command | What it does |
|---|---|
| `sudo nmtui` | connect to Wi-Fi |
| `redfin-lang en` / `uk` | interface language |
| `redfin-lock 10` / `off` | minutes until the screen turns off |
| `redfin-volume 40` | volume; the side buttons change it by 5 % |
| `redfin-mic on` / `off` | microphone; tapping its icon does the same |
| `redfin-rec list`, `redfin-rec delete 1` | recordings made with the sound test button |
| `redfin-gps` | position |

## Known problems

- Sound needs the Bluetooth driver: the kernel registers both together.

- With one cable, charging worked only one way up. Try turning the plug over.
- A powered hub used to hang after a power cut. A service now prevents it; tested once.
- The GPS result has `"suspect": true` when satellite time is wrong (jamming or spoofing).
- `qbootctl` is shown as "crashed" by OpenRC, yet the slot is marked successful.

## Contents

| Path | What |
|---|---|
| `pmaports/device/testing/linux-google-redfin` | kernel config and patches, source pinned to a LineageOS commit |
| `…/device-google-redfin` | device description, early modules |
| `…/firmware-google-redfin` | recipe only; **no Google files are included** |
| `…/redfin-modem-tools` | modem, Wi-Fi, Bluetooth, GPS, sound, hub power |
| `…/redfin-gui`, `src/redfin-gui` | interface, first-start wizard, sound test, battery gauge, light sensor |
| `…/wvkbd-redfin` | on-screen keyboard |
| `tools/prepare.sh` | extracts firmware from your own factory image |
| `tools/pmb` | pmbootstrap 3.13 with a workaround for the current Alpine package index |

Code comments are mostly in Ukrainian.

## Licences

This repository's own code and documentation are under the [MIT licence](LICENSE).
Exceptions keep their own licence. Each package states its licence in `APKBUILD`: kernel patches GPL-2.0-only,
keyboard GPL-3.0-or-later, `redfin-modem-tools` BSD-3-Clause
(its `btattach.c` GPL-2.0-only), the rest MIT.
The headers in `src/redfin-gui/linux` come from the Linux kernel (GPL-2.0).
Firmware belongs to Google and its suppliers and must not be redistributed.
