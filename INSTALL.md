# Installation

[Українською](INSTALL.uk.md)

**Everything on the phone will be erased.** The commands below follow what was done
on our phone. A complete installation from this repository on a clean phone has
**not been repeated yet**, so read each step before running it.

## You need

- Pixel 5 (**redfin**) with an **unlocked bootloader**. Unlocking also erases it.
- LineageOS 24.0 already installed and booting. We used the 2026-11-30 build, and
  its `dtbo` in slot b. AVB verification was already disabled in both slots
  (`vbmeta` flags 3). Other starting points are untested.
- Linux PC with [pmbootstrap](https://wiki.postmarketos.org/wiki/Pmbootstrap) (3.13.0
  was used), `fastboot`, `unzip`, `debugfs` (e2fsprogs) and about 25 GB free.
- Factory image **redfin-up1a.231105.001.b2** from
  <https://developers.google.com/android/images>. It provides the firmware and is
  your way back to Android. Keep it.

## 1. Build

```sh
pmbootstrap init          # channel: edge, any device; this downloads pmaports
tools/prepare.sh "$(pmbootstrap config aports)" ~/Downloads/<factory image>.zip
pmbootstrap init          # vendor: google, device: redfin, UI: none,
                          # service manager: openrc,
                          # extra packages: redfin-gui,redfin-modem-tools
pmbootstrap install --no-split    # asks for your user password
pmbootstrap export
```

If pmbootstrap offers to update pmaports, that is fine. We used commit
`eb459c510e1d8293970cd71813dafd51f86e7bfa`. Choose a strong password: SSH is on.

## 2. Flash

Disconnect every other phone. Hold **Power + Volume Down** for the bootloader.

```sh
fastboot devices                       # note the serial number
S=<serial number>
fastboot -s $S getvar product          # must say: redfin
fastboot -s $S getvar unlocked         # must say: yes
cd /tmp/postmarketOS-export
fastboot -s $S flash userdata google-redfin.img      # erases your data
fastboot -s $S flash boot_b boot.img
fastboot -s $S flash vendor_boot_b vendor_boot.img
fastboot -s $S set_active b
fastboot -s $S reboot
```

`Invalid sparse file format at header magic` during the first flash is harmless.
Slot a is not written, but LineageOS there may not start without its data.

## 3. First start

The Google logo stays for a while, then the interface appears. By USB cable:

```sh
ssh <user>@172.16.42.1
nmtui                                  # connect to Wi-Fi
```

If nothing appears after two minutes, turn the USB plug over and look for the
network `172.16.42.x` on the PC. For Docker, copy `docker/` to the phone and run
`setup.sh` there as root.

| Setting | Where |
|---|---|
| Charge limits | `/etc/conf.d/redfin-gauge` |
| Position | `redfin-gps` |
| Light level | `/run/redfin-light/level` |

## Updating the kernel or device package later

Installing the package only updates files in `/boot`. The boot partitions must be
written too: export again and flash `boot_b` and `vendor_boot_b` as above.
Do not flash `userdata` again unless you want to erase the system.

## Back to Android

**Not tested by us.** Unpack the factory image, disconnect other phones, start the
bootloader and run Google's `flash-all.sh`. It erases the phone. Do not lock the
bootloader until Android has started normally.

## Do not

- Do not write to `modemst1`, `modemst2`, `fsg`, `fsc` or `persist`: they hold the IMEI
  and radio calibration unique to your phone. Never publish copies of them.
