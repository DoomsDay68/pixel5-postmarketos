/*
 * redfin-status: panel data for waybar, one JSON line every 2 seconds.
 *   redfin-status net    active connection (route with the lowest metric) and
 *                        its current traffic in bytes per second
 *   redfin-status power  battery level; the icon tells the power source:
 *                        battery - on battery, battery with a bolt - charging,
 *                        bolt - on cable, battery idle
 */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define PSY "/sys/class/power_supply/"
#define IDLE_UA 60000

static long long num(const char *path)
{
	long long v = 0;
	FILE *f = fopen(path, "r");

	if (!f)
		return 0;
	if (fscanf(f, "%lld", &v) != 1)
		v = 0;
	fclose(f);
	return v;
}

static void active(char *dev, size_t n)
{
	char line[256], name[32];
	unsigned int dst, gw, flags, mask;
	int metric, best = 0x7fffffff;
	FILE *f = fopen("/proc/net/route", "r");

	*dev = 0;
	if (!f)
		return;
	while (fgets(line, sizeof(line), f)) {
		if (sscanf(line, "%31s %x %x %x %*d %*d %d %x", name, &dst,
			   &gw, &flags, &metric, &mask) != 6)
			continue;
		if (dst || mask || !(flags & 1) || metric >= best)
			continue;
		best = metric;
		snprintf(dev, n, "%s", name);
	}
	fclose(f);
}

static long long traffic(const char *dev, const char *dir)
{
	char p[128];

	snprintf(p, sizeof(p), "/sys/class/net/%s/statistics/%s_bytes", dev, dir);
	return num(p);
}

static const char *human(double b, char *s, size_t n)
{
	if (b < 0)
		b = 0;
	if (b < 999.5 * 1000)
		snprintf(s, n, "%.0fК", b / 1000);
	else if (b < 9.95e6)
		snprintf(s, n, "%.1fМ", b / 1e6);
	else
		snprintf(s, n, "%.0fМ", b / 1e6);
	return s;
}

static void net(void)
{
	static char last[32];
	static long long rx, tx;
	char dev[32], a[16], b[16];
	long long r, t;
	const char *icon, *cls;

	active(dev, sizeof(dev));
	if (!*dev) {
		*last = 0;
		printf("{\"text\":\"немає мережі\",\"class\":\"none\"}\n");
		return;
	}
	r = traffic(dev, "rx");
	t = traffic(dev, "tx");
	if (strcmp(dev, last)) {	/* no rate yet after switching */
		snprintf(last, sizeof(last), "%s", dev);
		rx = r;
		tx = t;
	}
	if (!strncmp(dev, "wl", 2)) {
		icon = "\uf1eb";
		cls = "wifi";
	} else {
		icon = "\uf796";
		cls = "ethernet";
	}
	printf("{\"text\":\"%s ↓%s ↑%s\",\"class\":\"%s\"}\n", icon,
	       human((r - rx) / 2.0, a, sizeof(a)),
	       human((t - tx) / 2.0, b, sizeof(b)), cls);
	rx = r;
	tx = t;
}

/* icon from the "Redfin Icons" font, see make-icons.py */
static void battery(int code, const char *color, int cap)
{
	printf("{\"text\":\"<span font_family='Redfin Icons' color='%s'>"
	       "&#x%x;</span> %d%%\"}\n", color, code, cap);
}

static void power(void)
{
	int cap = num(PSY "battery/capacity"), lvl = (cap + 12) / 25;
	long long i = num(PSY "battery/current_now");	/* > 0: charging */

	if (lvl > 4)
		lvl = 4;
	if (i > IDLE_UA)
		battery(0xe010 + lvl, "#4cd964", cap);
	else if (i < -IDLE_UA || !num(PSY "usb/present"))
		battery(0xe000 + lvl, lvl ? "#ffffff" : "#ff5a4d", cap);
	else
		battery(0xe020, "#ffd60a", cap);
}

int main(int argc, char **argv)
{
	int p = argc > 1 && !strcmp(argv[1], "power");

	for (;;) {
		if (p)
			power();
		else
			net();
		if (fflush(stdout))	/* waybar is gone */
			return 0;
		sleep(2);
	}
}
