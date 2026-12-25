/*
 * Battery EKF test (simavr).
 *   tools/build_firmware.sh .../battery_ekf.ino /tmp/lfp.hex -DSIM_X=200
 *   tools/build_firmware.sh .../battery_ekf.ino /tmp/nmc.hex -DSIM_X=200 -DCHEM_NMC
 *   gcc -I tools/sim projects/34-battery-soc-soh-ekf/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *   /tmp/t /tmp/nmc.elf /tmp/lfp.elf
 *
 * The cell: OCV(SoC) from the same table as the firmware (plus optional
 * hysteresis, which the firmware does not model), R0, R1 || C1 with 60 s,
 * true capacity. The current sensor reads 0.5 A high (0.24 A after the ADC's
 * own transfer error). Gaussian noise on both
 * channels. Each 5 ms of simulated time is one second of battery time.
 */
#include "simtest.h"

#define X 200.0
static const double NMC[11] = { 3.00, 3.45, 3.55, 3.62, 3.68, 3.75, 3.84, 3.93, 4.02, 4.10, 4.20 };
static const double LFP[11] = { 2.90, 3.20, 3.255, 3.28, 3.29, 3.30, 3.305, 3.32, 3.33, 3.34, 3.45 };
static const double *ocvt;
static double soc, v1, cur, r0, r1, cap, hyst, hsign = 1, bias = 0.5;

static double ocv(double s) {
  if (s < 0) s = 0;
  if (s > 1) s = 1;
  double p = s * 10; int k = (int)p; if (k >= 10) k = 9;
  return ocvt[k] + (p - k) * (ocvt[k + 1] - ocvt[k]);
}
static double gauss(void) {
  double u = (rand() + 1.0) / (RAND_MAX + 2.0), w = (rand() + 1.0) / (RAND_MAX + 2.0);
  return sqrt(-2 * log(u)) * cos(2 * M_PI * w);
}
static double vterm(void) { return ocv(soc) + hyst * hsign + v1 + r0 * cur; }
static double wave(int ch, double t) {
  (void)t;
  if (ch == 0) return (vterm() - 2.5) * 2000 + 3.0 * gauss();
  if (ch == 1) return 2500 + (cur + bias) * 20 + 6.0 * gauss();
  return -1;
}
/* advance the cell by `secs` battery seconds at current `i` */
static void run_batt(double secs, double i) {
  cur = i;
  if (i > 0.5) hsign = 1;
  if (i < -0.5) hsign = -1;
  for (int k = 0; k < secs; k++) {
    sim_run_ms(1000.0 / X);
    soc += cur / (3600 * cap);
    double a = exp(-1.0 / 60);
    v1 = a * v1 + r1 * (1 - a) * cur;
  }
}
static void cell(const char *elf, const double *t, double s0, double c, double h, double rr0) {
  ocvt = t; soc = s0; v1 = 0; cap = c; hyst = h; r0 = rr0; r1 = t == NMC ? 0.0006 : 0.0005;
  srand(1);
  sim_load(elf);
  adc_wave(wave);
  run_batt(5, 0);
}
static double last(size_t m, const char *k) { return uart_value(m, k); }

int main(int argc, char **argv) {
  if (argc < 3) { fprintf(stderr, "usage: %s nmc.elf lfp.elf\n", argv[0]); return 2; }
  size_t m;

  section("NMC: wrong start (believes 80 %, really 50 %), sensor 0.5 A high");
  cell(argv[1], NMC, 0.50, 100, 0, 0.0010);
  m = sim_uart_mark();
  for (int k = 0; k < 6; k++) { run_batt(300, -30); run_batt(300, 0); }   /* 1 h of 30 A pulses */
  {
    double e = last(m, "soc_ekf="), c = last(m, "soc_cc="), b = last(m, "bias="), truth = soc * 100;
    expect(fabs(e - truth) < 2.0, "after 1 h: EKF %.2f %%, truth %.2f %% (coulomb counting says %.2f %%)", e, truth, c);
    /* what the firmware actually sees at zero current is the sensor's 0.5 A
       minus about 1 LSB of ADC transfer error: 0.24 A, as the rest-point
       calibration in the capacity case measures directly */
    expect(fabs(b - 0.24) < 0.25, "sensor offset estimated by the EKF: %.3f A (the chain reads 0.24 A at zero)", b);
    expect(fabs(c - truth) > 25, "coulomb counting stays %.1f %% off", fabs(c - truth));
  }

  section("NMC: R0 from current steps, cell aged (R0 1.0 -> 1.5 mohm)");
  cell(argv[1], NMC, 0.60, 100, 0, 0.0015);
  m = sim_uart_mark();
  for (int k = 0; k < 8; k++) { run_batt(60, -40); run_batt(60, 0); }
  {
    double r = last(m, "R0_mohm=");
    expect(fabs(r - 1.5) < 0.15, "R0 estimate %.3f mohm (1.5): resistance growth %.0f %% over the nominal 1.0", r, (r / 1.0 - 1) * 100);
  }

  section("NMC: capacity faded to 85 Ah (firmware assumes 100)");
  cell(argv[1], NMC, 0.95, 85, 0, 0.0010);
  m = sim_uart_mark();
  run_batt(700, 0);                              /* rest: first OCV point */
  run_batt(4590, -40);                           /* 51 Ah out: 95 % -> 35 % */
  run_batt(700, 0);                              /* rest: second point */
  {
    double c = uart_value(m, "capacity_Ah=");
    expect(fabs(c - 85) < 4, "capacity estimated %.1f Ah from a %.0f %% SoC swing between two rests (85)", c, -uart_value(m, "dSoC="));
  }

  section("LFP, no hysteresis: the flat curve slows the correction");
  cell(argv[2], LFP, 0.50, 100, 0, 0.0008);
  m = sim_uart_mark();
  for (int k = 0; k < 6; k++) { run_batt(300, -30); run_batt(300, 0); }
  double lfp_plain;
  {
    double e = last(m, "soc_ekf="), truth = soc * 100;
    lfp_plain = fabs(e - truth);
    expect(lfp_plain < 6, "after 1 h: EKF %.2f %%, truth %.2f %% (%.1f %% off; NMC got within 2 %%)", e, truth, lfp_plain);
  }

  section("LFP with 15 mV hysteresis (real LFP; not in the model)");
  cell(argv[2], LFP, 0.50, 100, 0.015, 0.0008);
  m = sim_uart_mark();
  for (int k = 0; k < 6; k++) { run_batt(300, -30); run_batt(300, 0); }
  {
    double e = last(m, "soc_ekf="), truth = soc * 100;
    expect(fabs(e - truth) > 2 * lfp_plain && fabs(e - truth) > 8,
           "after 1 h: EKF %.2f %%, truth %.2f %%: %.1f %% off, and confident about it (sigma %.2f %%)", e, truth, fabs(e - truth), last(m, "sigma="));
  }
  return sim_finish();
}
