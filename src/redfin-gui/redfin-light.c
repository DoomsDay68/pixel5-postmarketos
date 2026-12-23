/*
 * redfin-light: rear ambient light sensor (ST VD6281) of the Pixel 5.
 *
 * Writes once per INTERVAL seconds to /run/redfin-light/:
 *   level  0-100, logarithmic (0 = dark, 100 = direct sun)
 *   raw    linear brightness, gain-independent, uncalibrated (not lux)
 *   json   everything, including the six channels normalised to gain 1x
 *
 * usage: redfin-light [INTERVAL]
 */
#include <fcntl.h>
#include <glob.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define DIR_OUT "/run/redfin-light"
#define DARK 50.0
#define SUN 1e7

/* gain register value -> multiplier; checked against real readings */
static const double gains[16] = { 0, 66.6, 50, 33.3, 25, 16.7, 10, 7.1, 5,
				  3.33, 2.5, 1.67, 1.25, 1, 0.83, 0.71 };
static const int data_reg[6] = { 0x06, 0x0a, 0x0e, 0x12, 0x16, 0x1a };
static char dev[256];
static volatile sig_atomic_t quit;

static void on_term(int s) { (void)s; quit = 1; }

static int put(const char *name, int v)
{
	char p[300], b[16];
	int n = snprintf(b, sizeof(b), "%d", v), fd, ok;

	snprintf(p, sizeof(p), "%s/%s", dev, name);
	fd = open(p, O_WRONLY | O_CLOEXEC);
	if (fd < 0)
		return -1;
	ok = write(fd, b, n) == n;
	close(fd);
	return ok ? 0 : -1;
}

static int wr(int reg, int v) { return put("rainbow_write_byte", reg << 8 | v); }

static int rd(int reg)
{
	char p[300], b[16] = "";
	int fd, n;

	if (put("rainbow_read_byte", reg))
		return -1;
	snprintf(p, sizeof(p), "%s/rainbow_read_byte", dev);
	fd = open(p, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -1;
	n = read(fd, b, sizeof(b) - 1);
	close(fd);
	return n > 0 ? (int)strtol(b, NULL, 16) : -1;
}

static int start(int gain)
{
	int e = 0;

	e |= wr(0x03, 0);
	e |= wr(0x1d, 0) | wr(0x1e, 0x3e);	/* 100 ms exposure */
	for (int i = 0; i < 6; i++)
		e |= wr(0x25 + i, gain);
	e |= wr(0x2d, 1) | wr(0x2e, 0x1f);	/* all six channels */
	e |= wr(0x03, 3);			/* continuous */
	return e;
}

static void out(const char *name, const char *text)
{
	char tmp[80], dst[80];
	FILE *f;

	snprintf(tmp, sizeof(tmp), DIR_OUT "/.%s", name);
	snprintf(dst, sizeof(dst), DIR_OUT "/%s", name);
	f = fopen(tmp, "w");
	if (!f)
		return;
	fputs(text, f);
	if (!fclose(f))
		rename(tmp, dst);
}

static void nap(double s)
{
	struct timespec t = { (time_t)s, (long)((s - (time_t)s) * 1e9) };

	nanosleep(&t, NULL);
}

int main(int argc, char **argv)
{
	double interval = argc > 1 ? atof(argv[1]) : 1;
	struct sigaction sa = { .sa_handler = on_term };
	int gain = 5, rc = 0;
	glob_t g;

	if (!(interval >= 0.3))
		interval = 1;
	if (glob("/sys/bus/i2c/drivers/vd6281/*/rainbow_enable", 0, NULL, &g) ||
	    !g.gl_pathc) {
		fprintf(stderr, "redfin-light: sensor not found\n");
		return 1;
	}
	snprintf(dev, sizeof(dev), "%.*s",
		 (int)(strrchr(g.gl_pathv[0], '/') - g.gl_pathv[0]), g.gl_pathv[0]);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	mkdir(DIR_OUT, 0755);
	umask(022);
	if (put("rainbow_enable", 1) || start(gain)) {
		perror("redfin-light: start");
		return 1;
	}
	nap(0.3);

	while (!quit) {
		double ch[6], level;
		int big = 0, next = gain;
		char b[320];

		for (int i = 0; i < 6; i++) {
			int h = rd(data_reg[i]), m = rd(data_reg[i] + 1),
			    l = rd(data_reg[i] + 2), v = h << 16 | m << 8 | l;

			if (h < 0 || m < 0 || l < 0) {
				fprintf(stderr, "redfin-light: read failed\n");
				rc = 1;
				goto end;
			}
			if (v > big)
				big = v;
			ch[i] = v / gains[gain];
		}
		/* stay in the linear part of the 24-bit range */
		if (big > 5000000 && gain < 15)
			next = big > 12000000 && gain < 12 ? gain + 4 : gain + 1;
		else if (big < 500000 && gain > 1)
			next = big < 50000 && gain > 4 ? gain - 4 : gain - 1;
		if (next != gain) {
			gain = next;
			if (start(gain)) {
				rc = 1;
				goto end;
			}
			nap(0.3);
			continue;
		}

		level = 100 * log10(fmax(ch[3], DARK) / DARK) / log10(SUN / DARK);
		level = fmin(100, level);
		snprintf(b, sizeof(b), "%.0f\n", level);
		out("level", b);
		snprintf(b, sizeof(b), "%.0f\n", ch[3]);
		out("raw", b);
		snprintf(b, sizeof(b),
			 "{\"level\":%.0f,\"raw\":%.0f,\"channels\":[%.0f,%.0f,%.0f,%.0f,%.0f,%.0f],\"time\":%ld}\n",
			 level, ch[3], ch[0], ch[1], ch[2], ch[3], ch[4], ch[5],
			 (long)time(NULL));
		out("json", b);
		nap(interval);
	}
end:
	wr(0x03, 0);
	put("rainbow_enable", 0);
	/* no stale readings: a missing file means "no data" */
	unlink(DIR_OUT "/level");
	unlink(DIR_OUT "/raw");
	unlink(DIR_OUT "/json");
	return rc;
}
