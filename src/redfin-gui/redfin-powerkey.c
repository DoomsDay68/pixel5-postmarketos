/* Примусове вимкнення: кнопка живлення затиснута 10 с.
 * redfin-powerkey [-n]   -n: лише повідомити, не вимикати (для перевірки) */
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define HOLD_MS 10000

static long now(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return t.tv_sec * 1000L + t.tv_nsec / 1000000;
}

static int find(void)
{
	char p[32], n[64];
	for (int i = 0; i < 16; i++) {
		snprintf(p, sizeof(p), "/dev/input/event%d", i);
		int f = open(p, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (f < 0) continue;
		if (ioctl(f, EVIOCGNAME(sizeof(n)), n) > 0 && !strcmp(n, "qpnp_pon")) return f;
		close(f);
	}
	return -1;
}

static void off(void)
{
	pid_t c = fork();
	if (!c) {
		/* час для swclock, далі дані на диск */
		int f = open("/var/lib/misc/openrc-shutdowntime", O_WRONLY | O_CREAT, 0644);
		if (f >= 0) { futimens(f, NULL); close(f); }
		sync();
		_exit(0);
	}
	for (int i = 0; c > 0 && i < 30 && waitpid(c, NULL, WNOHANG) == 0; i++) usleep(100000);
	reboot(RB_POWER_OFF);
	perror("poweroff");
}

int main(int argc, char **argv)
{
	int dry = argc > 1 && !strcmp(argv[1], "-n"), f = find();
	long since = -1;
	if (f < 0) { fprintf(stderr, "power key not found\n"); return 1; }
	setvbuf(stdout, NULL, _IOLBF, 0);
	for (;;) {
		struct pollfd p = { f, POLLIN, 0 };
		long left = since < 0 ? -1 : since + HOLD_MS - now();
		int r = poll(&p, 1, since < 0 ? -1 : left > 0 ? left : 0);
		if (r > 0 && (p.revents & (POLLERR | POLLHUP))) return 1;
		if (r > 0) {
			struct input_event e;
			while (read(f, &e, sizeof(e)) == sizeof(e))
				if (e.type == EV_KEY && e.code == KEY_POWER && e.value != 2)
					since = e.value ? now() : -1;
		} else if (r == 0 && since >= 0 && now() - since >= HOLD_MS) {
			since = -1;
			printf("power key held for 10 s: power off\n");
			if (!dry) off();
		}
	}
}
