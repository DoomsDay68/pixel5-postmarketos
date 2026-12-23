/*
 * redfin-normalize FILE.wav - bring a quiet S16_LE recording up to a normal
 * level, in place. The loudest 0.01 % of samples may clip, so one click does
 * not keep the whole take quiet. Gain is 0..+24 dB; prints the gain used.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define HDR 44
#define N 4800

int main(int argc, char **argv)
{
	static unsigned int hist[32769];
	static int16_t b[N];
	unsigned char h[HDR];
	unsigned long long total = 0, over = 0;
	size_t n;
	double g;
	int peak, i;
	FILE *f = argc > 1 ? fopen(argv[1], "r+b") : NULL;

	if (!f || fread(h, 1, HDR, f) != HDR || memcmp(h, "RIFF", 4) ||
	    memcmp(h + 36, "data", 4) || h[34] != 16)
		return 1;
	while ((n = fread(b, 2, N, f)) > 0) {
		total += n;
		while (n--)
			hist[b[n] < 0 ? -(int)b[n] : b[n]]++;
	}
	if (!total)
		return 1;
	for (peak = 32768; peak > 1; peak--) {
		over += hist[peak];
		if (over > total / 10000)
			break;
	}
	g = 23000.0 / peak;		/* about -3 dB */
	g = g < 1 ? 1 : g > 15.85 ? 15.85 : g;
	fseek(f, HDR, SEEK_SET);
	for (;;) {
		long pos = ftell(f);

		n = fread(b, 2, N, f);
		if (!n)
			break;
		for (i = 0; i < (int)n; i++) {
			double v = b[i] * g;

			b[i] = v > 32767 ? 32767 : v < -32768 ? -32768 : lrint(v);
		}
		fseek(f, pos, SEEK_SET);
		if (fwrite(b, 2, n, f) != n || fseek(f, 0, SEEK_CUR))
			return 1;
	}
	printf("+%.0f dB\n", 20 * log10(g));
	return fclose(f) ? 1 : 0;
}
