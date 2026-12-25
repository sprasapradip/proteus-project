/*
 * Generator AVR test (simavr), closed loop.
 *   tools/build_firmware.sh .../generator_avr.ino /tmp/g.hex
 *   gcc -I tools/sim projects/30-generator-avr/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * The plant, stepped every millisecond:
 *   field     Tdo dIf/dt = duty x 80 V / 10 ohm - If,  Tdo = 1 s
 *   EMF       E = 2x / (1 + x) x f/50 pu, x = If / 2 A (Froehlich saturation:
 *             1 pu at the no-load field current, 1.6 pu at ceiling)
 *   terminal  V = E |Zl| / |Zl + j Xd|, Xd = 0.5 pu, load S pu at 0.8 pf
 * The chopper duty is read from OCR2B. The PT voltage (sine at f) goes to
 * A0 and the field current (0.5 V/A) to A1.
 */
#include "simtest.h"

enum { RUN = 4, BRK = 7, LIM = 8, RESET = 2 };
#define OCR2B_ADDR 0xB4

static double If = 0, V = 0, E = 0, f = 50, S = 0, th = 0, now_s = 0;
static int sense_lost = 0, stuck_on = 0;
static unsigned long long steps = 0;
static double v_min, v_max;

static double wave(int ch, double t) {
  if (ch == 0) {
    if (sense_lost) return 2500;
    double ph = th + f * (t - now_s);
    return 2500 + V * 1000 * M_SQRT2 * sin(2 * M_PI * ph);
  }
  if (ch == 1) return If * 500;
  return -1;
}

static void run(double secs) {
  const double dt = 1e-3;
  double end = now_s + secs - 1e-9;
  while (now_s < end) {
    avr_cycle_count_t target = (avr_cycle_count_t)(++steps * (SIM_F_CPU * dt));
    while (sim->cycle < target) {
      int st = avr_run(sim);
      if (st == cpu_Done || st == cpu_Crashed) { printf("CPU stopped\n"); exit(2); }
    }
    double duty = sim->data[OCR2B_ADDR] / 255.0;
    if (stuck_on) duty = 1;
    if (pin_read(BRK)) duty = 0;                  /* field breaker open */
    If += (duty * 8.0 - If) * dt / 1.0;
    double x = If / 2.0;
    E = 2 * x / (1 + x) * f / 50;
    if (S > 0) {
      double zr = 0.8 / S, zi = 0.6 / S;
      V = E * hypot(zr, zi) / hypot(zr, zi + 0.5);
    } else V = E;
    th += f * dt;
    now_s += dt;
    if (V < v_min) v_min = V;
    if (V > v_max) v_max = V;
  }
}
static void watch(void) { v_min = 1e9; v_max = -1e9; }
static double settle_time(double tol, double target, double max_s) {
  double t0 = now_s, last_out = now_s;
  while (now_s - t0 < max_s) { run(0.01); if (fabs(V - target) > tol) last_out = now_s; }
  return last_out - t0;
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s generator_avr.elf\n", argv[0]); return 2; }
  sim_load(argv[1]);
  adc_wave(wave);
  pin_drive(RUN, 0);
  pin_drive(RESET, 1);
  size_t m = sim_uart_mark();
  double t;

  section("start-up");
  run(0.6);
  {
    const char *o = strstr(uart_text(m), "offset ");
    int off = o ? atoi(o + 7) : -1;
    expect(off >= 511 && off <= 513, "voltage channel offset measured at standstill: %d (2.5 V)", off);
  }
  watch();
  pin_drive(RUN, 1);
  run(8.0);
  expect(fabs(V - 1.0) < 0.005, "no load: V = %.4f pu", V);
  expect(v_max < 1.05, "soft start overshoot: peak %.3f pu", v_max);
  expect(fabs(If - 2.0) < 0.05, "field current %.2f A (2.0 at no load)", If);

  section("full load applied (1 pu at 0.8 pf)");
  watch();
  S = 1.0;
  t = settle_time(0.02, 1.0, 4.0);
  expect(v_min > 0.70, "dip to %.3f pu (0.735 before the field moves)", v_min);
  expect(t < 1.5, "back within 2 %% after %.2f s", t);
  run(2.0);
  expect(fabs(V - 1.0) < 0.005, "full load: V = %.4f pu, If = %.2f A", V, If);

  section("full load rejected");
  watch();
  m = sim_uart_mark();
  S = 0;
  t = settle_time(0.02, 1.0, 5.0);
  expect(v_max < 1.40, "rise to %.3f pu: a one-quadrant chopper can only let the field decay (Tdo)", v_max);
  expect(strstr(uart_text(m), "TRIP") == NULL, "no overvoltage trip (above 1.2 pu for less than 1 s)");
  expect(t < 2.5, "back within 2 %% after %.2f s", t);

  section("under-frequency: engine slows to 42 Hz");
  S = 1.0;
  run(4.0);
  for (int k = 0; k < 100; k++) { f -= 0.08; run(0.01); }
  run(3.0);
  expect(fabs(V - 42.0 / 48.0) < 0.01, "V = %.3f pu, set point f/48 = %.3f", V, 42.0 / 48.0);
  expect(pin_read(LIM), "V/Hz limiter flagged");
  expect(V / (f / 50) < 1.05, "flux V/f = %.3f pu", V / (f / 50));
  for (int k = 0; k < 100; k++) { f += 0.08; run(0.01); }
  run(3.0);
  expect(fabs(V - 1.0) < 0.005 && !pin_read(LIM), "back at 50 Hz: V = %.4f pu, limiter off", V);

  section("over-excitation limiter: 1.5 pu load");
  m = sim_uart_mark();
  S = 1.5;
  double t0 = now_s, t_oel = -1;
  while (now_s - t0 < 40 && t_oel < 0) { run(0.1); if (strstr(uart_text(m), "OEL,limiting")) t_oel = now_s - t0; }
  expect(t_oel > 18 && t_oel < 30, "OEL acts after %.1f s at If %.2f A (IEEE C50.13: about 24 s at 155 %%)", t_oel, If);
  run(5.0);
  expect(fabs(If - 4.7) < 0.15, "field held at %.2f A (4.7 continuous)", If);
  expect(V > 0.85 && V < 0.93, "voltage allowed to sag to %.3f pu", V);
  m = sim_uart_mark();
  S = 0;
  run(30.0);
  expect(strstr(uart_text(m), "OEL,released") != NULL && fabs(V - 1.0) < 0.005, "released after the field cooled, V = %.4f", V);

  section("loss of sensing (PT fuse blows) at full load");
  S = 1.0;
  run(4.0);
  watch();
  m = sim_uart_mark();
  sense_lost = 1;
  run(2.0);
  expect(strstr(uart_text(m), "TRIP,loss of sensing") != NULL, "detected, field off");
  expect(v_max < 1.35, "terminal voltage peaked at %.3f pu before the field went off", v_max);
  expect(!pin_read(BRK), "field breaker not tripped (field off by the chopper)");
  sense_lost = 0;
  pin_drive(RESET, 0); run(0.05); pin_drive(RESET, 1);
  run(8.0);
  expect(fabs(V - 1.0) < 0.005, "after reset it restarts: V = %.4f", V);

  section("chopper IGBT shorted: overvoltage");
  m = sim_uart_mark();
  S = 0;
  run(4.0);
  stuck_on = 1;
  double t_over = -1, t_brk = -1;
  t0 = now_s;
  while (now_s - t0 < 5 && t_brk < 0) {
    run(0.005);
    if (t_over < 0 && V > 1.2) t_over = now_s;
    if (pin_read(BRK)) t_brk = now_s;
  }
  expect(t_brk > 0 && t_over > 0 && t_brk - t_over > 0.95 && t_brk - t_over < 1.15,
         "field breaker tripped %.2f s after V passed 1.2 pu", t_brk - t_over);
  run(3.0);
  expect(V < 0.3, "field decays with the breaker open: V = %.3f pu", V);

  return sim_finish();
}
