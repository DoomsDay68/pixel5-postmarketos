#!/bin/sh
# Ранні модулі redfin та запуск USB-мережі
k() { echo "redfin: $*" > /dev/kmsg; }
k "hook start"
while read -r m; do
	modprobe "$m" 2>/tmp/mp.err || k "modprobe $m failed: $(head -c 150 /tmp/mp.err)"
done < /usr/share/redfin/modules.load
k "modules done: $(wc -l < /proc/modules)"
i=0
while [ -z "$(ls /sys/class/udc 2>/dev/null)" ] && [ $i -lt 20 ]; do sleep 1; i=$((i+1)); done
k "udc after ${i}s: $(ls /sys/class/udc 2>/dev/null | tr '\n' ' ')"
for d in 100000.qcom,gcc 15000000.apps-smmu 16e0000.ad-hoc-bus a600000.ssusb 88e3000.hsphy 88e8000.ssphy 1d84000.ufshc; do
	p=$(find /sys/devices/platform -maxdepth 3 -name "$d" | head -1)
	[ -e "$p/driver" ] && k "$d bound" || k "$d NOT bound"
done
. /init_functions.sh
rm -f /tmp/_setup_usb_network
setup_usb_network
start_unudhcpd
sleep 3
u=$(ls /sys/class/udc 2>/dev/null | head -1)
k "udc state: $(cat /sys/class/udc/$u/state 2>/dev/null) mode: $(cat /sys/devices/platform/soc/a600000.ssusb/mode 2>/dev/null)"
# у порту хаб (роль host уже узгоджено) — не заважати
if [ -n "$u" ] && [ "$(cat /sys/class/udc/$u/state)" != configured ] && [ "$(cat /sys/devices/platform/soc/a600000.ssusb/mode 2>/dev/null)" != host ]; then
	echo peripheral > /sys/devices/platform/soc/a600000.ssusb/mode && k "forced peripheral"
	sleep 3; k "udc state: $(cat /sys/class/udc/$u/state)"
fi
k "net: $(ls /sys/class/net | tr '\n' ' ')"; k "block: $(ls /sys/class/block | grep -c '^sd')"
k "hook end"
