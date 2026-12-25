/*
 * Feeder fault locator test (simavr).
 *   tools/build_firmware.sh .../feeder_fault_locator.ino /tmp/f.hex
 *   gcc -I tools/sim projects/32-feeder-fault-locator/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * The network, per phase (primary):
 *   6350 V source, Zs = 0.2 + j1.5 ohm, relay at the bus, main line 20 km
 *   of z1 = 0.27 + j0.36 ohm/km, load 2 MVA at 0.9 pf at the end
 *   (60.5 ohm at 25.8 deg), laterals unloaded. A fault at d km through Rf
 *   is solved as a circuit; a lateral fault is fed through the main line to
 *   the tee with the rest of the main line and its load hanging off the tee.
 */
#include "simtest.h"
#include <complex.h>

static const double complex ZS = 0.2 + 1.5 * I, Z1 = 0.27 + 0.36 * I;
static double complex ZLOAD;
static double complex Vr, Ir;

static double wave(int ch, double t) {
  double complex x = ch == 0 ? Vr / 6350.0 * 1000 : ch == 1 ? Ir / 3000.0 * 1000 : 0;
  if (ch > 1) return -1;
  return 2500 + M_SQRT2 * (creal(x) * cos(2 * M_PI * 50 * t) - cimag(x) * sin(2 * M_PI * 50 * t));
}
static double complex par(double complex a, double complex b) { return a * b / (a + b); }

static void healthy(void) {
  Ir = 6350 / (ZS + 20 * Z1 + ZLOAD);
  Vr = 6350 - Ir * ZS;
}
/* fault at `tee` km on the main line, then `x` km along a branch
   (tee = position, x = 0 for a main-line fault) */
static void fault(double tee, double x, double rf, int on_lateral) {
  double complex zrest = (20 - tee) * Z1 + ZLOAD;            /* rest of the main line from the tee */
  double complex zf = on_lateral ? x * Z1 + rf : rf;          /* tee to fault to ground */
  double complex zt = ZS + tee * Z1 + par(zrest, zf);
  Ir = 6350 / zt;
  Vr = 6350 - Ir * ZS;
}

struct res { double x, t, c; int ok; char line[300]; };
static struct res run_fault(double tee, double x, double rf, int lat) {
  struct res r = { 0, 0, 0, 0, "" };
  healthy();
  sim_run_ms(300);
  size_t m = sim_uart_mark();
  fault(tee, x, rf, lat);
  sim_run_ms(150);
  const char *f = strstr(uart_text(m), "FAULT");
  if (f) {
    r.ok = 1;
    r.x = uart_value(m, "reactance_km=");
    r.t = uart_value(m, "takagi_km=");
    r.c = uart_value(m, "comp_km=");
    const char *nl = strchr(f, '\n');
    size_t n = nl ? (size_t)(nl - f) : strlen(f);
    if (n >= sizeof r.line) n = sizeof r.line - 1;
    memcpy(r.line, f, n); r.line[n] = 0;
    if (n && r.line[n - 1] == '\r') r.line[n - 1] = 0;
  }
  healthy();
  sim_run_ms(200);
  return r;
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s feeder_fault_locator.elf\n", argv[0]); return 2; }
  ZLOAD = 60.5 * cexp(I * 25.8 * M_PI / 180);
  sim_load(argv[1]);
  adc_wave(wave);
  healthy();
  size_t m = sim_uart_mark();
  sim_run_ms(1200);
  section("load");
  expect(strstr(uart_text(m), "FAULT") == NULL, "no fault detected on load (%.0f A)", cabs(Ir));

  section("bolted faults on the main line");
  double dist[] = { 2, 8, 14, 19 };
  for (int k = 0; k < 4; k++) {
    struct res r = run_fault(dist[k], 0, 0, 0);
    expect(r.ok && fabs(r.x - dist[k]) < 0.2 && fabs(r.t - dist[k]) < 0.2,
           "%4.1f km: reactance %.2f, Takagi %.2f km", dist[k], r.x, r.t);
  }

  section("fault resistance: three methods");
  {
    double rfs[] = { 5, 10, 20, 20 };
    double dd[] = { 10, 10, 15, 5 };
    for (int k = 0; k < 4; k++) {
      struct res r = run_fault(dd[k], 0, rfs[k], 0);
      double ex = fabs(r.x - dd[k]), et = fabs(r.t - dd[k]), ec = fabs(r.c - dd[k]);
      /* what's left at high Rf is measurement: 91 A of load is only 6 ADC
         counts rms, so the load estimate behind the compensation is coarse */
      expect(r.ok && ec < 0.1 + 0.025 * rfs[k] && ec <= et && ec <= ex,
             "%4.1f km, %2.0f ohm: reactance %5.2f (%.2f off), Takagi %5.2f (%.2f off), compensated %5.2f (%.2f off)",
             dd[k], rfs[k], r.x, ex, r.t, et, r.c, ec);
    }
    struct res r = run_fault(10, 0, 5, 0);
    expect(fabs(r.t - 10) > fabs(r.x - 10), "Takagi is not always better than plain reactance: at 10 km / 5 ohm %.2f vs %.2f km off",
           fabs(r.t - 10), fabs(r.x - 10));
  }

  section("load spread along the feeder (the compensation assumes it lumped at the end)");
  {
    /* half the load at 10 km, half at the end; fault at 15 km through 10 ohm */
    double complex zl2 = 2.0 * ZLOAD;
    double complex zbeyond = 5 * Z1 + zl2;                       /* fault point to the end */
    double complex zf = 10.0;
    double complex z15 = 5 * Z1 + par(zbeyond, zf);              /* from the 10 km tap on */
    double complex z10 = par(zl2, z15);
    healthy();
    {
      double complex zpre = 10 * Z1 + par(zl2, 10 * Z1 + zl2);
      Ir = 6350 / (ZS + zpre); Vr = 6350 - Ir * ZS;
    }
    sim_run_ms(300);
    size_t mk = sim_uart_mark();
    Ir = 6350 / (ZS + 10 * Z1 + z10); Vr = 6350 - Ir * ZS;
    sim_run_ms(150);
    double c = uart_value(mk, "comp_km="), t = uart_value(mk, "takagi_km="), x = uart_value(mk, "reactance_km=");
    expect(fabs(c - 15) > 0.15, "15 km, 10 ohm, distributed load: compensated %.2f, Takagi %.2f, reactance %.2f km: the model error is back", c, t, x);
    healthy();
    sim_run_ms(200);
  }

  section("laterals: one distance, several places");
  {
    struct res r = run_fault(6, 3, 0, 1);         /* 3 km into lateral A */
    expect(r.ok && fabs(r.c - 9) < 0.2, "fault 3 km into lateral A: %.2f km electrical", r.c);
    expect(strstr(r.line, "main ") && strstr(r.line, "lateral A ") && !strstr(r.line, "lateral B"),
           "both candidates listed: %s", strstr(r.line, "candidates=") ? strstr(r.line, "candidates=") + 11 : "?");
  }
  {
    struct res r = run_fault(13, 0, 0, 0);
    expect(strstr(r.line, "main 13.0 km") && strstr(r.line, "lateral B 1.0 km past the tee") && !strstr(r.line, "lateral A"),
           "13 km: main or lateral B, not lateral A");
  }
  return sim_finish();
}
