/*
 * AFDD baseline test (simavr).
 *   tools/build_firmware.sh .../afdd_baseline.ino /tmp/a.hex
 *   gcc -I tools/sim projects/35-arc-fault-detection/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * Load currents on 230 V / 50 Hz, built per half cycle so each half cycle
 * can have its own random arc voltage and noise:
 *   series arc: the arc conducts only while |v| > Varc (Varc 40-90 V, new
 *   every half cycle), i = (v - Varc sign v) / R, HF envelope 400-900 mV
 *   while it burns
 *   masking loads: triac dimmer, vacuum cleaner motor (brush noise), SMPS,
 *   a drill on a dimmer
 * Trip times are measured from the first arcing half cycle to D7.
 */
#include "simtest.h"

enum { HEATER, ARC, DIMMER, MOTOR, SMPS, DRILL_DIMMER, ARC_SMPS };
static int load = HEATER;
static double irms = 10;
static long hk = -1;
static double varc, hfl, wob;
static double trip_at = -1;

static double u(double a, double b) { return a + (b - a) * rand() / (double)RAND_MAX; }
static void new_half(long k) {
  hk = k;
  varc = u(40, 90);
  hfl = u(400, 900);
  wob = u(-1, 1);
}
static double smps_pulse(double th) {               /* th in 0..pi within the half cycle */
  double a = 65 * M_PI / 180, w = 50 * M_PI / 180;
  return th > a && th < a + w ? sin(M_PI * (th - a) / w) : 0;
}
/* current (A) and HF envelope (mV) at time t */
static void sample(double t, double *i, double *hf) {
  long k = (long)floor(t * 100);
  if (k != hk) new_half(k);
  double w = 2 * M_PI * 50 * t, v = 325.27 * sin(w);
  double th = fmod(w, M_PI), sgn = v >= 0 ? 1 : -1;
  double R = 230.0 / irms;
  *hf = 50;
  switch (load) {
    case HEATER: *i = v / R; break;
    case ARC:
      *i = fabs(v) > varc ? (v - sgn * varc) / R : 0;
      if (*i != 0) *hf = 50 + hfl;
      break;
    case DIMMER: *i = th > M_PI / 2 ? v / R : 0; *hf = 120; break;
    case MOTOR: *i = irms * M_SQRT2 * (1 + 0.01 * wob) * sin(w - 32 * M_PI / 180); *hf = 50 + 0.8 * hfl; break;
    case SMPS: *i = sgn * irms * 2.9 * smps_pulse(th); *hf = 200; break;
    case DRILL_DIMMER: *i = th > M_PI / 2 ? (1 + 0.06 * wob) * v / R : 0; *hf = 50 + 0.8 * hfl; break;
    case ARC_SMPS:
      /* the arc eats part of the supply voltage, so each pulse is smaller by
         a random amount; the SMPS's EMI filter capacitor shunts most of the
         arc's HF noise before it reaches the sensor */
      *i = sgn * irms * 2.9 * (1 - 0.3 * (varc - 40) / 50) * smps_pulse(th);
      *hf = 200 + (*i != 0 ? 0.1 * hfl : 0);
      break;
  }
}
static double wave(int ch, double t) {
  double i, hf;
  sample(t, &i, &hf);
  if (ch == 0) return 2500 + 60 * i;
  if (ch == 1) return hf;
  return -1;
}
static void watch(unsigned long now) { (void)now; if (trip_at < 0 && pin_read(7)) trip_at = sim_time_s(); }
/* run `clean` for 300 ms, then switch to `l` and time the trip */
static double run_load2(int clean, int l, double ir, double secs) {
  load = clean; irms = ir;
  pin_drive(2, 0); sim_run_ms(20); pin_drive(2, 1);   /* reset */
  sim_run_ms(300);
  load = l;
  double t0 = sim_time_s();
  trip_at = -1;
  for (int k = 0; k < secs * 100 && trip_at < 0; k++) sim_run_ms(10);
  sim_run_ms(20);
  return trip_at < 0 ? -1 : trip_at - t0;
}
static double run_load(int l, double ir, double secs) { return run_load2(l, l, ir, secs); }

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s afdd_baseline.elf\n", argv[0]); return 2; }
  srand(7);
  sim_load(argv[1]);
  adc_wave(wave);
  pin_drive(2, 1);
  sim_on_ms = watch;
  sim_run_ms(500);
  double t;

  section("series arcs: trip within IEC 62606 limits");
  double cur[] = { 2.5, 5, 10, 16 }, lim[] = { 1.0, 0.5, 0.25, 0.15 };
  for (int k = 0; k < 4; k++) {
    t = run_load2(HEATER, ARC, cur[k], 2.0);
    expect(t > 0 && t <= lim[k], "%4.1f A arc: tripped after %.3f s (limit %.2f s)", cur[k], t, lim[k]);
  }

  section("loads that must not trip (2 s each)");
  const char *names[] = { "heater 10 A", "", "dimmer at 90 deg, 2 A lamp", "vacuum cleaner 6 A (brush noise)", "SMPS 1 A (TV, laptop)" };
  int ls[] = { HEATER, DIMMER, MOTOR, SMPS };
  double is[] = { 10, 2, 6, 1 };
  for (int k = 0; k < 4; k++) {
    t = run_load(ls[k], is[k], 2.0);
    expect(t < 0, "%s: no trip", names[ls[k]]);
  }

  section("known limits of this baseline");
  t = run_load2(DIMMER, DRILL_DIMMER, 3, 2.0);
  expect(t > 0, "drill on a dimmer: FALSE TRIP after %.3f s (shoulders + brush noise + varying load look like an arc)", t);
  t = run_load2(SMPS, ARC_SMPS, 1, 2.0);
  expect(t < 0, "arc in series with an SMPS: MISSED (its EMI filter shunts the arc's HF noise)");
  return sim_finish();
}
