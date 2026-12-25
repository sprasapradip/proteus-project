/*
 * Anti-islanding test (simavr), closed loop.
 *   tools/build_firmware.sh .../anti_islanding.ino /tmp/a.hex
 *   gcc -I tools/sim projects/33-islanding-detection/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * The inverter current is i = 12.3 A x (OCR2A - 128) / 127. While the grid
 * is there, the PCC voltage is the grid's. When the breaker opens, the PCC
 * is the inverter feeding a parallel RLC load (IEEE 1547.1 test circuit):
 *     C dv/dt = i - v/R - iL,   L diL/dt = v
 * R is set from the inverter's measured power (P balanced), L and C resonate
 * at 50 Hz with quality factor Qf = R sqrt(C/L) (Q balanced at 50 Hz).
 */
#include "simtest.h"

#define OCR2A_ADDR 0xB3
static double v = 0, iL = 0, ig = 0, now_s = 0, fg = 50, thg = 0;
static double R = 26.45, L = 0, C = 0;
static int grid = 1;
static unsigned long long steps = 0;
static double psum = 0, isq = 0; static long pn = 0;
static double h1r, h1i, hsq;                    /* fundamental of the current (for THD) */

static double wave(int ch, double t) { (void)t; return ch == 0 ? 2500 + v / 230.0 * 1000 : -1; }

static void run(double secs) {
  const double dt = 20e-6;
  double end = now_s + secs - 1e-12;
  while (now_s < end) {
    avr_cycle_count_t target = (avr_cycle_count_t)(++steps * (SIM_F_CPU * dt));
    while (sim->cycle < target) {
      int st = avr_run(sim);
      if (st == cpu_Done || st == cpu_Crashed) { printf("CPU stopped\n"); exit(2); }
    }
    ig = 12.3 * ((int)sim->data[OCR2A_ADDR] - 128) / 127.0;
    if (grid) {
      thg += 2 * M_PI * fg * dt;
      v = 325.27 * sin(thg);
      iL += v / L * dt;
    } else {
      iL += v / L * dt;
      v += (ig - v / R - iL) / C * dt;
    }
    psum += v * ig; isq += ig * ig; pn++;
    h1r += ig * cos(thg); h1i += ig * sin(thg); hsq += ig * ig;
    now_s += dt;
  }
}
static void set_load(double r, double qf) {
  double w0 = 2 * M_PI * 50;
  R = r; C = qf / (w0 * r); L = r / (w0 * qf);
}
static void start(const char *elf, char mode) {
  sim_load(elf);
  adc_wave(wave);
  steps = 0; now_s = 0; thg = 0; grid = 1; fg = 50; v = 0;
  set_load(26.45, 1.0);
  iL = -325.27 / (2 * M_PI * 50 * L);
  run(0.3);
  char b[2] = { mode, 0 };
  uart_send(b);
  run(1.5);
}
/* island with the load balanced to the inverter's measured power; returns
   seconds to trip from the moment the grid goes, or -1 */
static double island(double qf, double p_ratio, double max_s) {
  psum = 0; pn = 0;
  run(1.0);
  double p = psum / pn;
  set_load(230.0 * 230.0 / (p * p_ratio), qf);
  iL = -325.27 * cos(thg) / (2 * M_PI * 50 * L);
  size_t m = sim_uart_mark();
  double t0 = now_s;
  grid = 0;
  while (now_s - t0 < max_s && !strstr(uart_text(m), "TRIP")) run(0.02);
  return strstr(uart_text(m), "TRIP") ? now_s - t0 : -1;
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s anti_islanding.elf\n", argv[0]); return 2; }
  const char *elf = argv[1];
  size_t m;
  double t;

  section("grid connected");
  for (int k = 0; k < 2; k++) {
    char md = k ? 'S' : 'P';
    start(elf, md);
    m = sim_uart_mark();
    psum = 0; pn = 0; h1r = h1i = hsq = 0;
    run(2.0);
    double p = psum / pn;
    double i1 = 2 * hypot(h1r, h1i) / pn / M_SQRT2, irms = sqrt(hsq / pn);
    double thd = sqrt(fmax(irms * irms - i1 * i1, 0)) / i1 * 100;
    expect(strstr(uart_text(m), "TRIP") == NULL && p > 1700 && p < 2100,
           "%s: no trip, %.0f W exported, current THD %.1f %%", k ? "SFS" : "passive", p, thd);
  }

  section("island with a 30 % power mismatch (passive is enough)");
  start(elf, 'P');
  t = island(1.0, 1.3, 3.0);
  m = sim_uart_mark();
  expect(t > 0 && t < 2.0, "tripped %.2f s after the grid opened", t);

  section("island with a balanced load: the non-detection zone");
  start(elf, 'P');
  t = island(1.0, 1.0, 5.0);
  m = sim_uart_mark(); run(0.6);
  expect(t < 0, "passive only, Qf 1.0: NOT detected in 5 s (island runs on at %.3f Hz, %.3f pu)", uart_value(m, ",f="), uart_value(m, "V="));
  start(elf, 'A');
  t = island(1.0, 1.0, 3.0);
  expect(t > 0 && t < 2.0, "AFD, Qf 1.0: tripped after %.2f s", t);
  start(elf, 'A');
  t = island(4.0, 1.0, 5.0);
  m = sim_uart_mark(); run(0.6);
  expect(t < 0, "AFD, Qf 4.0: NOT detected (drift stops at %.3f Hz, inside the window)", uart_value(m, ",f="));
  start(elf, 'S');
  t = island(2.5, 1.0, 3.0);
  expect(t > 0 && t < 2.0, "SFS, Qf 2.5: tripped after %.2f s (positive feedback)", t);
  start(elf, 'S');
  t = island(4.0, 1.0, 3.0);
  expect(t > 0 && t < 2.0, "SFS, Qf 4.0: tripped after %.2f s (settles above 50.5 Hz)", t);
  start(elf, 'S');
  /* equilibrium: pi/2 (cf0 + K df) = 2 Qf df / f0  ->  df = 0.0314 / (2 Qf/50 - 0.126):
     inside +-0.5 Hz once Qf > 4.7 */
  t = island(8.0, 1.0, 5.0);
  m = sim_uart_mark(); run(0.6);
  expect(t < 0, "SFS, Qf 8.0: NOT detected, island at %.3f Hz: the load's phase slope beats K (SFS has an NDZ too)", uart_value(m, ",f="));

  section("grid frequency event: no false trip");
  start(elf, 'S');
  m = sim_uart_mark();
  for (int k = 0; k < 40; k++) { fg -= 0.01; run(0.01); }   /* 1 Hz/s down to 49.6 */
  run(3.0);
  expect(strstr(uart_text(m), "TRIP") == NULL, "grid 50 -> 49.6 Hz at 1 Hz/s with SFS on: rides through");
  return sim_finish();
}
