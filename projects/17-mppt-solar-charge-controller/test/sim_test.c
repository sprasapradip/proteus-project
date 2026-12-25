/*
 * MPPT solar charge controller test (simavr), closed loop.
 *   tools/build_firmware.sh .../mppt_charge_controller.ino /tmp/m.hex -DTIME_SCALE_PERCENT=5 -DBATTERY_AH=2
 *   gcc -I tools/sim projects/17-mppt-solar-charge-controller/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * Every simulated millisecond the test reads the firmware's duty cycle from
 * Timer1 and works out what the real circuit would do:
 *   PV string  two 100 W modules in series, each with a bypass diode
 *              (single-diode model: Isc 6 A, Voc 22 V at 1000 W/m2)
 *   converter  ideal synchronous buck in CCM: Vpv = Vbat / D, 96 % efficient
 *   battery    12 V lead-acid, 2 Ah so it fills in seconds:
 *              V = OCV(SoC) + R0 I + Vpol, where Vpol is a polarisation RC
 *              (5 s) whose resistance climbs steeply near full charge. That is
 *              why the voltage rises to 14.4 V while charging and relaxes
 *              towards 12.9 V when the current stops.
 * and feeds the resulting voltages and currents back to the ADC pins.
 */
#include "simtest.h"

#define REG_TCCR1A 0x80
#define REG_ICR1   0x86
#define REG_OCR1A  0x88
enum { EN = 8 };

/* ---- PV string ---------------------------------------------------------- */
#define NMOD 2
static const double ISC_STC = 6.0, VOC_STC = 22.0, A_DIODE = 1.11;
static double g[NMOD] = { 0, 0 };            /* irradiance per module, W/m2 */
static double i0;

static double module_v(double isc, double i) {
  if (i >= isc) return -0.6;                 /* bypass diode conducting */
  return A_DIODE * log((isc - i) / i0 + 1.0);
}
static double string_v(double i) {
  double v = 0;
  for (int k = 0; k < NMOD; k++) v += module_v(ISC_STC * g[k] / 1000.0, i);
  return v;
}
static double isc_max(void) {
  double m = 0;
  for (int k = 0; k < NMOD; k++) if (ISC_STC * g[k] / 1000.0 > m) m = ISC_STC * g[k] / 1000.0;
  return m;
}
/* current at a given string voltage (V(I) falls monotonically) */
static double string_i(double v) {
  double lo = 0, hi = isc_max();
  if (hi <= 0 || v >= string_v(0)) return 0;
  for (int it = 0; it < 50; it++) {
    double mid = (lo + hi) / 2;
    if (string_v(mid) > v) lo = mid; else hi = mid;
  }
  return (lo + hi) / 2;
}
/* global maximum power, and the largest local peak that is not global */
static double pmax_global(double *v_at) {
  double best = 0, bv = 0;
  for (double v = 0.5; v < 50; v += 0.02) {
    double p = v * string_i(v);
    if (p > best) { best = p; bv = v; }
  }
  if (v_at) *v_at = bv;
  return best;
}

/* ---- converter and battery ----------------------------------------------- */
static double soc = 0.6, vbat = 12.6, ibat = 0, vpv = 0, ipv = 0, t_batt = 25, vpol = 0;
static double vbat_force = 0;                /* > 0 forces the reading (fault test) */
static double p_acc = 0; static long p_n = 0; /* true PV power, averaged */

static double ocv(double s) { return 11.9 + 1.0 * s; }        /* 12.9 V full */
static double rpol(double s) {               /* charge acceptance falls near full */
  return s < 0.85 ? 0.02 : 0.02 + 0.02 * (s - 0.85) / (1.0 - s + 1e-4);
}
static void ain(int ch, double mv) { adc_set_mv(ch, (int)(mv < 0 ? 0 : mv > 5000 ? 5000 : mv)); }

static void plant(unsigned long now) {
  (void)now;
  int on = pin_read(EN) && (sim->data[REG_TCCR1A] & 0x80);
  double d = on ? (double)reg16(REG_OCR1A) / reg16(REG_ICR1) : 0;
  double voc = string_v(0);
  if (voc < 0) voc = 0;                      /* dark: bypass diodes, no voltage */
  if (on && d > 0.01) {
    double vin = vbat / d;
    if (vin >= voc) { vpv = voc; ipv = 0; }
    else { vpv = vin; ipv = string_i(vin); }
  } else { vpv = voc; ipv = 0; }
  ibat = on ? 0.96 * vpv * ipv / vbat : 0;
  soc += ibat / (2.0 * 3600.0) / 1000.0;
  if (soc > 1.0) soc = 1.0;
  vpol += (rpol(soc) * ibat - vpol) * 0.001 / 5.0;
  vbat = ocv(soc) + ibat * 0.02 + vpol;
  p_acc += vpv * ipv; p_n++;

  double vb = vbat_force > 0 ? vbat_force : vbat;
  ain(0, vpv * 6.8 / 106.8 * 1000);
  ain(1, 2500 + 100 * ipv);
  ain(2, vb * 22.0 / 122.0 * 1000);
  ain(3, 2500 + 100 * ibat);
  double r = 10000.0 * exp(3950.0 * (1.0 / (t_batt + 273.15) - 1.0 / 298.15));
  ain(4, 5000.0 * r / (r + 10000.0));
}

static double avg_power(unsigned long ms) {
  p_acc = 0; p_n = 0;
  sim_run_ms(ms);
  return p_acc / p_n;
}

static void sun(double g1, double g2) { g[0] = g1; g[1] = g2; }

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s mppt_charge_controller.elf\n", argv[0]); return 2; }
  i0 = ISC_STC / (exp(VOC_STC / A_DIODE) - 1.0);
  sim_load(argv[1]);
  sim_on_ms = plant;
  plant(0);
  size_t m;
  double p, pm, vm;

  section("night");
  sim_run_ms(1500);
  expect(!pin_read(EN), "converter off with no sun");
  expect(strstr(uart_text(0), "mode=NIGHT") != NULL, "mode NIGHT reported");

  section("full sun, perturb & observe");
  sun(1000, 1000);
  pm = pmax_global(&vm);
  sim_run_ms(8000);
  p = avg_power(2000);
  expect(pin_read(EN), "converter running");
  expect(p / pm > 0.97, "tracking efficiency %.1f %% (%.1f of %.1f W at %.1f V)", 100 * p / pm, p, pm, vm);

  section("cloud: 1000 -> 500 W/m2");
  sun(500, 500);
  pm = pmax_global(&vm);
  sim_run_ms(4000);
  p = avg_power(2000);
  expect(p / pm > 0.97, "tracking efficiency %.1f %% (%.1f of %.1f W)", 100 * p / pm, p, pm);

  section("partial shading: one module at 300 W/m2 (two peaks)");
  sun(1000, 1000);
  sim_run_ms(5000);
  m = sim_uart_mark();
  sun(1000, 300);
  pm = pmax_global(&vm);
  sim_run_ms(5000);
  p = avg_power(2000);
  expect(strstr(uart_text(m), "SCAN,start,power drop") != NULL, "global scan started on the power drop");
  expect(p / pm > 0.95, "on the global peak: %.1f of %.1f W at %.1f V", p, pm, vm);
  expect(p > 75, "not stuck on the local peak near 36 V (about 58 W)");

  section("incremental conductance");
  sun(800, 800);
  m = sim_uart_mark();
  uart_send("a");
  pm = pmax_global(&vm);
  sim_run_ms(6000);
  p = avg_power(2000);
  expect(strstr(uart_text(m), "ALGO,INC") != NULL, "switched to incremental conductance");
  expect(p / pm > 0.97, "tracking efficiency %.1f %% (%.1f of %.1f W)", 100 * p / pm, p, pm);

  section("charging: bulk -> absorption -> float");
  sun(1000, 1000);
  soc = 0.95;
  m = sim_uart_mark();
  for (int k = 0; k < 120 && !strstr(uart_text(m), "->ABSORPTION"); k++) sim_run_ms(1000);
  expect(strstr(uart_text(m), "BULK->ABSORPTION") != NULL, "absorption reached");
  sim_run_ms(5000);
  expect(fabs(vbat - 14.4) < 0.15, "battery held at %.2f V (14.4)", vbat);
  pm = pmax_global(NULL);
  p = avg_power(1000);
  expect(p < pm * 0.8, "power curtailed to %.0f W of %.0f W available", p, pm);
  for (int k = 0; k < 200 && !strstr(uart_text(m), "->FLOAT"); k++) sim_run_ms(1000);
  expect(strstr(uart_text(m), "ABSORPTION->FLOAT") != NULL, "float after the tail current");
  sim_run_ms(15000);
  expect(fabs(vbat - 13.6) < 0.15, "float voltage %.2f V (13.6)", vbat);

  section("temperature compensation at 40 C");
  t_batt = 40;
  sim_run_ms(15000);
  expect(fabs(vbat - 13.15) < 0.15, "float voltage %.2f V (13.15 = 13.6 - 0.03 x 15)", vbat);
  t_batt = 25;

  section("sunset");
  sun(0, 0);
  sim_run_ms(1500);
  expect(!pin_read(EN), "converter off at night");

  section("battery over-voltage");
  sun(1000, 1000);
  sim_run_ms(6000);
  m = sim_uart_mark();
  vbat_force = 15.8;
  sim_run_ms(500);
  expect(strstr(uart_text(m), "FAULT,battery over-voltage") != NULL, "over-voltage fault");
  expect(!pin_read(EN), "converter disabled");
  vbat_force = 0;
  sim_run_ms(3000);
  expect(!pin_read(EN), "fault latched");

  return sim_finish();
}
