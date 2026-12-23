#!/bin/sh
# Відтворює налаштування Docker на pmOS redfin (ядро r5+). Запускати на телефоні від root у цій теці.
set -e
apk add docker docker-cli-compose crun iptables-legacy
mkdir -p /etc/docker /etc/rc.conf.d /etc/modules-load.d /usr/local/lib/redfin-iptables
cp etc_docker_daemon.json /etc/docker/daemon.json
cp etc_rc.conf.d_50-redfin-docker.conf /etc/rc.conf.d/50-redfin-docker.conf
cp etc_modules-load.d_redfin-docker.conf /etc/modules-load.d/redfin-docker.conf
cp etc_conf.d_docker /etc/conf.d/docker
for v in iptables ip6tables; do for s in "" -save -restore; do
	ln -sf /usr/sbin/$v-legacy$s /usr/local/lib/redfin-iptables/$v$s
done; done
rc-update add cgroups sysinit
rc-update add docker default
rc-update -u
echo "Готово. Перезавантажте телефон."
