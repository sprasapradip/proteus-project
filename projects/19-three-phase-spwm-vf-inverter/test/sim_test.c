/*
 * Three-phase SPWM V/f inverter test (simavr).
 *   tools/build_firmware.sh .../spwm_vf_inverter.ino /tmp/inv.hex
 *   gcc -I tools/sim projects/19-three-phase-spwm-vf-inverter/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * The three legs' duty registers (OCR0A, OCR1A, OCR2A) are read every 250 us
 * and analysed with a DFT: frequency, amplitude (V/f law), 120 degree
 * spacing, phase order, third-harmonic injection.
 *
 * Pulse width is checked on the duty registers, not the pin: real fast PWM
 * double-buffers OCRx (a new duty starts at the next period), but simavr 1.6
 * applies it at once, so a duty written below the running count makes a
 * sliver pulse the real chip never produces. The pin is still watched to
 * prove it switches at the carrier frequency.
 */
#include "simtest.h"

#define REG_OCR0A 0x47
#define REG_OCR1A 0x88
#define REG_OCR2A 0xB3
enum { RUN = 2, DIR = 4, FAULT = 7, SD = 8, RESET = 17, U_PWM = 6, V_PWM = 9, W_PWM = 11 };

/* ---- duty samples ------------------------------------------------------- */
#define NS 16000
static double du[NS], dv[NS], dw[NS];
static int ns;
static double t_s = 0;
static unsigned long long steps = 0;
#define STEP 250e-6

/* ---- PWM edges on leg U ------------------------------------------------- */
static int lvl = 0;
static avr_cycle_count_t t_rise, t_fall;
static double min_on_us = 1e9, min_off_us = 1e9;
static long edges = 0;
static void on_u(struct avr_irq_t *irq, uint32_t v, void *p) {
  (void)irq; (void)p;
  if (v && !lvl) { if (t_fall) { double g = (sim->cycle - t_fall) / 16.0; if (g < min_off_us) min_off_us = g; } t_rise = sim->cycle; }
  if (!v && lvl) { if (t_rise) { double g = (sim->cycle - t_rise) / 16.0; if (g < min_on_us) min_on_us = g; } t_fall = sim->cycle; }
  lvl = v; edges++;
}

static void run(double seconds, int record) {
  long n = (long)(seconds / STEP + 0.5);
  if (record) ns = 0;
  for (long k = 0; k < n; k++) {
    avr_cycle_count_t target = (avr_cycle_count_t)(++steps * (SIM_F_CPU * STEP));   /* absolute: no drift */
    while (sim->cycle < target) {
      int st = avr_run(sim);
      if (st == cpu_Done || st == cpu_Crashed) { printf("CPU stopped\n"); exit(2); }
    }
    t_s += STEP;
    if (record && ns < NS) {
      du[ns] = sim->data[REG_OCR0A]; dv[ns] = sim->data[REG_OCR1A]; dw[ns] = sim->data[REG_OCR2A]; ns++;
    }
  }
}

/* frequency from upward zero crossings of a leg (duty around 128) */
static double est_freq(double *x) {
  double first = -1, last = -1; int n = 0;
  for (int k = 1; k < ns; k++) {
    if (x[k - 1] < 128 && x[k] >= 128) {
      double t = (k - 1 + (128 - x[k - 1]) / (x[k] - x[k - 1])) * STEP;
      if (first < 0) first = t; else n++;
      last = t;
    }
  }
  return n ? n / (last - first) : 0;
}
/* amplitude and phase of harmonic h at frequency f, over whole cycles */
static void dft(double *x, double f, int h, double *amp, double *ph) {
  int cycles = (int)(ns * STEP * f);
  int n = (int)(cycles / f / STEP);
  double re = 0, im = 0, mean = 0;
  for (int k = 0; k < n; k++) mean += x[k];
  mean /= n;
  for (int k = 0; k < n; k++) {
    double a = 2 * M_PI * h * f * k * STEP;
    re += (x[k] - mean) * cos(a); im -= (x[k] - mean) * sin(a);
  }
  *amp = 2 * sqrt(re * re + im * im) / n;
  *ph = atan2(im, re) * 180 / M_PI;
}
static double wrap(double d) { while (d > 180) d -= 360; while (d < -180) d += 360; return d; }

static void speed_ref(double hz) { adc_set_mv(0, (int)(hz / 60.0 * 5000)); }
static void vdc(double v) { adc_set_mv(1, (int)(v / 100.0 * 1000)); }
static int all_gates_low(void) {     /* SD low = every switch off */
  return !pin_read(SD) && !pin_read(U_PWM) && !pin_read(V_PWM) && !pin_read(W_PWM);
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s spwm_vf_inverter.elf\n", argv[0]); return 2; }
  sim_load(argv[1]);
  avr_irq_register_notify(avr_io_getirq(sim, AVR_IOCTL_IOPORT_GETIRQ('D'), 6), on_u, NULL);
  pin_drive(RUN, 1); pin_drive(DIR, 1); pin_drive(FAULT, 1); pin_drive(RESET, 1);
  speed_ref(50); vdc(311); adc_set_mv(2, 200);
  size_t m;
  double f, a_u, a_v, a_w, p_u, p_v, p_w;

  section("stopped");
  run(0.3, 0);
  expect(all_gates_low(), "drivers disabled (SD low) and PWM low while stopped");

  section("start, ramp 10 Hz/s to 50 Hz");
  pin_drive(RUN, 0);
  run(2.0, 0);
  run(0.4, 1);
  f = est_freq(du);
  expect(fabs(f - 22) < 2.5, "after 2 s: %.1f Hz (about 22)", f);
  run(4.0, 0);
  run(0.4, 1);
  f = est_freq(du);
  dft(du, f, 1, &a_u, &p_u); dft(dv, f, 1, &a_v, &p_v); dft(dw, f, 1, &a_w, &p_w);
  expect(fabs(f - 50) < 0.2, "output %.2f Hz", f);
  expect(fabs(a_u - 123) < 3, "leg amplitude %.1f counts at 50 Hz (m = 1.0 -> 123)", a_u);
  expect(fabs(a_v - a_u) < 2 && fabs(a_w - a_u) < 2, "legs balanced (%.1f %.1f %.1f)", a_u, a_v, a_w);
  expect(fabs(wrap(p_u - p_v) - 120) < 3, "V lags U by %.1f deg", wrap(p_u - p_v));
  expect(fabs(wrap(p_v - p_w) - 120) < 3, "W lags V by %.1f deg", wrap(p_v - p_w));

  section("PWM pulses");
  edges = 0;
  run(0.4, 1);
  double dmin = 255, dmax = 0;
  for (int k = 0; k < ns; k++) {
    double d[3] = { du[k], dv[k], dw[k] };
    for (int j = 0; j < 3; j++) { if (d[j] < dmin) dmin = d[j]; if (d[j] > dmax) dmax = d[j]; }
  }
  expect(pin_read(SD), "drivers enabled (SD high) while running");
  expect(fabs(edges / 2.0 / 0.4 - 7812.5) < 100, "leg U pin switching at %.0f Hz (7812.5 carrier)", edges / 2.0 / 0.4);
  expect(dmin >= 4 && dmax <= 251, "duty always within 4..251 (%.0f..%.0f): pulses >= 2 us, 4x the 520 ns dead time", dmin, dmax);

  section("V/f law at 25 Hz");
  speed_ref(25);
  run(3.0, 0);
  run(0.6, 1);
  f = est_freq(du);
  dft(du, f, 1, &a_u, &p_u);
  double want = (0.05 + 0.95 * 25 / 50) * 123;
  expect(fabs(f - 25) < 0.2, "output %.2f Hz", f);
  expect(fabs(a_u - want) / want < 0.04, "amplitude %.1f counts (%.1f: 5 %% boost + linear)", a_u, want);

  section("third-harmonic injection at 50 Hz");
  speed_ref(50);
  run(3.0, 0);
  run(0.4, 1);
  f = est_freq(du);
  double ll[NS], a_ll0, a3_0, ph;
  for (int k = 0; k < ns; k++) ll[k] = du[k] - dv[k] + 128;
  dft(ll, f, 1, &a_ll0, &ph);
  m = sim_uart_mark();
  uart_send("t");
  run(0.5, 0);
  run(0.4, 1);
  for (int k = 0; k < ns; k++) ll[k] = du[k] - dv[k] + 128;
  double a_ll1, a_ll3, a3u, a1u, peak = 0;
  dft(ll, f, 1, &a_ll1, &ph);
  dft(ll, f, 3, &a_ll3, &ph);
  dft(du, f, 3, &a3u, &ph);
  dft(du, f, 1, &a1u, &ph);
  dft(du, f, 3, &a3_0, &ph);
  for (int k = 0; k < ns; k++) if (du[k] > peak) peak = du[k];
  expect(strstr(uart_text(m), "THI,1") != NULL, "injection on");
  expect(fabs(a_ll1 / a_ll0 - 1.155) < 0.03, "line-to-line voltage x %.3f (1.155)", a_ll1 / a_ll0);
  expect(a3u / a1u > 0.12, "each leg carries the 3rd harmonic (%.1f %% of fundamental)", 100 * a3u / a1u);
  expect(a_ll3 / a_ll1 < 0.02, "it cancels line to line (%.2f %%)", 100 * a_ll3 / a_ll1);
  expect(peak <= 251, "no clipping (peak duty %.0f of 255)", peak);
  uart_send("t");

  section("reverse through zero");
  pin_drive(DIR, 0);
  run(12.0, 0);
  run(0.4, 1);
  f = est_freq(du);
  dft(du, f, 1, &a_u, &p_u); dft(dv, f, 1, &a_v, &p_v);
  expect(fabs(f - 50) < 0.3, "running at %.2f Hz again", f);
  expect(fabs(wrap(p_u - p_v) + 120) < 3, "phase order reversed: V leads U by %.1f deg", -wrap(p_u - p_v));
  pin_drive(DIR, 1);
  run(12.0, 0);

  section("DC bus high while decelerating: ramp holds");
  m = sim_uart_mark();
  vdc(311 * 1.2);
  speed_ref(10);
  run(2.0, 0);
  run(0.3, 1);
  f = est_freq(du);
  expect(fabs(f - 50) < 0.5, "frequency held at %.1f Hz while Vdc is 373 V", f);
  expect(strstr(uart_text(m), "hold=1") != NULL, "hold reported");
  vdc(311);
  run(5.0, 0);
  run(0.6, 1);
  f = est_freq(du);
  expect(fabs(f - 10) < 0.5, "decel resumed: %.1f Hz", f);

  section("gate fault input");
  m = sim_uart_mark();
  pin_drive(FAULT, 0);
  run(0.00025, 0);
  expect(all_gates_low(), "drivers off within 250 us (SD low)");
  run(0.2, 0);
  expect(strstr(uart_text(m), "TRIP,gate fault input") != NULL, "trip reported");
  pin_drive(FAULT, 1);
  run(0.5, 0);
  expect(all_gates_low(), "stays off when the fault clears (latched)");
  pin_drive(RESET, 0); run(0.1, 0); pin_drive(RESET, 1);
  expect(all_gates_low(), "reset refused while RUN is still on");
  pin_drive(RUN, 1);
  pin_drive(RESET, 0); run(0.1, 0); pin_drive(RESET, 1);
  pin_drive(RUN, 0);
  run(2.0, 0);
  run(0.4, 1);
  expect(est_freq(du) > 5, "runs again after reset (%.1f Hz)", est_freq(du));

  section("over-current and under-voltage trips");
  m = sim_uart_mark();
  adc_set_mv(2, 3200);                       /* 16 A */
  run(0.1, 0);
  expect(strstr(uart_text(m), "TRIP,over-current") != NULL, "over-current trip at 16 A");
  expect(all_gates_low(), "gates off");
  adc_set_mv(2, 200);
  pin_drive(RUN, 1); pin_drive(RESET, 0); run(0.1, 0); pin_drive(RESET, 1);
  pin_drive(RUN, 0); run(1.0, 0);
  m = sim_uart_mark();
  vdc(200);
  run(0.1, 0);
  expect(strstr(uart_text(m), "TRIP,DC bus under-voltage") != NULL, "under-voltage trip at 200 V");

  return sim_finish();
}
