/*
 * redfin-status: panel data for waybar, one JSON line every 2 seconds.
 *   redfin-status net    active connection (route with the lowest metric) and
 *                        its current traffic in bytes per second
 *   redfin-status link   icon of that connection
 *   redfin-status power  battery level; the icon tells the power source:
 *                        battery - on battery, battery with a bolt - charging,
 *                        bolt - on cable, battery idle
 *   redfin-status sound  speaker volume, redfin-volume sends SIGUSR2 on a change
 *   redfin-status mic    microphone: on, off (crossed out) or recording (red)
 * Language: ~/.config/redfin/lang ("uk" or "en"), see redfin-lang.
 */
#include <alsa/asoundlib.h>
#include <dirent.h>
#include <poll.h>
#include <signal.h>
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

static int english(void)
{
	char p[256], s[8] = "";
	const char *h = getenv("HOME");
	FILE *f;

	snprintf(p, sizeof(p), "%s/.config/redfin/lang", h ? h : "");
	f = fopen(p, "r");
	if (!f)
		return 0;
	if (!fgets(s, sizeof(s), f))
		*s = 0;
	fclose(f);
	return !strncmp(s, "en", 2);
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
	const char *k = english() ? "K" : "К", *m = english() ? "M" : "М";

	if (b < 0)
		b = 0;
	if (b < 999.5 * 1000)
		snprintf(s, n, "%.0f%s", b / 1000, k);
	else if (b < 9.95e6)
		snprintf(s, n, "%.1f%s", b / 1e6, m);
	else
		snprintf(s, n, "%.0f%s", b / 1e6, m);
	return s;
}

static void link_icon(void)
{
	char dev[32];
	int wifi;

	active(dev, sizeof(dev));
	wifi = !strncmp(dev, "wl", 2);
	printf("{\"text\":\"%s\",\"class\":\"%s\"}\n",
	       !*dev ? "" : wifi ? "\uf1eb" : "\uf796",
	       !*dev ? "none" : wifi ? "wifi" : "ethernet");
}

static void net(void)
{
	static char last[32];
	static long long rx, tx;
	char dev[32], a[16], b[16];
	long long r, t;

	active(dev, sizeof(dev));
	if (!*dev) {
		*last = 0;
		printf("{\"text\":\"%s\",\"class\":\"none\"}\n",
		       english() ? "no\\nnetwork" : "немає\\nмережі");
		return;
	}
	r = traffic(dev, "rx");
	t = traffic(dev, "tx");
	if (strcmp(dev, last)) {	/* no rate yet after switching */
		snprintf(last, sizeof(last), "%s", dev);
		rx = r;
		tx = t;
	}
	printf("{\"text\":\"↑%s\\n↓%s\",\"class\":\"on\"}\n",
	       human((t - tx) / 2.0, b, sizeof(b)),
	       human((r - rx) / 2.0, a, sizeof(a)));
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

/* First value of a mixer control, -1 if there is no such control */
static long control(snd_ctl_t *ctl, const char *name)
{
	snd_ctl_elem_value_t *v;
	snd_ctl_elem_info_t *in;
	snd_ctl_elem_id_t *id;

	snd_ctl_elem_value_alloca(&v);
	snd_ctl_elem_info_alloca(&in);
	snd_ctl_elem_id_alloca(&id);
	snd_ctl_elem_id_set_interface(id, SND_CTL_ELEM_IFACE_MIXER);
	snd_ctl_elem_id_set_name(id, name);
	snd_ctl_elem_info_set_id(in, id);
	if (snd_ctl_elem_info(ctl, in) < 0)
		return -1;
	snd_ctl_elem_value_set_id(v, id);
	if (snd_ctl_elem_read(ctl, v) < 0)
		return -1;
	return snd_ctl_elem_info_get_type(in) == SND_CTL_ELEM_TYPE_BOOLEAN ?
		snd_ctl_elem_value_get_boolean(v, 0) :
		snd_ctl_elem_value_get_integer(v, 0);
}

static int recording(void)
{
	char s[16] = "";
	FILE *f = fopen("/proc/asound/card0/pcm1c/sub0/status", "r");

	if (!f)
		return 0;
	if (!fgets(s, sizeof(s), f))
		*s = 0;
	fclose(f);
	return *s && strncmp(s, "closed", 6);
}

static void wake(int sig)
{
	(void)sig;	/* only interrupts poll() */
}

static void sound(int mic)
{
	snd_ctl_t *ctl = NULL;
	snd_ctl_event_t *ev;
	struct pollfd pfd;
	long v, p;

	snd_ctl_event_alloca(&ev);
	for (;;) {
		if (!ctl && access("/dev/snd/controlC0", R_OK) == 0 &&
		    snd_ctl_open(&ctl, "hw:0", SND_CTL_NONBLOCK) == 0)
			snd_ctl_subscribe_events(ctl, 1);
		v = -1;
		if (ctl)
			v = control(ctl, mic ? "Sto1 ADC MIXL DMIC Switch" :
				    "R Digital PCM Volume");
		if (mic) {
			printf("{\"text\":\"%s\",\"class\":\"%s\"}\n",
			       v > 0 ? "\uf130" : "\uf131",
			       v <= 0 ? "off" : recording() ? "rec" : "on");
		} else if (v < 0 || control(ctl, "R Main AMP Enable Switch") <= 0) {
			printf("{\"text\":\"\uf6a9 --\",\"class\":\"off\"}\n");
		} else {
			/* same scale as redfin-volume */
			p = 100 - (817 - v) / 4;
			p = p < 0 ? 0 : p > 100 ? 100 : p;
			printf("{\"text\":\"%s %ld%%\",\"class\":\"%s\"}\n",
			       !p ? "\uf6a9" : p < 50 ? "\uf027" : "\uf028",
			       p, p ? "on" : "off");
		}
		if (fflush(stdout))
			return;
		if (!ctl || snd_ctl_poll_descriptors(ctl, &pfd, 1) != 1) {
			sleep(2);
			continue;
		}
		if (poll(&pfd, 1, mic ? 1000 : 2000) > 0) {
			while (snd_ctl_read(ctl, ev) > 0)
				;
			if (pfd.revents & (POLLERR | POLLNVAL | POLLHUP)) {
				snd_ctl_close(ctl);
				ctl = NULL;
				sleep(2);
			}
		}
	}
}

int main(int argc, char **argv)
{
	signal(SIGUSR2, SIG_IGN);
	if (argc > 1 && (!strcmp(argv[1], "sound") || !strcmp(argv[1], "mic"))) {
		struct sigaction sa = { .sa_handler = wake };

		sigaction(SIGUSR2, &sa, NULL);	/* no SA_RESTART */
		sound(argv[1][0] == 'm');
		return 0;
	}
	int p = argc > 1 && !strcmp(argv[1], "power");
	int l = argc > 1 && !strcmp(argv[1], "link");

	for (;;) {
		if (p)
			power();
		else if (l)
			link_icon();
		else
			net();
		if (fflush(stdout))	/* waybar is gone */
			return 0;
		sleep(2);
	}
}
