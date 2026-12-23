/*
 * redfin-gps: position on demand from the modem location service
 * (QMI LOC, service 16, over QRTR). GNSS runs only while somebody is asking.
 *
 *   redfin-gps -d                     daemon, listens on /run/redfin-gps.sock
 *   redfin-gps [-t seconds] [-a metres]
 *       wait for a position at least that accurate; on timeout the best one
 *       seen is returned. One line of JSON; exit status 0 if there is a position.
 *
 * "suspect" is true when the satellite time differs from the system clock by
 * more than a minute: the signal is probably spoofed and so is the position.
 *
 * Any program may use the socket: send "TIMEOUT ACCURACY\n", read one line.
 * Closing the connection cancels the search. The socket belongs to the phone
 * user (uid 10000); coordinates are never logged or stored.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define SOCK "/run/redfin-gps.sock"
#define USER_ID 10000
#define AF_QRTR 42
#define CTRL_PORT 0xfffffffeu
#define SESSION 1

enum {
	LOC_REG_EVENTS = 0x21, LOC_START = 0x22, LOC_STOP = 0x23,
	LOC_POSITION = 0x24, LOC_SATELLITES = 0x25, LOC_SET_TIME = 0x38,
	LOC_SET_LOCK = 0x3a, LOC_SET_MODE = 0x4a,
};

struct sq { uint16_t family; uint32_t node, port; };
struct ctrl { uint32_t cmd, service, instance, node, port; };
struct result {
	int have, heard;
	uint64_t stamp;
	long off;		/* satellite time minus system time, s */
	double lat, lon;
	float acc, snr;
};

static volatile sig_atomic_t stop;
static int qfd = -1;
static struct sq srv;
static uint16_t txn;

static void on_sig(int s) { (void)s; stop = 1; }

static long now(void)
{
	struct timespec t;

	clock_gettime(CLOCK_BOOTTIME, &t);
	return t.tv_sec;
}

static size_t tlv(uint8_t *b, size_t o, uint8_t t, const void *v, uint16_t n)
{
	b[o] = t;
	memcpy(b + o + 1, &n, 2);
	memcpy(b + o + 3, v, n);
	return o + 3 + n;
}

static size_t tlv32(uint8_t *b, size_t o, uint8_t t, uint32_t v)
{
	return tlv(b, o, t, &v, 4);
}

static const uint8_t *find(const uint8_t *b, size_t n, uint8_t t, uint16_t want)
{
	size_t o = 7;
	uint16_t len;

	while (o + 3 <= n) {
		memcpy(&len, b + o + 1, 2);
		if (o + 3 + len > n)
			break;
		if (b[o] == t)
			return len >= want ? b + o + 3 : NULL;
		o += 3 + len;
	}
	return NULL;
}

/* fill in the QMI header in front of the TLVs and send */
static int request(uint16_t msg, uint8_t *b, size_t end)
{
	uint16_t len = end - 7;

	b[0] = 0;
	txn++;
	memcpy(b + 1, &txn, 2);
	memcpy(b + 3, &msg, 2);
	memcpy(b + 5, &len, 2);
	return sendto(qfd, b, end, 0, (void *)&srv, sizeof(srv)) < 0 ? -1 : 0;
}

/* read one message from the location service; 0 if there was none */
static ssize_t receive(uint8_t *b, size_t size, int ms)
{
	struct pollfd p = { .fd = qfd, .events = POLLIN };
	struct sq from;
	socklen_t sl = sizeof(from);
	ssize_t n;

	if (poll(&p, 1, ms) <= 0)
		return 0;
	n = recvfrom(qfd, b, size, 0, (void *)&from, &sl);
	if (n < 7 || from.port != srv.port || from.node != srv.node)
		return 0;
	return n;
}

/* send a request and wait for its response */
static int command(uint16_t msg, uint8_t *b, size_t size, size_t end)
{
	long until = now() + 3;
	uint16_t m, r;
	const uint8_t *p;

	if (request(msg, b, end))
		return -1;
	while (now() < until) {
		if (!receive(b, size, 500) || b[0] != 2)
			continue;
		memcpy(&m, b + 3, 2);
		if (m != msg)
			continue;
		p = find(b, size, 0x02, 4);
		if (!p)
			return -1;
		memcpy(&r, p, 2);
		if (r) {
			memcpy(&r, p + 2, 2);
			fprintf(stderr, "request 0x%02x refused: %u\n", msg, r);
			return -1;
		}
		return 0;
	}
	fprintf(stderr, "request 0x%02x: no answer\n", msg);
	return -1;
}

static int connect_modem(void)
{
	struct ctrl c = { .cmd = 10, .service = 16 };
	struct sq self, from;
	socklen_t sl = sizeof(self);
	struct pollfd p;
	long until = now() + 3;

	qfd = socket(AF_QRTR, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (qfd < 0)
		return -1;
	if (getsockname(qfd, (void *)&self, &sl))
		return -1;
	self.port = CTRL_PORT;
	if (sendto(qfd, &c, sizeof(c), 0, (void *)&self, sizeof(self)) < 0)
		return -1;
	p.fd = qfd;
	p.events = POLLIN;
	while (now() < until) {
		if (poll(&p, 1, 500) <= 0)
			continue;
		sl = sizeof(from);
		if (recvfrom(qfd, &c, sizeof(c), 0, (void *)&from, &sl) == sizeof(c) &&
		    from.port == CTRL_PORT && c.cmd == 4 && c.service == 16) {
			srv.family = AF_QRTR;
			srv.node = c.node;
			srv.port = c.port;
			return 0;
		}
	}
	return -1;
}

static int start_search(void)
{
	uint8_t b[8192], id = SESSION;
	uint64_t mask = 0x3, ms;		/* position, satellites */
	struct timespec ts;
	size_t o;

	if (command(LOC_REG_EVENTS, b, sizeof(b), tlv(b, 7, 0x01, &mask, 8)))
		return -1;
	/* the modem boots with GNSS locked: 1 = no lock */
	if (command(LOC_SET_LOCK, b, sizeof(b), tlv32(b, 7, 0x01, 1)))
		return -1;
	/* 4 = standalone; time and mode only help, so errors are not fatal */
	command(LOC_SET_MODE, b, sizeof(b), tlv32(b, 7, 0x01, 4));
	clock_gettime(CLOCK_REALTIME, &ts);
	if (ts.tv_sec > 1790000000) {
		ms = ts.tv_sec * 1000ull + ts.tv_nsec / 1000000;
		o = tlv(b, 7, 0x01, &ms, 8);
		command(LOC_SET_TIME, b, sizeof(b), tlv32(b, o, 0x02, 1000));
	}
	o = tlv(b, 7, 0x01, &id, 1);
	o = tlv32(b, o, 0x10, 1);		/* periodic */
	o = tlv32(b, o, 0x11, 3);		/* high accuracy */
	o = tlv32(b, o, 0x12, 1);		/* intermediate reports */
	o = tlv32(b, o, 0x13, 1000);		/* every second */
	return command(LOC_START, b, sizeof(b), o);
}

static void parse(const uint8_t *b, size_t n, struct result *r)
{
	const uint8_t *p, *q, *a;
	uint16_t msg;
	uint64_t t;
	float f;
	int i;

	memcpy(&msg, b + 3, 2);
	if (b[0] != 4)
		return;
	if (msg == LOC_SATELLITES) {
		p = find(b, n, 0x10, 1);
		if (!p || !find(b, n, 0x10, 1 + p[0] * 28))
			return;
		r->heard = 0;
		r->snr = 0;
		for (i = 0; i < p[0]; i++) {
			memcpy(&f, p + 1 + i * 28 + 24, 4);
			if (f > 0)
				r->heard++;
			if (f > r->snr)
				r->snr = f;
		}
	} else if (msg == LOC_POSITION) {
		/* only final fixes, and only once the fix time moves: not a cached one */
		p = find(b, n, 0x01, 4);
		q = find(b, n, 0x25, 8);
		if (!p || p[0] || !q)
			return;
		memcpy(&t, q, 8);
		if (!r->stamp)
			r->stamp = t;
		if (t == r->stamp)
			return;
		p = find(b, n, 0x10, 8);
		q = find(b, n, 0x11, 8);
		a = find(b, n, 0x12, 4);
		if (!p || !q || !a)
			return;
		memcpy(&f, a, 4);
		/* before a real fix the modem reports a 9999 km placeholder */
		if (!(f > 0 && f <= 1000) || (r->have && f >= r->acc))
			return;
		memcpy(&r->lat, p, 8);
		memcpy(&r->lon, q, 8);
		r->acc = f;
		r->off = (long)(t / 1000) - (long)time(NULL);
		r->have = 1;
	}
}

static void serve(int c)
{
	struct timeval tv = { .tv_sec = 5 };
	struct result r = { 0 };
	struct pollfd hup = { .fd = c, .events = POLLRDHUP };
	char line[256];
	uint8_t b[8192], id = SESSION;
	int limit = 0, want = 0, gone = 0;
	long t0 = now();
	ssize_t n;

	setsockopt(c, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
	setsockopt(c, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
	n = read(c, line, sizeof(line) - 1);
	if (n <= 0)
		return;
	line[n] = 0;
	if (sscanf(line, "%d %d", &limit, &want) != 2 || limit < 1 || limit > 1800 || want < 1) {
		dprintf(c, "{\"error\":\"bad request\"}\n");
		return;
	}
	if (connect_modem() || start_search()) {
		dprintf(c, "{\"error\":\"modem location service unavailable\"}\n");
		fprintf(stderr, "cannot start the search\n");
		goto out;
	}
	while (!stop && now() - t0 < limit && !(r.have && r.acc <= want)) {
		n = receive(b, sizeof(b), 1000);
		if (n)
			parse(b, n, &r);
		if (poll(&hup, 1, 0) > 0 && hup.revents) {
			gone = 1;
			break;
		}
	}
	command(LOC_STOP, b, sizeof(b), tlv(b, 7, 0x01, &id, 1));
	if (r.have)
		dprintf(c, "{\"time\":%ld,\"lat\":%.6f,\"lon\":%.6f,\"accuracy_m\":%.0f,"
			"\"search_s\":%ld,\"signals\":%d,\"time_offset_s\":%ld,"
			"\"suspect\":%s}\n", (long)time(NULL), r.lat, r.lon, ceilf(r.acc),
			now() - t0, r.heard, r.off, labs(r.off) > 60 ? "true" : "false");
	else if (!gone)
		dprintf(c, "{\"error\":\"no position\",\"search_s\":%ld,\"signals\":%d,"
			"\"best_dbhz\":%.0f}\n", now() - t0, r.heard, r.snr);
	fprintf(stderr, "search %ld s: %s, signals %d\n", now() - t0,
		gone ? "cancelled" : r.have ? "position found" : "no position", r.heard);
out:
	if (qfd >= 0)
		close(qfd);
	qfd = -1;
}

static int daemon_main(void)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX, .sun_path = SOCK };
	struct sigaction sa = { .sa_handler = on_sig };
	int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0), c;

	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	signal(SIGPIPE, SIG_IGN);
	unlink(SOCK);
	umask(0177);
	if (s < 0 || bind(s, (void *)&a, sizeof(a)) || chown(SOCK, USER_ID, 0) || listen(s, 8)) {
		perror(SOCK);
		return 1;
	}
	while (!stop) {
		c = accept4(s, NULL, NULL, SOCK_CLOEXEC);
		if (c < 0) {
			if (errno != EINTR)
				sleep(1);
			continue;
		}
		serve(c);
		close(c);
	}
	unlink(SOCK);
	return 0;
}

int main(int argc, char **argv)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX, .sun_path = SOCK };
	int o, s, limit = 420, want = 50, ok = 0;
	char b[512];
	ssize_t n;

	while ((o = getopt(argc, argv, "dt:a:")) != -1) {
		if (o == 'd')
			return daemon_main();
		else if (o == 't')
			limit = atoi(optarg);
		else if (o == 'a')
			want = atoi(optarg);
		else {
			fprintf(stderr, "usage: redfin-gps [-t seconds] [-a metres]\n");
			return 2;
		}
	}
	s = socket(AF_UNIX, SOCK_STREAM, 0);
	if (s < 0 || connect(s, (void *)&a, sizeof(a))) {
		perror(SOCK);
		return 1;
	}
	dprintf(s, "%d %d\n", limit, want);
	while ((n = read(s, b, sizeof(b))) > 0) {
		if (memmem(b, n, "\"lat\"", 5))
			ok = 1;
		fwrite(b, 1, n, stdout);
	}
	return !ok;
}
