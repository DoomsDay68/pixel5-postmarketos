# Installation

[Українською](INSTALL.uk.md)

**Everything on the phone will be erased.** The commands below follow what was done
on our phone. A complete installation from this repository was
repeated on the same phone on 23 December 2026. No other phone has been tried, so read
each step before running it.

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

Everything below is typed in one empty folder.

```sh
git clone https://github.com/DoomsDay68/pixel5-postmarketos
cd pixel5-postmarketos
pmbootstrap init --shallow-initial-clone     # press Enter at every question
tools/prepare.sh "$(pmbootstrap config aports)" ~/Downloads/<factory image>.zip
pmbootstrap init                             # answers are in the table
tools/pmb install --no-split                 # any temporary password
tools/pmb export
```

Answers for the second `init`; press Enter at every other question:

| Question | Answer |
|---|---|
| Vendor | `google` |
| Device codename | `redfin` |
| User interface | `none` |
| Which service manager | `openrc` (**not** the default) |
| Extra packages | `redfin-gui,redfin-modem-tools` |

The password asked by `install` is temporary: you set the real one on the phone.
The kernel is built from source, so `install` takes a while.

`tools/pmb` is pmbootstrap with a small workaround: since 23 December 2026 the Alpine
package index makes version 3.13.0 stop with `Key provides specified twice`. A newer
pmbootstrap may not need it.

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

The Google logo stays for a while, then a setup window appears on the screen. Until
you finish it, Wi-Fi, Ethernet, Bluetooth and Docker stay off.

1. Choose the language.
2. Enter a name for your user and a password, twice. This user may use `sudo`.
3. Enter a new password for `root`, twice. The default `toor` is not accepted.

Passwords need at least 8 characters and are not shown while you type. The screen then
restarts and a terminal opens. If the power fails half-way, setup simply continues or
starts again.

No touch? Use a USB keyboard, or a USB cable to the PC. The cable opens only the setup:

```sh
ssh root@172.16.42.1                   # password: toor
```

If nothing appears after two minutes, turn the USB plug over and look for the network
`172.16.42.x` on the PC. After setup, log in as your own user; `root` cannot log in
over the network with a password.

## 4. Wi-Fi

In the terminal on the phone (`>_` button), or over SSH:

```sh
sudo nmtui
```

1. Enter **your user's** password (this is for `sudo`).
2. Choose **Activate a connection** with the arrow keys and press Enter.
3. Choose your network, press Enter and type the **Wi-Fi** password.
4. A `*` next to the network means it is connected. Press Esc to leave.

The phone reconnects by itself after a restart. The same without menus:

```sh
nmcli dev wifi list                                # networks nearby
sudo nmcli --ask dev wifi connect "Network name"   # asks for the password
ip -4 addr show wlan0                              # the phone's address
sudo nmcli con delete "Network name"               # forget the network
```

Then connect from the PC with `ssh <user>@<phone address>`. A cable through a USB-C hub
is used first when both are connected.

## 5. Settings

For Docker, copy `docker/` to the phone and run `sudo sh setup.sh` in it.
`redfin-gps` prints nothing while it searches, up to 7 minutes. The first search took
about 4 minutes on a window sill; later ones about 40 seconds.

To see the first-start setup again, run `sudo redfin-setup reset` and restart.

| Setting | Where |
|---|---|
| Charge limits | `/etc/conf.d/redfin-gauge` |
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
