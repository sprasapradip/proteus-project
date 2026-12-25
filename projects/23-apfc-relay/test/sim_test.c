/*
 * APFC relay test (simavr), closed loop.
 *   tools/build_firmware.sh .../apfc_relay.ino /tmp/a.hex -DTIME_SCALE_PERCENT=10
 *   gcc -I tools/sim projects/23-apfc-relay/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * The test is the plant: a 400 V three-phase load (P, Q) plus whichever
 * capacitor steps the relay has closed (read from D2..D7). Their kvar
 * scales with (V/230)^2. The resulting L1 voltage and current waveforms go
 * to A0/A1, so every switching decision changes what the relay measures.
 */
#include "simtest.h"

static const double KVAR[6] = { 5, 10, 10, 20, 20, 20 };
static double p_kw = 60, q_kvar = 45, v_ph = 230, h5 = 0;
static double q_net = 0;

static double kvar_on(void) {
  double s = 0;
  for (int k = 0; k < 6; k++) if (pin_read(2 + k)) s += KVAR[k];
  return s;
}
static double wave(int ch, double t) {
  double w = 2 * M_PI * 50 * t;
  q_net = q_kvar - kvar_on() * (v_ph / 230.0) * (v_ph / 230.0);
  if (ch == 0) {
    double v = v_ph * M_SQRT2 * (sin(w) + h5 * sin(5 * w));
    return 2500 + v * 1.8 / 325.0 * 1000;
  }
  if (ch == 1) {
    double s = sqrt(p_kw * p_kw + q_net * q_net) * 1000;
    double i = s / (3 * v_ph);                         /* phase current, A rms */
    double phi = atan2(q_net, p_kw);                   /* + = lagging */
    double ia = i / 40.0 * 0.2 * 1000;                 /* CT 200/5, 0.2 V/A: mV rms */
    return 2500 + ia * M_SQRT2 * sin(w - phi);
  }
  return -1;
}

static int switching_ops(size_t m) {
  int n = 0; const char *p = uart_text(m);
  while ((p = strstr(p, "STEP,")) != NULL) { n++; p += 5; }
  return n;
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s apfc_relay.elf\n", argv[0]); return 2; }
  sim_load(argv[1]);
  adc_wave(wave);
  size_t m;

  section("measurement: 60 kW, 45 kvar (PF 0.800 lagging), nothing connected yet");
  sim_run_ms(1500);
  m = sim_uart_mark();
  sim_run_ms(1100);
  double pf = uart_value(m, "PF="), p = uart_value(m, ",P="), q = uart_value(m, ",Q=");
  expect(fabs(p - 60) < 1.0, "P %.2f kW", p);
  expect(fabs(q - 45) < 1.0, "Q %.2f kvar", q);
  expect(fabs(pf - 0.800) < 0.006, "PF %.3f (0.800): the 5.6 deg sampling skew is corrected", pf);

  section("correction to 0.98");
  m = sim_uart_mark();
  sim_run_ms(4000);
  double pf_real = p_kw / sqrt(p_kw * p_kw + q_net * q_net);
  expect(kvar_on() >= 25 && kvar_on() <= 35, "%.0f kvar switched in (need 32.8)", kvar_on());
  expect(pf_real > 0.96 && q_net >= 0, "true PF %.3f lagging", pf_real);
  expect(strstr(uart_text(m), "STEP,on,4") != NULL, "largest fitting step (20 kvar) first");
  m = sim_uart_mark();
  sim_run_ms(20000);
  expect(switching_ops(m) == 0, "no hunting: no operation in 20 s of steady load");

  section("load drops to 20 kW, 10 kvar: leading, steps come out");
  m = sim_uart_mark();
  p_kw = 20; q_kvar = 10;
  sim_run_ms(6000);
  pf_real = p_kw / sqrt(p_kw * p_kw + q_net * q_net);
  expect(q_net >= -2.5, "no longer leading (Q %.1f kvar)", q_net);
  expect(pf_real > 0.94, "true PF %.3f", pf_real);
  expect(strstr(uart_text(m), "STEP,off,") != NULL, "steps removed");

  section("discharge lock-out (60 s, scaled 6 s)");
  {
    /* the step just switched off must not come back within 6 s */
    const char *off = strstr(uart_text(m), "STEP,off,");
    int k = off ? atoi(off + 9) : 0;
    m = sim_uart_mark();
    p_kw = 60; q_kvar = 45;                          /* load back: wants kvar at once */
    sim_run_ms(3000);
    char tag[16]; snprintf(tag, sizeof tag, "STEP,on,%d,", k);
    expect(k > 0 && strstr(uart_text(m), tag) == NULL, "step %d not reclosed within 3 s of opening", k);
    sim_run_ms(12000);
    pf_real = p_kw / sqrt(p_kw * p_kw + q_net * q_net);
    expect(pf_real > 0.96, "corrected again: PF %.3f", pf_real);
  }

  section("wear levelling across the 20 kvar steps");
  for (int cycle = 0; cycle < 6; cycle++) {
    p_kw = 60; q_kvar = cycle % 2 ? 45 : 70;
    sim_run_ms(9000);
  }
  m = sim_uart_mark();
  uart_send("o");
  sim_run_ms(200);
  {
    const char *o = strstr(uart_text(m), "OPS,");
    int c[6] = { 0 };
    if (o) sscanf(o, "OPS,%d,%d,%d,%d,%d,%d", &c[0], &c[1], &c[2], &c[3], &c[4], &c[5]);
    int lo = c[3], hi = c[3];
    for (int k = 3; k < 6; k++) { if (c[k] < lo) lo = c[k]; if (c[k] > hi) hi = c[k]; }
    expect(o && hi - lo <= 2, "20 kvar steps used evenly (operations %d, %d, %d)", c[3], c[4], c[5]);
  }

  section("over-voltage 255 V");
  m = sim_uart_mark();
  v_ph = 255;
  sim_run_ms(2000);
  expect(kvar_on() == 0, "all steps off");
  expect(strstr(uart_text(m), "ALLOFF,over-voltage") != NULL && pin_read(8), "alarm");
  v_ph = 230;
  sim_run_ms(6000);
  expect(kvar_on() > 0 && !pin_read(8), "back in service when the voltage is normal");

  section("harmonic resonance risk: THD-V 10 %");
  m = sim_uart_mark();
  h5 = 0.10;
  sim_run_ms(7000);
  expect(kvar_on() == 0, "all steps off");
  expect(strstr(uart_text(m), "ALLOFF,THD-V") != NULL, "THD alarm");
  h5 = 0;
  sim_run_ms(10000);
  expect(kvar_on() == 0, "still locked 10 s later (5 min lock, scaled 30 s)");
  sim_run_ms(30000);
  expect(kvar_on() > 0, "back after the lock");

  section("no load");
  p_kw = 0.3; q_kvar = 0.5;
  sim_run_ms(5000);
  expect(kvar_on() == 0, "all steps off at no load");

  return sim_finish();
}
