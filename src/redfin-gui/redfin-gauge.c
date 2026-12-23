/*
 * redfin-gauge: fuel gauge service for the Pixel 5 (Qualcomm QG).
 *
 * The qpnp-qg driver only samples voltage and current; the percentage has to
 * be computed in userspace and written back to /dev/qg. Without that the
 * battery level never changes. This service integrates the current and slowly
 * corrects the result with the voltage curve stored in the battery profile.
 *
 * It also owns the charge limits. They are applied only while the level the
 * kernel uses agrees with ours; in any doubt normal charging is restored.
 *
 * usage: redfin-gauge START STOP [MAH]
 *   START STOP  charge limits in percent; 0 100 = no limit
 *   MAH         real battery capacity; default is that of a new battery
 */
#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <linux/qg.h>
#include <linux/qg-profile.h>

#define PSY		"/sys/class/power_supply/"
#define LEVEL		"/sys/devices/platform/soc/soc:google,charger/charge_"
#define STATE_DIR	"/var/lib/redfin-gauge"
#define STATE		STATE_DIR "/soc"
#define STATUS		"/run/redfin-gauge.status"

#define R_OHM		0.170	/* measured: 0.141 at once, 0.171 after 60 s */
#define REST_UA		40000
#define REST_SEC	600
#define SYNC_ON		3
#define SYNC_OFF	6
#define QUIET_SEC	25	/* samples normally arrive every 12.8 s */
#define DATA_TIMEOUT	90
#define V_FLOOR_UV	3500000

static volatile sig_atomic_t quit;
static int batt_fd, qg_fd;
static bool charged_last;
static int real_mah;

static void on_term(int s) { (void)s; quit = 1; }

static double now_sec(void)
{
	struct timespec t;

	clock_gettime(CLOCK_BOOTTIME, &t);
	return t.tv_sec + t.tv_nsec / 1e9;
}

static bool get_int(const char *path, int *out)
{
	char buf[32], *end;
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	ssize_t n;

	if (fd < 0)
		return false;
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n <= 0)
		return false;
	buf[n] = 0;
	*out = strtol(buf, &end, 10);
	return end != buf;
}

static bool put_int(const char *path, int v)
{
	char buf[16];
	int n = snprintf(buf, sizeof(buf), "%d\n", v);
	int fd = open(path, O_WRONLY | O_CLOEXEC);
	bool ok;

	if (fd < 0)
		return false;
	ok = write(fd, buf, n) == n;
	close(fd);
	return ok;
}

static bool levels_are(int start, int stop)
{
	int a, b;

	return get_int(LEVEL "start_level", &a) &&
	       get_int(LEVEL "stop_level", &b) && a == start && b == stop;
}

/* The driver wants start < stop at every step, so widen the range first. */
static bool set_levels(int start, int stop)
{
	if (levels_are(start, stop))
		return true;
	put_int(LEVEL "start_level", 0);
	put_int(LEVEL "stop_level", stop);
	put_int(LEVEL "start_level", start);
	return levels_are(start, stop);
}

/* level (0-100) for an open-circuit voltage, from the battery profile */
static double soc_from_ocv(double uv, int temp, bool charging)
{
	struct battery_params p = {
		.ocv_uv = (int)uv, .batt_temp = temp,
		.table_index = charging ? TABLE_SOC_OCV1 : TABLE_SOC_OCV2,
	};

	return ioctl(batt_fd, BPIOCXSOC, &p) < 0 ? -1 : p.soc / 100.0;
}

static double full_mah(int temp)
{
	struct battery_params p = {
		.batt_temp = temp, .table_index = TABLE_FCC2,
	};

	if (real_mah)
		return real_mah;
	if (ioctl(batt_fd, BPIOCXFCC, &p) < 0 || p.fcc_mah < 1000)
		return 4100;
	return p.fcc_mah;
}

/* i_ua > 0 means the battery is being discharged */
static double soc_from_load(double uv, double i_ua, int temp, double *ocv)
{
	*ocv = uv + i_ua * R_OHM;
	return soc_from_ocv(*ocv, temp, charged_last);
}

static void save_soc(double soc)
{
	FILE *f = fopen(STATE ".new", "w");
	bool ok;

	if (!f)
		return;
	ok = fprintf(f, "%.2f\n", soc) > 0;
	ok = !fflush(f) && !fsync(fileno(f)) && ok;
	ok = !fclose(f) && ok;
	if (ok)
		rename(STATE ".new", STATE);
}

static double load_soc(void)
{
	double soc = -1;
	FILE *f = fopen(STATE, "r");

	if (f) {
		if (fscanf(f, "%lf", &soc) != 1 || !(soc >= 0 && soc <= 100))
			soc = -1;
		fclose(f);
	}
	return soc;
}

static void set_param(struct qg_user_data *u, int id, int v)
{
	u->param[id].data = v;
	u->param[id].valid = true;
}

static bool report(double soc, double ocv)
{
	static int last_cc = -1;
	struct qg_user_data u;
	int raw = lround(soc * 100), usb = 0;

	memset(&u, 0, sizeof(u));
	set_param(&u, QG_SOC, lround(soc));
	set_param(&u, QG_SYS_SOC, raw);
	set_param(&u, QG_OCV_UV, lround(ocv));
	set_param(&u, QG_RBAT_MOHM, lround(R_OHM * 1000));
	/* the driver refuses a rising counter while unplugged */
	get_int(PSY "usb/present", &usb);
	if (usb || last_cc < 0 || raw <= last_cc) {
		set_param(&u, QG_CC_SOC, raw);
		last_cc = raw;
	}
	return write(qg_fd, &u, sizeof(u)) == sizeof(u);
}

int main(int argc, char **argv)
{
	int start = argc >= 3 ? atoi(argv[1]) : -1;
	int stop = argc >= 3 ? atoi(argv[2]) : -1;
	double soc = -1, ocv = 0, t_data, t_save = 0, rest_since = 0;
	bool synced = false, limit;
	struct sigaction sa = { .sa_handler = on_term };

	if (start < 0 || stop > 100 || start >= stop) {
		fprintf(stderr, "usage: redfin-gauge START STOP [MAH] (0 <= START < STOP <= 100)\n");
		return 2;
	}
	real_mah = argc > 3 ? atoi(argv[3]) : 0;
	if (real_mah < 1500 || real_mah > 5000)
		real_mah = 0;
	limit = start > 0 || stop < 100;
	setvbuf(stdout, NULL, _IOLBF, 0);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	put_int("/proc/self/oom_score_adj", -1000);
	mkdir(STATE_DIR, 0755);

	/* never inherit a limit that relied on an unknown level */
	set_levels(0, 100);

	batt_fd = open("/dev/qg_battery", O_RDWR | O_CLOEXEC);
	qg_fd = open("/dev/qg", O_RDWR | O_NONBLOCK | O_CLOEXEC);
	if (batt_fd < 0 || qg_fd < 0) {
		perror("redfin-gauge: /dev/qg");
		return 1;
	}

	t_data = now_sec();
	while (!quit) {
		struct pollfd p = { .fd = qg_fd, .events = POLLIN };
		struct qg_kernel_data k;
		double uv = 0, i_ua = 0, sec = 0, est, now;
		int temp = 250, cap = -1;
		ssize_t n;

		alarm(60);	/* a hang kills us; the supervisor restarts */
		n = poll(&p, 1, 10000) > 0 ? read(qg_fd, &k, sizeof(k)) : 0;
		now = now_sec();
		if (n != sizeof(k) || !k.fifo_length) {
			int v, i;

			if (n < 0 && errno != EAGAIN && errno != EINTR)
				sleep(1);
			if (now - t_data < QUIET_SEC)
				continue;
			/*
			 * Below ~15 mA the gauge sleeps and stops sampling,
			 * which is normal while the cable feeds the phone.
			 * Read the converters directly instead.
			 */
			if (!get_int(PSY "bms/voltage_now", &v) ||
			    !get_int(PSY "bms/current_now", &i) ||
			    v < 2000000 || v > 5000000) {
				if (now - t_data > DATA_TIMEOUT) {
					fprintf(stderr, "redfin-gauge: no samples, giving up\n");
					break;
				}
				continue;
			}
			memset(&k, 0, sizeof(k));
			k.fifo_length = 1;
			k.fifo[0].v = v;
			k.fifo[0].i = i;
			k.fifo[0].count = 1;
			k.fifo[0].interval = lround((now - t_data) * 1000);
		}
		t_data = now;
		get_int(PSY "bms/temp", &temp);

		for (unsigned int j = 0; j < k.fifo_length && j < MAX_FIFO_LENGTH; j++) {
			double s = k.fifo[j].count * k.fifo[j].interval / 1000.0;

			uv += k.fifo[j].v * s;
			i_ua += (int)k.fifo[j].i * s;
			sec += s;
		}
		if (sec <= 0)
			continue;
		uv /= sec;
		i_ua /= sec;
		if (i_ua < -REST_UA)
			charged_last = true;
		else if (i_ua > REST_UA)
			charged_last = false;

		est = soc_from_load(uv, i_ua, temp, &ocv);
		if (est < 0) {
			fprintf(stderr, "redfin-gauge: battery profile unavailable\n");
			break;
		}

		if (soc < 0) {
			double old = load_soc();

			soc = old >= 0 && fabs(old - est) <= 10 ? old : est;
			printf("start: saved %.1f, voltage %.1f, using %.1f\n",
			       old, est, soc);
		} else {
			double tau, slope;

			soc -= i_ua * sec / 3600 / 1000 / full_mah(temp) * 100;

			/* trust voltage most when the battery is at rest */
			if (fabs(i_ua) > REST_UA)
				rest_since = 0;
			else if (!rest_since)
				rest_since = now;
			if (rest_since && now - rest_since > REST_SEC)
				tau = 1800;
			else if (rest_since)
				tau = 4 * 3600;
			else if (i_ua > 0)
				tau = 2 * 3600;
			else
				tau = 6 * 3600;

			/* and least where the curve is flat (% per 10 mV) */
			slope = soc_from_ocv(ocv + 5000, temp, charged_last) -
				soc_from_ocv(ocv - 5000, temp, charged_last);
			if (slope > 1.5)
				tau *= slope / 1.5;
			soc += (est - soc) * fmin(1, sec / tau);
		}
		soc = fmin(100, fmax(0, soc));

		if (!report(soc, ocv)) {
			perror("redfin-gauge: write");
			break;
		}

		/* the charger acts on the kernel's level, so check that one */
		if (!get_int(PSY "battery/capacity", &cap))
			cap = -1;
		if (cap < 0 || fabs(cap - soc) > SYNC_OFF)
			synced = false;
		else if (fabs(cap - soc) <= SYNC_ON)
			synced = true;
		if (limit && synced && uv > V_FLOOR_UV) {
			if (!set_levels(start, stop)) {
				fprintf(stderr, "redfin-gauge: cannot set limits\n");
				set_levels(0, 100);
			}
		} else {
			set_levels(0, 100);
		}

		{
			FILE *f = fopen(STATUS ".new", "w");

			if (f) {
				fprintf(f, "soc=%.2f est=%.2f kernel=%d ocv=%.0f uv=%.0f ua=%.0f temp=%d synced=%d limit=%d-%d\n",
					soc, est, cap, ocv, uv, i_ua, temp,
					synced, start, stop);
				if (!fclose(f))
					rename(STATUS ".new", STATUS);
			}
		}
		if (now - t_save > 300) {
			save_soc(soc);
			t_save = now;
		}
	}

	set_levels(0, 100);
	if (soc >= 0)
		save_soc(soc);
	return quit ? 0 : 1;
}
