/*
 * 4S LiFePO4 BMS test (simavr).
 *   tools/build_firmware.sh .../bms_4s_lifepo4.ino /tmp/b.hex -DCAP_AH=0.05 -DTIME_SCALE_PERCENT=1
 *   gcc -I tools/sim projects/24-bms-4s-lifepo4/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * Four LiFePO4 cells, each with its own capacity and state of charge, an
 * OCV curve with the real flat middle and steep ends, 5 mOhm resistance.
 * Cell 3 has 8 % less capacity. A CC/CV charger (5 A, 14.2 V) or a load
 * flows only through the FET the BMS has switched on; the bleed resistors
 * really drain their cell. Every ADC conversion gets +-3 mV of noise, so
 * the oversampling has something to work with.
 *
 * Time is compressed 100x: the cells are 0.05 Ah charged at 5 A (100C), so a
 * full charge takes about 40 s, and the test build divides the protection
 * delays by 100 (TIME_SCALE_PERCENT=1) to keep them in proportion: 2 s at
 * 1C becomes 20 ms at 100C. The short-circuit response is not scaled.
 */
#include "simtest.h"

enum { CHG = 2, DSG = 3, ALARM = 8 };
#define CAP 0.05
static const double capk[4] = { CAP, CAP, CAP * 0.92, CAP };
static double soc[4] = { 0.30, 0.33, 0.30, 0.31 };
static double vcell[4], i_pack = 0, temp = 25;
static double i_req = 0;          /* + charge from the charger, - load current */
static double i_force = 0;        /* forced current reading (over-current tests) */
static int charger_cv = 1;
static double cv_volts = 14.6;

static const double OCV_S[] = { 0, .05, .10, .20, .30, .50, .70, .90, .95, .98, .995, 1.0, 1.02 };
static const double OCV_V[] = { 2.50, 3.00, 3.20, 3.25, 3.28, 3.30, 3.32, 3.34, 3.36, 3.40, 3.55, 3.65, 3.85 };
static double ocv(double s) {
  if (s <= 0) return 2.4;
  for (int k = 1; k < 13; k++)
    if (s <= OCV_S[k]) return OCV_V[k - 1] + (OCV_V[k] - OCV_V[k - 1]) * (s - OCV_S[k - 1]) / (OCV_S[k] - OCV_S[k - 1]);
  return 3.85;
}
static double noise(void) { return ((rand() % 601) - 300) / 100.0; }   /* +-3 mV */

static void plant(unsigned long now) {
  (void)now;
  double pack_ocv = 0;
  for (int k = 0; k < 4; k++) pack_ocv += ocv(soc[k]);
  double i = i_req;
  if (i > 0 && charger_cv) { double icv = (cv_volts - pack_ocv) / 0.020; if (icv < i) i = icv; if (i < 0) i = 0; }
  if (i > 0 && !pin_read(CHG)) i = 0;           /* charge FET off blocks charging */
  if (i < 0 && !pin_read(DSG)) i = 0;           /* discharge FET off blocks the load */
  i_pack = i;
  for (int k = 0; k < 4; k++) {
    double ib = pin_read(4 + k) ? vcell[k] / 33.0 : 0;
    double ik = i - ib;
    soc[k] += ik / (capk[k] * 3600.0) / 1000.0;
    vcell[k] = ocv(soc[k]) + i * 0.005;
  }
}

static double wave(int ch, double t) {
  (void)t;
  if (ch <= 3) {
    double tap = 0;
    for (int k = 0; k <= ch; k++) tap += vcell[k];
    return tap / (ch + 1) * 1000 + noise();
  }
  if (ch == 4) return 2500 + 10.0 * (i_force != 0 ? i_force : i_pack) + noise();
  if (ch == 5) {
    double r = 10000.0 * exp(3950.0 * (1.0 / (temp + 273.15) - 1.0 / 298.15));
    return 5000.0 * r / (r + 10000.0) + noise();
  }
  return -1;
}

static int any_bleeding(size_t m) {
  const char *p = uart_text(m);
  while ((p = strstr(p, "bal=")) != NULL) { if (memchr(p + 4, '1', 4)) return 1; p += 4; }
  return 0;
}

static double spread(void) {
  double lo = vcell[0], hi = vcell[0];
  for (int k = 1; k < 4; k++) { if (vcell[k] < lo) lo = vcell[k]; if (vcell[k] > hi) hi = vcell[k]; }
  return hi - lo;
}
static double soc_spread(void) {
  double lo = soc[0], hi = soc[0];
  for (int k = 1; k < 4; k++) { if (soc[k] < lo) lo = soc[k]; if (soc[k] > hi) hi = soc[k]; }
  return hi - lo;
}

/* CC 5 A up to cv_volts, then hold; stops early if the BMS opens the charge FET */
static void charge_cycle(double hold_s) {
  i_req = 5;
  for (int s = 0; s < 200 + hold_s; s++) { sim_run_ms(1000); if (!pin_read(CHG)) break; if (s > 200) break; }
  i_req = 0;
  sim_run_ms(3000);
}
static void charge_and_hold(double volts, double secs) {
  cv_volts = volts;
  i_req = 5;
  for (double t = 0; t < secs && pin_read(CHG); t += 1) sim_run_ms(1000);
  i_req = 0;
  sim_run_ms(2000);
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s bms_4s_lifepo4.elf\n", argv[0]); return 2; }
  srand(7);
  sim_load(argv[1]);
  sim_on_ms = plant;
  plant(0);
  adc_wave(wave);
  size_t m;

  section("measurement at rest");
  sim_run_ms(1500);
  m = sim_uart_mark();
  sim_run_ms(1100);
  double err = 0;
  char key[5];
  for (int k = 0; k < 4; k++) {
    snprintf(key, sizeof key, "c%d=", k + 1);
    double e = fabs(uart_value(m, key) - vcell[k]);
    if (e > err) err = e;
  }
  expect(err < 0.010, "every cell within 10 mV (worst %.1f mV) with +-3 mV ADC noise", err * 1000);
  expect(pin_read(CHG) && pin_read(DSG), "both FETs on");

  section("first charge: top balancing and over-voltage");
  m = sim_uart_mark();
  cv_volts = 14.6;                                 /* charger set too high: the BMS must stop it */
  charge_cycle(0);
  double sp0 = soc_spread();                       /* spread at the top of charge */
  expect(any_bleeding(m), "bleeders switched on near the top");
  int ov = strstr(uart_text(m), "FAULT,cell over-voltage") != NULL;
  double vmax = 0; for (int k = 0; k < 4; k++) if (vcell[k] > vmax) vmax = vcell[k];
  expect(!ov || vmax < 3.70, "no cell above 3.70 V (max %.3f V)%s", vmax, ov ? ", charge FET opened" : "");

  section("three cycles with a 13.6 V balance hold (3.40 V per cell)");
  for (int c = 0; c < 3; c++) {
    i_req = -5;
    sim_run_ms(20000);
    charge_and_hold(13.6, 80);                     /* CC, then about 60 s of CV hold */
  }
  double sp1 = soc_spread();
  expect(sp1 < sp0 * 0.6, "SoC spread at the top of charge cut from %.2f %% to %.2f %%", sp0 * 100, sp1 * 100);

  section("discharge to empty: under-voltage on the weakest cell");
  m = sim_uart_mark();
  i_req = -8;
  for (int s = 0; s < 200 && pin_read(DSG); s++) sim_run_ms(500);
  double vmin = 9; int weakest = 0;
  for (int k = 0; k < 4; k++) if (vcell[k] < vmin) { vmin = vcell[k]; weakest = k; }
  expect(!pin_read(DSG), "discharge FET opened");
  expect(weakest == 2, "the weak cell (cell 3) went low first");
  expect(strstr(uart_text(m), "EMPTY") != NULL, "EMPTY at 2.80 V");
  expect(pin_read(CHG), "charging still allowed");
  i_req = 0;
  sim_run_ms(2000);

  section("full charge from empty: SoC 100 % and capacity learned");
  m = sim_uart_mark();
  cv_volts = 14.6;
  charge_cycle(0);
  {
    const char *f = strstr(uart_text(m), "FULL,learned_Ah=");
    double learned = f ? atof(f + 16) : 0;
    expect(f != NULL, "FULL detected");
    expect(learned > 0.040 && learned < 0.052, "learned capacity %.4f Ah (weakest cell %.4f Ah)", learned, capk[2]);
    expect(uart_value(m, "SoC=") > 97, "SoC %.1f %%", uart_value(m, "SoC="));
  }

  section("over-current and short circuit");
  m = sim_uart_mark();
  i_force = -120;
  sim_run_ms(8);
  expect(pin_read(DSG), "120 A tolerated for less than the delay (10 ms scaled from 1 s)");
  sim_run_ms(20);
  expect(!pin_read(DSG), "discharge off after the delay at 120 A");
  i_force = 0;
  sim_run_ms(400);
  expect(pin_read(DSG), "back after the latch (300 ms scaled from 30 s)");
  i_force = -250;
  sim_run_ms(25);
  expect(!pin_read(DSG) && !pin_read(CHG), "250 A short circuit: both FETs off within 25 ms (not scaled)");
  i_force = 0;
  sim_run_ms(400);

  section("temperature (at mid charge)");
  i_req = -5;
  sim_run_ms(15000);
  i_req = 0;
  sim_run_ms(500);
  m = sim_uart_mark();
  temp = 50;
  sim_run_ms(1500);
  expect(!pin_read(CHG) && pin_read(DSG), "at 50 C charging is blocked, discharge allowed");
  temp = 65;
  sim_run_ms(1500);
  expect(!pin_read(DSG), "at 65 C discharge blocked too");
  temp = 25;
  sim_run_ms(1500);
  expect(pin_read(CHG) && pin_read(DSG), "back to normal at 25 C");

  return sim_finish();
}
