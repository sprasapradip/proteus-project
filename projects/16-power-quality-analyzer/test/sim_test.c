/*
 * Power quality analyzer test (simavr).
 *   tools/build_firmware.sh .../power_quality_analyzer.ino /tmp/pq.hex
 *   gcc -I tools/sim projects/16-power-quality-analyzer/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * The test is the mains: every ADC conversion gets the voltage or current at
 * that exact instant, with harmonics, phase shift, frequency drift and sags.
 */
#include "simtest.h"

/* front end, the same constants as the firmware */
#define MV_PER_VOLT (1.8 / 325.0 * 1000.0)   /* PT + divider */
#define MV_PER_AMP  (1.0 / 30.0 * 1000.0)    /* SCT-013-030  */

static double f_hz = 50.0, v_rms = 230.0, i_rms = 10.0, i_lag_deg = 30.0;
static double v_h3 = 0, v_h5 = 0, i_h3 = 0, sag = 1.0;
static double th = 0, t_last = 0;            /* phase accumulator for drift */

static double wave(int ch, double t) {
  th += 2 * M_PI * f_hz * (t - t_last);
  t_last = t;
  if (ch == 0) {
    double v = v_rms * sag * M_SQRT2 * (sin(th) + v_h3 * sin(3 * th) + v_h5 * sin(5 * th));
    return 2500 + v * MV_PER_VOLT;
  }
  if (ch == 1) {
    double a = th - i_lag_deg * M_PI / 180;
    double i = i_rms * M_SQRT2 * (sin(a) + i_h3 * sin(3 * a));
    return 2500 + i * MV_PER_AMP;
  }
  return -1;
}

static double rel(double got, double want) { return fabs(got - want) / fabs(want); }

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s power_quality_analyzer.elf\n", argv[0]); return 2; }
  sim_load(argv[1]);
  adc_wave(wave);
  size_t m;

  section("clean 230 V, 10 A lagging 30 deg");
  sim_run_ms(2500);                          /* settle: bias and frequency lock */
  m = sim_uart_mark();
  sim_run_ms(1100);
  double V = uart_value(m, ",V="), I = uart_value(m, ",I="), P = uart_value(m, ",P=");
  double PF = uart_value(m, ",PF="), DPF = uart_value(m, ",DPF="), F = uart_value(m, ",f=");
  double Q = uart_value(m, ",Q="), THDV = uart_value(m, ",THDV=");
  expect(rel(V, 230) < 0.01, "Vrms %.2f V (230 +-1 %%)", V);
  expect(rel(I, 10) < 0.015, "Irms %.3f A (10 +-1.5 %%)", I);
  expect(rel(P, 1991.9) < 0.02, "P %.1f W (1991.9 +-2 %%)", P);
  expect(rel(Q, 1150) < 0.04, "Q %.1f var (1150 lagging +-4 %%)", Q);
  expect(fabs(PF - 0.866) < 0.01, "true PF %.3f (0.866)", PF);
  expect(fabs(DPF - 0.866) < 0.01, "displacement PF %.3f (0.866)", DPF);
  expect(fabs(F - 50.0) < 0.05, "frequency %.3f Hz", F);
  expect(THDV < 1.0, "THD-V %.2f %% on a clean sine", THDV);

  section("harmonics: V 5 % 3rd + 3 % 5th, I 20 % 3rd");
  v_h3 = 0.05; v_h5 = 0.03; i_h3 = 0.20;
  sim_run_ms(1500);
  m = sim_uart_mark();
  uart_send("h");
  sim_run_ms(1300);
  THDV = uart_value(m, ",THDV=");
  double THDI = uart_value(m, ",THDI=");
  expect(fabs(THDV - 5.83) < 0.5, "THD-V %.2f %% (5.83)", THDV);
  expect(fabs(THDI - 20.0) < 1.0, "THD-I %.2f %% (20.0)", THDI);
  const char *h3 = strstr(uart_text(m), "H,3,");
  double h3v = h3 ? atof(h3 + 4) : -1;
  const char *h5 = strstr(uart_text(m), "H,5,");
  double h5v = h5 ? atof(h5 + 4) : -1;
  expect(fabs(h3v - 5.0) < 0.4, "3rd harmonic of V %.2f %% (5.0)", h3v);
  expect(fabs(h5v - 3.0) < 0.4, "5th harmonic of V %.2f %% (3.0)", h5v);
  PF = uart_value(m, ",PF="); DPF = uart_value(m, ",DPF=");
  expect(PF < DPF - 0.005, "true PF %.3f below DPF %.3f with distortion", PF, DPF);
  v_h3 = v_h5 = i_h3 = 0;

  section("frequency 49.5 Hz: sampling follows, no leakage");
  f_hz = 49.5;
  sim_run_ms(3000);
  m = sim_uart_mark();
  sim_run_ms(1100);
  F = uart_value(m, ",f="); V = uart_value(m, ",V="); THDV = uart_value(m, ",THDV=");
  expect(fabs(F - 49.5) < 0.05, "frequency %.3f Hz", F);
  expect(rel(V, 230) < 0.01, "Vrms %.2f V still right", V);
  expect(THDV < 1.0, "THD-V %.2f %% (no spectral leakage)", THDV);
  f_hz = 50.0;
  sim_run_ms(2500);

  section("sag to 60 % for 100 ms");
  m = sim_uart_mark();
  sag = 0.60; sim_run_ms(100); sag = 1.0;
  sim_run_ms(1200);
  const char *ev = strstr(uart_text(m), "EVENT,SAG");
  double depth = ev ? atof(strstr(ev, "depth_pct=") + 10) : -1;
  double dur = ev ? atof(strstr(ev, "duration_ms=") + 12) : -1;
  expect(ev != NULL, "SAG event logged");
  expect(fabs(depth - 60) < 4, "sag depth %.1f %% (60)", depth);
  expect(fabs(dur - 100) <= 25, "sag duration %.0f ms (100 +-1 cycle)", dur);

  section("interruption (5 % for 60 ms)");
  m = sim_uart_mark();
  sag = 0.05; sim_run_ms(60); sag = 1.0;
  sim_run_ms(1200);
  expect(strstr(uart_text(m), "EVENT,INTERRUPTION") != NULL, "INTERRUPTION event logged");

  section("energy");
  m = sim_uart_mark();
  sim_run_ms(1050);
  double wh0 = uart_value(m, ",Wh=");
  m = sim_uart_mark();
  sim_run_ms(5000);
  double wh1 = uart_value(m, ",Wh=");
  double want = 1991.9 * 5.0 / 3600.0;
  expect(rel(wh1 - wh0, want) < 0.05, "energy over 5 s %.3f Wh (%.3f)", wh1 - wh0, want);

  return sim_finish();
}
