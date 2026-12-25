/*
 * Under-frequency load shedding relay test (simavr).
 *   tools/build_firmware.sh .../ufls_rocof_relay.ino /tmp/u.hex -DTIME_SCALE_PERCENT=10
 *   gcc -I tools/sim projects/21-ufls-rocof-relay/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * The test is the grid: it drives D2 with the zero-crossing square wave,
 * placing every edge at its exact time for a frequency that follows a
 * scripted disturbance (slow decline, a big generator trip, recovery).
 */
#include "simtest.h"

enum { ZC = 2, S1 = 4, S2 = 5, S3 = 6, S4 = 7, OF = 8, BLOCK = 9 };

/* frequency profile: piecewise linear in time */
static double seg_t0 = 0, seg_f0 = 50, seg_slope = 0, seg_fend = 50;
static int signal_on = 1;
static double now_s = 0, phase = 0;                   /* phase in cycles */
static unsigned long long steps = 0;                    /* 20 us steps since start */
static int lvl = 0;

static double freq_at(double t) {
  double f = seg_f0 + seg_slope * (t - seg_t0);
  if ((seg_slope < 0 && f < seg_fend) || (seg_slope > 0 && f > seg_fend)) f = seg_fend;
  return f;
}
static void ramp(double slope, double fend) {
  seg_f0 = freq_at(now_s); seg_t0 = now_s; seg_slope = slope; seg_fend = fend;
}

/* run the AVR for 'secs', toggling D2 at every half cycle */
static void run(double secs) {
  double end = now_s + secs;
  const double dt = 20e-6;
  while (now_s < end) {
    /* absolute targets: avr_run overshoots by a few cycles each time, and a
       relative target would let the AVR clock drift behind the signal */
    avr_cycle_count_t target = (avr_cycle_count_t)(++steps * (SIM_F_CPU * dt));
    while (sim->cycle < target) {
      int st = avr_run(sim);
      if (st == cpu_Done || st == cpu_Crashed) { printf("CPU stopped\n"); exit(2); }
    }
    now_s += dt;
    phase += freq_at(now_s) * dt;
    int want = signal_on ? (phase - floor(phase)) < 0.5 : 0;
    if (want != lvl) { lvl = want; pin_drive(ZC, lvl); }
  }
}

/* time at which a stage pin first went high, scanning in 5 ms steps */
static double run_until_pin(int pin, double max_s) {
  for (double t = 0; t < max_s; t += 0.005) { run(0.005); if (pin_read(pin)) return now_s; }
  return -1;
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s ufls_rocof_relay.elf\n", argv[0]); return 2; }
  sim_load(argv[1]);
  adc_set_mv(0, 2300);
  pin_drive(ZC, 0);
  size_t m;

  section("nominal 50 Hz");
  run(1.5);
  m = sim_uart_mark();
  run(0.5);
  double f = uart_value(m, ",f=");
  expect(fabs(f - 50.0) < 0.005, "measured %.4f Hz", f);
  expect(!pin_read(S1) && !pin_read(S2) && !pin_read(S3) && !pin_read(S4), "nothing shed");
  ramp(0, 50.2);
  seg_f0 = 50.2; seg_t0 = now_s;
  run(0.6);
  m = sim_uart_mark();
  run(0.5);
  f = uart_value(m, ",f=");
  expect(fabs(f - 50.2) < 0.005, "measured %.4f Hz at 50.2", f);
  seg_f0 = 50.0; seg_t0 = now_s;
  run(0.6);

  section("slow decline -0.2 Hz/s to 48.85 Hz");
  double t0 = now_s;
  ramp(-0.2, 48.85);
  double t1 = run_until_pin(S1, 10);
  double expect_t = 5.0 + 0.05 + 0.2;               /* cross 49.0, window lag, 200 ms */
  expect(t1 > 0 && fabs((t1 - t0) - expect_t) < 0.08, "stage 1 shed at %.3f s after the start (about %.2f)", t1 - t0, expect_t);
  run(2.0);
  expect(!pin_read(S2), "stage 2 not shed (frequency stayed above 48.7)");
  m = sim_uart_mark();
  run(0.3);
  double rocof = uart_value(m, ",rocof=");
  expect(fabs(rocof) < 0.05, "ROCOF reads %.3f Hz/s once the frequency is steady", rocof);

  section("recovery and restoration (30 s, scaled to 3 s)");
  m = sim_uart_mark();
  ramp(0.5, 50.0);
  run(2.0);                                       /* 48.85 -> 49.8 Hz takes 1.9 s */
  expect(pin_read(S1), "not restored straight away");
  run(2.5);
  expect(pin_read(S1), "still shed 2.5 s after 49.8 Hz");
  run(1.5);
  expect(!pin_read(S1), "stage 1 restored 3 s after reaching 49.8 Hz");
  expect(strstr(uart_text(m), "RESTORE,stage=1") != NULL, "RESTORE reported");

  section("big generator trip: -1.5 Hz/s");
  m = sim_uart_mark();
  t0 = now_s;
  ramp(-1.5, 48.9);
  double ta = run_until_pin(S1, 3);
  double f_at = freq_at(ta);
  expect(ta > 0 && f_at > 49.0, "stages shed early, at %.2f Hz (before 49.0)", f_at);
  expect(pin_read(S2), "stage 2 shed together with stage 1");
  run(0.05);                                      /* the SHED line follows the contact */
  expect(strstr(uart_text(m), "by=81R") != NULL, "shed by the ROCOF element");
  m = sim_uart_mark();
  run(0.3);
  rocof = uart_value(m, ",rocof=");
  run(1.0);
  ramp(1.0, 50.0);
  run(9.0);                                       /* 3 s wait, then one every 3 s */
  expect(!pin_read(S1) && !pin_read(S2), "both restored, one at a time");
  {
    const char *r2 = strstr(uart_text(m), "RESTORE,stage=2"), *r1 = strstr(uart_text(m), "RESTORE,stage=1");
    expect(r2 && r1 && r2 < r1, "stage 2 (shed last) restored first");
  }

  section("severe: down to 47.8 Hz");
  ramp(-0.8, 47.8);
  run(4.0);
  expect(pin_read(S1) && pin_read(S2) && pin_read(S3) && pin_read(S4), "all four stages shed");
  ramp(1.0, 50.0);
  run(17.0);
  expect(!pin_read(S1) && !pin_read(S2) && !pin_read(S3) && !pin_read(S4), "all restored");

  section("blocking");
  adc_set_mv(0, 1500);                              /* 150 V: a nearby fault */
  ramp(-1.0, 48.5);
  run(2.5);
  expect(pin_read(BLOCK), "blocked on under-voltage");
  expect(!pin_read(S1), "no shedding while blocked");
  ramp(1.0, 50.0);                                /* recover while still blocked */
  run(2.0);
  adc_set_mv(0, 2300);
  run(0.5);
  expect(!pin_read(S1), "nothing shed when the block lifts at 50 Hz");
  m = sim_uart_mark();
  signal_on = 0;
  run(0.5);
  expect(pin_read(BLOCK) && strstr(uart_text(m), "los=1"), "loss of signal blocks and alarms");
  expect(!pin_read(S1), "no shedding on loss of signal");
  signal_on = 1;
  run(1.0);
  expect(!pin_read(BLOCK), "unblocked when the signal returns");

  section("over-frequency alarm");
  ramp(1.0, 51.7);
  run(3.0);
  expect(pin_read(OF), "81O alarm at 51.7 Hz");
  ramp(-1.0, 50.0);
  run(2.5);
  expect(!pin_read(OF), "alarm clears");

  return sim_finish();
}
