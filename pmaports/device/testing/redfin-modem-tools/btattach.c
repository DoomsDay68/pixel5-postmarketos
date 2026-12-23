// SPDX-License-Identifier: GPL-2.0-only
/* Вмикає Bluetooth WCN3990 на downstream-ядрі: живлення через /dev/btpower,
 * прошивка за протоколом drivers/bluetooth/btqca.c, далі міст tty <-> /dev/vhci.
 * Міст відповідає на IBS (0xFD/0xFC/0xFE), якого звичайний H4 у ядрі не знає. */
#include <asm/termbits.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define BT_CMD_PWR_CTRL 0xbfad
#ifndef TCGETS2	/* musl не визначає */
#define TCGETS2 _IOR('T', 0x2A, struct termios2)
#define TCSETS2 _IOW('T', 0x2B, struct termios2)
#endif
#define IBS_SLEEP 0xfe
#define IBS_WAKE 0xfd
#define IBS_ACK 0xfc
#define FWDIR "/lib/firmware/postmarketos/"
#define SEG 243
#define TIOCPMGET 0x544D	/* msm_geni_serial: не присипляти порт */

static int fd = -1, pwr = -1;

static int set_line(int speed, int flow)
{
	struct termios2 t;
	if (ioctl(fd, TCGETS2, &t)) return -1;
	memset(&t.c_cc, 0, sizeof(t.c_cc));
	t.c_iflag = t.c_oflag = t.c_lflag = 0;
	t.c_cflag = CS8 | CREAD | CLOCAL | BOTHER | (flow ? CRTSCTS : 0);
	t.c_ispeed = t.c_ospeed = speed;
	t.c_cc[VMIN] = 1;
	return ioctl(fd, TCSETS2, &t);
}

static void drain(void);

static int open_port(const char *tty)
{
	fd = open(tty, O_RDWR | O_NOCTTY);
	if (fd < 0) { perror(tty); return -1; }
	if (ioctl(fd, TIOCPMGET)) perror("TIOCPMGET");
	return 0;
}

static void rts(int on)
{
	int v = TIOCM_RTS;
	ioctl(fd, on ? TIOCMBIS : TIOCMBIC, &v);
}

/* Однобайтний імпульс живлення; RTS на цей час знято, як у hci_qca.c */
static int pulse(int speed, uint8_t b)
{
	set_line(speed, 0);
	rts(0);
	if (write(fd, &b, 1) != 1) return -1;
	drain(); usleep(10000);
	rts(1);
	return 0;
}

static void drain(void) { ioctl(fd, TCSBRK, 1); }

static int rd(uint8_t *p, int n, int ms)
{
	while (n) {
		struct pollfd f = { fd, POLLIN, 0 };
		if (poll(&f, 1, ms) <= 0) return -1;
		int r = read(fd, p, n);
		if (r <= 0) return -1;
		p += r; n -= r;
	}
	return 0;
}

/* Читає одну HCI-подію; ev[0]=код, ev[1]=довжина */
static int event(uint8_t *ev, int ms)
{
	static uint8_t skip[65536];
	uint8_t t, h[4];
	for (;;) {
		if (rd(&t, 1, ms)) return -1;
		if (t == 0x04) {
			if (rd(ev, 2, ms) || rd(ev + 2, ev[1], ms)) return -1;
			return ev[1];
		}
		if (t == IBS_WAKE) { uint8_t k = IBS_ACK; if (write(fd, &k, 1) != 1) return -1; }
		/* Після завантаження чип шле діагностику як ACL-пакети (handle 0xedc) */
		if (t == 0x02 && (rd(h, 4, ms) || rd(skip, h[2] | h[3] << 8, ms))) return -1;
	}
}

static int cmd(uint16_t op, const void *d, uint8_t n)
{
	uint8_t b[260] = { 1, op & 0xff, op >> 8, n };
	if (n) memcpy(b + 4, d, n);
	return write(fd, b, n + 4) == n + 4 ? 0 : -1;
}

static int wait_event(uint8_t code, uint8_t *ev, int ms)
{
	for (int i = 0; i < 10; i++) {
		if (event(ev, ms) < 0) return -1;
		if (ev[0] == code) return 0;
	}
	return -1;
}

/* Відповідь на vendor-команду: стара форма (подія 0xff) або Command Complete.
 * Повертає вказівник на {rtype, дані...} або NULL. */
static uint8_t *vendor_reply(uint8_t *ev, int ms)
{
	for (int i = 0; i < 10; i++) {
		if (event(ev, ms) < 0) return NULL;
		if (ev[0] == 0xff && ev[1] >= 2) return ev[2] ? NULL : ev + 3;
		if (ev[0] == 0x0e && ev[1] >= 5 && ev[4] == 0xfc) return ev[5] ? NULL : ev + 6;
	}
	return NULL;
}

static void fix_nvm(uint8_t *f, int n)
{
	int len = f[1] | f[2] << 8 | f[3] << 16;
	for (int o = 4; o + 12 <= 4 + len && o + 12 <= n; ) {
		int id = f[o] | f[o + 1] << 8, tl = f[o + 2] | f[o + 3] << 8;
		uint8_t *d = f + o + 12;
		if (o + 12 + tl > n) break;
		/* швидкість порту: байт 1, як у WCN3991 (0x11 = 3,2 Мбіт/с) */
		if (id == 17 && tl > 2) { d[0] &= ~0x80; d[1] = 0;	printf("nvm: IBS off, 115200\n"); }
		if (id == 27 && tl) { d[0] &= ~0x01; printf("nvm: deep sleep off\n"); }
		o += 12 + tl;
	}
}

static int download(const char *path)
{
	static uint8_t f[1 << 19];
	uint8_t ev[260], c[SEG + 2];
	FILE *h = fopen(path, "rb");
	if (!h) { perror(path); return -1; }
	int n = fread(f, 1, sizeof(f), h), mode = 0;
	fclose(h);
	if (n < 32) return -1;
	if (f[0] == 1) {
		mode = f[4 + 10];
	} else if (f[0] == 2) {
		fix_nvm(f, n);
	} else if (f[0] == 4) {		/* контейнер: BT (2) + FM (3) */
		for (int o = 4; o + 4 <= n; o += 4 + (f[o + 1] | f[o + 2] << 8 | f[o + 3] << 16))
			if (f[o] == 2) fix_nvm(f + o, n - o);
	}
	printf("%s: %d bytes, mode %d\n", path, n, mode);
	for (int o = 0; o < n; o += SEG) {
		int s = n - o > SEG ? SEG : n - o, last = o + s >= n;
		c[0] = 0x1e; c[1] = s; memcpy(c + 2, f + o, s);
		if (cmd(0xfc00, c, s + 2)) { perror("write"); return -1; }
		if (!last && (mode == 1 || mode == 3)) continue;
		uint8_t *r = vendor_reply(ev, 15000);
		if (!r) {
			fprintf(stderr, "no ack at %d; last event %02x %02x %02x %02x %02x %02x\n",
				o, ev[0], ev[1], ev[2], ev[3], ev[4], ev[5]);
			return -1;
		}
		if (!o || last) printf("ack at %d: %02x %02x %02x\n", o, r[0], r[1], r[2]);
	}
	return 0;
}

static int put(int f, const uint8_t *p, int n)
{
	while (n) {
		int r = write(f, p, n);
		if (r < 0 && errno == EINTR) continue;
		if (r <= 0) return -1;
		p += r; n -= r;
	}
	return 0;
}

/* Пересилає цілі H4-пакети. Ми ніколи не шлемо IBS_SLEEP, тож чип завжди слухає. */
static void proxy(void)
{
	static uint8_t b[70000];
	uint8_t mk[2] = { 0xff, 0x00 }, w = IBS_WAKE, ack = IBS_ACK, t;
	unsigned long up = 0, down = 0, wakes = 0;
	int v = open("/dev/vhci", O_RDWR);

	if (v < 0 || write(v, mk, 2) != 2) { perror("/dev/vhci"); return; }
	put(fd, &w, 1);
	printf("attached\n");
	for (;;) {
		struct pollfd f[2] = { { fd, POLLIN, 0 }, { v, POLLIN, 0 } };
		if (poll(f, 2, -1) < 0) { if (errno == EINTR) continue; break; }
		if ((f[0].revents | f[1].revents) & (POLLERR | POLLHUP | POLLNVAL)) break;
		if (f[1].revents & POLLIN) {
			int n = read(v, b, sizeof(b));
			if (n <= 0) break;
			if (b[0] >= 1 && b[0] <= 3) { if (put(fd, b, n)) break; down++; }
		}
		if (!(f[0].revents & POLLIN)) continue;
		if (read(fd, &t, 1) != 1) break;
		if (t == IBS_WAKE) {
			put(fd, &ack, 1);
			if (++wakes == 1) printf("IBS active\n");
		} else if (t == 4) {
			if (rd(b + 1, 2, 1000) || rd(b + 3, b[2], 1000)) continue;
			b[0] = 4;
			if (put(v, b, 3 + b[2])) perror("vhci event");
			up++;
		} else if (t == 2) {
			int n;
			if (rd(b + 1, 4, 1000)) continue;
			n = b[3] | b[4] << 8;
			if (rd(b + 5, n, 2000)) continue;
			b[0] = 2;
			if ((b[1] | (b[2] & 0x0f) << 8) == 0xedc) continue;	/* діагностика */
			if (put(v, b, 5 + n)) perror("vhci acl");
			up++;
		} else if (t == 3) {
			if (rd(b + 1, 3, 1000) || rd(b + 4, b[3], 1000)) continue;
			b[0] = 3; put(v, b, 4 + b[3]); up++;
		} else if (t != IBS_SLEEP && t != IBS_ACK) {
			static int bad;
			if (bad++ < 20) fprintf(stderr, "unexpected byte %02x\n", t);
		}
	}
	printf("bridge closed: up %lu down %lu wakes %lu\n", up, down, wakes);
}

static void off(int s)
{
	(void)s;
	if (pwr >= 0) ioctl(pwr, BT_CMD_PWR_CTRL, 0);
	_exit(0);
}

int main(int argc, char **argv)
{
	const char *tty = argc > 1 ? argv[1] : "/dev/ttyHS0";
	uint8_t ev[260], b, a[9] = { 0x01, 0x02, 6 };
	unsigned m[6];

	setvbuf(stdout, NULL, _IOLBF, 0);
	signal(SIGTERM, off); signal(SIGINT, off);
	pwr = open("/dev/btpower", O_RDWR);
	if (pwr < 0) { perror("btpower"); return 1; }
	ioctl(pwr, BT_CMD_PWR_CTRL, 0);
	usleep(100000);
	if (ioctl(pwr, BT_CMD_PWR_CTRL, 1) < 0) { perror("power on"); return 1; }
	usleep(100000);
	if (open_port(tty) || pulse(2400, 0xc0) || pulse(115200, 0xfc)) goto fail;
	usleep(100000);
	close(fd);
	if (open_port(tty)) goto fail;
	rts(1);
	set_line(115200, 1); ioctl(fd, TCFLSH, 2);

	b = 0x19;
	uint8_t *v;
	if (cmd(0xfc00, &b, 1) || !(v = vendor_reply(ev, 3000))) { fprintf(stderr, "no version reply\n"); goto fail; }
	/* v: 0x19, len, product[4], patch[2], rom[2], soc[4]; у старій формі без len */
	if (ev[0] == 0x0e) v++;
	int rom = v[7] | v[8] << 8, ver = (rom & 0xf00) >> 4 | (rom & 0xf);
	printf("rom 0x%04x soc 0x%02x%02x%02x%02x -> firmware %02x\n", rom, v[12], v[11], v[10], v[9], ver);
	char p[128];
	snprintf(p, sizeof(p), FWDIR "crbtfw%02x.tlv", ver);
	if (download(p)) goto fail;
	usleep(20000);
	snprintf(p, sizeof(p), FWDIR "crnv%02x.bin", ver);
	if (download(p)) goto fail;
	if (cmd(0x0c03, NULL, 0) || wait_event(0x0e, ev, 5000) || ev[5]) { fprintf(stderr, "reset failed\n"); goto fail; }

	static const uint8_t nolog[] = { 0x14, 0x00 };
	if (cmd(0xfc17, nolog, 2) || !vendor_reply(ev, 3000)) fprintf(stderr, "host log not disabled\n");

	/* Локальна адреса, похідна від MAC Wi-Fi цього телефона */
	FILE *h = fopen("/sys/class/net/wlan0/address", "r");
	if (h && fscanf(h, "%x:%x:%x:%x:%x:%x", m, m + 1, m + 2, m + 3, m + 4, m + 5) == 6) {
		m[0] |= 2; m[5] ^= 1;
		for (int i = 0; i < 6; i++) a[3 + i] = m[5 - i];
		if (cmd(0xfc0b, a, 9) || !vendor_reply(ev, 3000)) fprintf(stderr, "bdaddr not set\n");
	}
	if (h) fclose(h);
	/* Дочитуємо залишки діагностики цілими пакетами, щоб міст почав із межі пакета */
	int left = 0;
	while (left < 2000 && event(ev, 400) >= 0) left++;
	printf("drained, %d events\n", left);

	proxy();
fail:
	ioctl(pwr, BT_CMD_PWR_CTRL, 0);
	return 1;
}
