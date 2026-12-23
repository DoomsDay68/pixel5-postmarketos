// SPDX-License-Identifier: BSD-3-Clause
/* Надсилає WCN3990 файл калібрування плати (BDF) через QMI/QRTR.
 * Замінює потрібну для icnss частину Android cnss-daemon. */
#include <errno.h>
#include <linux/qrtr.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define WLFW_SERVICE 0x45
#define MSG_CAP 0x24
#define MSG_BDF 0x25
#define MSG_CAL_REPORT 0x26
#define SEG 6144
#define FWDIR "/lib/firmware/postmarketos/"

static uint8_t tx[SEG + 128], rx[8192];
static uint16_t txn;

static size_t tlv(uint8_t *p, uint8_t type, const void *d, uint16_t len)
{
	p[0] = type; p[1] = len & 0xff; p[2] = len >> 8;
	memcpy(p + 3, d, len);
	return len + 3;
}

/* Надсилає запит (TLV уже лежать у tx+7), повертає довжину TLV відповіді або -1 */
static int request(struct sockaddr_qrtr *sq, uint16_t msg, uint16_t len)
{
	int s = socket(AF_QIPCRTR, SOCK_DGRAM, 0), ret = -1;
	struct pollfd pfd = { .fd = s, .events = POLLIN };

	if (s < 0) { perror("socket"); return -1; }
	txn++;
	tx[0] = 0; memcpy(tx + 1, &txn, 2); memcpy(tx + 3, &msg, 2); memcpy(tx + 5, &len, 2);
	if (sendto(s, tx, len + 7, 0, (void *)sq, sizeof(*sq)) < 0) { perror("sendto"); goto out; }
	while (poll(&pfd, 1, 10000) > 0) {
		struct sockaddr_qrtr from; socklen_t sl = sizeof(from);
		ssize_t n = recvfrom(s, rx, sizeof(rx), 0, (void *)&from, &sl);
		if (n < 7 || from.sq_node != sq->sq_node || from.sq_port != sq->sq_port)
			continue;
		if (rx[0] != 2 || memcmp(rx + 1, &txn, 2) || memcmp(rx + 3, &msg, 2))
			continue;
		for (int o = 7; o + 3 <= n; ) {
			int l = rx[o + 1] | rx[o + 2] << 8;
			if (o + 3 + l > n) break;
			if (rx[o] == 2 && l >= 4) {
				uint16_t r[2]; memcpy(r, rx + o + 3, 4);
				if (r[0]) { fprintf(stderr, "msg 0x%x: result %u error %u\n", msg, r[0], r[1]); goto out; }
				ret = n - 7;
			}
			o += 3 + l;
		}
		goto out;
	}
	fprintf(stderr, "msg 0x%x: timeout\n", msg);
out:
	close(s);
	return ret;
}

static int send_bdf(struct sockaddr_qrtr *sq, const char *path)
{
	static uint8_t buf[1 << 20];
	FILE *f = fopen(path, "rb");
	if (!f) { perror(path); return -1; }
	uint32_t total = fread(buf, 1, sizeof(buf), f), seg = 0, id = 0;
	fclose(f);
	if (!total) return -1;
	for (uint32_t off = 0; off < total; off += SEG, seg++) {
		uint16_t n = total - off > SEG ? SEG : total - off;
		uint8_t one = 1, end = off + n == total, *p = tx + 7;
		p += tlv(p, 0x01, &one, 1);
		p += tlv(p, 0x10, &id, 4);
		p += tlv(p, 0x11, &total, 4);
		p += tlv(p, 0x12, &seg, 4);
		*p++ = 0x13; *p++ = (n + 2) & 0xff; *p++ = (n + 2) >> 8;
		memcpy(p, &n, 2); memcpy(p + 2, buf + off, n); p += n + 2;
		p += tlv(p, 0x14, &end, 1);
		if (request(sq, MSG_BDF, p - tx - 7) < 0) return -1;
	}
	printf("%s: %u bytes, %u segments sent\n", path, total, seg);
	return 0;
}

static void handle(uint32_t node, uint32_t port)
{
	struct sockaddr_qrtr sq = { AF_QIPCRTR, node, port };
	int variant_u = 0, n;

	printf("WLFW at %u:%u\n", node, port);
	/* Доки icnss не передасть прошивці пам'ять (MSA), вона відповідає помилкою 90 */
	for (int i = 0; (n = request(&sq, MSG_CAP, 0)) < 0; i++) {
		if (i == 40) return;
		usleep(500000);
	}
	for (int o = 7; o + 3 <= n + 7; ) {
		int l = rx[o + 1] | rx[o + 2] << 8;
		if (rx[o] >= 0x10 && rx[o] <= 0x13 && l >= 4) {
			uint32_t v[2] = { 0, 0 };
			memcpy(v, rx + o + 3, l >= 8 ? 8 : 4);
			printf("cap tlv 0x%x: 0x%x 0x%x\n", rx[o], v[0], v[1]);
			if (rx[o] == 0x10 && (v[0] == 0x4320 || v[1] == 0x4320)) variant_u = 1;
		}
		o += 3 + l;
	}
	if (send_bdf(&sq, variant_u ? FWDIR "bdwlan-u-redfin.bin" : FWDIR "bdwlan-redfin.bin")) return;
	/* Збереженого калібрування немає: порожній перелік просить нове */
	uint8_t none = 0;
	if (request(&sq, MSG_CAL_REPORT, tlv(tx + 7, 0x01, &none, 1)) >= 0)
		printf("cal report sent\n");
}

int main(void)
{
	setvbuf(stdout, NULL, _IOLBF, 0);
	int s = socket(AF_QIPCRTR, SOCK_DGRAM, 0);
	struct sockaddr_qrtr sq; socklen_t sl = sizeof(sq);
	struct qrtr_ctrl_pkt pkt = { .cmd = QRTR_TYPE_NEW_LOOKUP };

	if (s < 0 || getsockname(s, (void *)&sq, &sl)) { perror("qrtr"); return 1; }
	pkt.server.service = WLFW_SERVICE;
	sq.sq_port = QRTR_PORT_CTRL;
	if (sendto(s, &pkt, sizeof(pkt), 0, (void *)&sq, sizeof(sq)) < 0) { perror("lookup"); return 1; }
	for (;;) {
		sl = sizeof(sq);
		ssize_t n = recvfrom(s, &pkt, sizeof(pkt), 0, (void *)&sq, &sl);
		if (n < 0) { perror("recv"); return 1; }
		if (sq.sq_port != QRTR_PORT_CTRL || n < (ssize_t)sizeof(pkt) || pkt.cmd != QRTR_TYPE_NEW_SERVER)
			continue;
		if (pkt.server.service == WLFW_SERVICE)
			handle(pkt.server.node, pkt.server.port);
	}
}
