/*
 * Distance relay (mho, 3 zones) test (simavr).
 *   tools/build_firmware.sh .../distance_relay_mho.ino /tmp/d.hex
 *   gcc -I tools/sim projects/28-distance-protection-mho/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * The test is the source and the line. Before the fault: 63.5 V and 0.8 A
 * of load. A fault at fraction m of the line, through fault resistance Rf,
 * fed from a 63.5 V source behind Zs = 4 ohm at 85 deg (15.5 A for a
 * close-in fault: inside the 20 A the relay input is built for):
 *     I = Vs / (Zs + m ZL + Rf),   V = I (m ZL + Rf)          (secondary)
 * A reverse fault reverses the current through the relay while the relay
 * voltage stays in phase with the source. Trip time is measured from the
 * moment the fault waveform starts.
 */
#include "simtest.h"
#include <complex.h>

enum { TRIP = 7, Z1 = 8, Z2 = 9, Z3 = 10, RESET = 2 };
#define MV_PER_V (1000.0 / 63.5)
#define MV_PER_A 60.0

static double complex Vp, Ip;                   /* phasors, rms */
static double trip_at = -1;
static const double complex ZL = 10.0 * (0.258819 + 0.965926 * I);   /* 10 ohm at 75 deg */
static const double complex ZS = 4.0 * (0.087156 + 0.996195 * I);    /* 4 ohm at 85 deg */

static double wave(int ch, double t) {
  double complex x = ch == 0 ? Vp * MV_PER_V : ch == 1 ? Ip * MV_PER_A : 0;
  if (ch > 1) return -1;
  return 2500 + M_SQRT2 * (creal(x) * sin(2 * M_PI * 50 * t) + cimag(x) * cos(2 * M_PI * 50 * t));
}
static void watch(unsigned long now) { (void)now; if (trip_at < 0 && pin_read(TRIP)) trip_at = sim_time_s(); }

static void healthy(void) { Vp = 63.5; Ip = 0.8 * cexp(-I * 25.8 * M_PI / 180); }
static void reset_relay(void) {
  healthy(); sim_run_ms(300);
  pin_drive(RESET, 0); sim_run_ms(30); pin_drive(RESET, 1); sim_run_ms(300);
  trip_at = -1;
}
/* forward fault at m (fraction of the line) through rf ohm */
static double forward(double m, double rf, double max_s) {
  double t0 = sim_time_s();
  trip_at = -1;
  Ip = 63.5 / (ZS + m * ZL + rf);
  Vp = Ip * (m * ZL + rf);
  for (int k = 0; k < max_s * 1000 && trip_at < 0; k++) sim_run_ms(1);
  sim_run_ms(20);
  return trip_at < 0 ? -1 : trip_at - t0;
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s distance_relay_mho.elf\n", argv[0]); return 2; }
  sim_load(argv[1]);
  adc_wave(wave);
  pin_drive(RESET, 1);
  sim_on_ms = watch;
  healthy();
  size_t m;
  double t;

  section("load");
  sim_run_ms(1500);
  m = sim_uart_mark();
  sim_run_ms(400);
  expect(fabs(uart_value(m, ",Z=") - 63.5 / 0.8) < 1.5 && fabs(uart_value(m, "ang=") - 25.8) < 1.5,
         "load impedance %.2f ohm at %.1f deg (79.4 at 25.8)", uart_value(m, ",Z="), uart_value(m, "ang="));
  expect(!pin_read(TRIP), "no trip on load");

  section("zone 1: fault at 50 % of the line");
  m = sim_uart_mark();
  t = forward(0.5, 0, 0.5);
  expect(t > 0 && t < 0.040 && pin_read(Z1), "zone 1 trip after %.0f ms", t * 1000);
  {
    double zm = uart_value(m, "TRIP,zone=1,Z="), pct = uart_value(m, ",m=");
    expect(fabs(zm - 5.0) < 0.2 && fabs(pct - 50) < 3, "measured %.2f ohm = %.0f %% of the line", zm, pct);
  }
  reset_relay();

  section("zone 2: fault at 100 % (beyond zone 1's 80 %)");
  t = forward(1.0, 0, 1.0);
  expect(t > 0.29 && t < 0.35 && pin_read(Z2), "zone 2 trip after %.0f ms (300)", t * 1000);
  reset_relay();

  section("zone 3: fault at 170 % (remote back-up)");
  t = forward(1.7, 0, 2.0);
  expect(t > 0.99 && t < 1.06 && pin_read(Z3), "zone 3 trip after %.0f ms (1000)", t * 1000);
  reset_relay();

  section("outside all zones: 250 %");
  t = forward(2.5, 0, 2.0);
  expect(t < 0, "no trip");
  reset_relay();

  section("close-in bolted fault (1 %): memory polarisation");
  t = forward(0.01, 0, 0.5);
  expect(t > 0 && t < 0.040 && pin_read(Z1), "zone 1 trip after %.0f ms with V = %.2f V", t * 1000, cabs(Vp));
  reset_relay();

  section("reverse fault behind the relay");
  {
    double t0 = sim_time_s();
    trip_at = -1;
    double complex ifault = 63.5 / (ZS + 0.3 * ZL);
    Ip = -ifault;                                  /* current flows back into the bus */
    Vp = 63.5 - ifault * ZS;                       /* relay voltage stays with the source */
    for (int k = 0; k < 1500 && trip_at < 0; k++) sim_run_ms(1);
    expect(trip_at < 0, "no trip for a reverse fault (|I| %.1f A)", cabs(Ip));
    (void)t0;
  }
  reset_relay();

  section("fault resistance: 50 % with Rf = 5 ohm");
  m = sim_uart_mark();
  t = forward(0.5, 5.0, 1.0);
  {
    int zone = pin_read(Z1) ? 1 : pin_read(Z2) ? 2 : pin_read(Z3) ? 3 : 0;
    expect(t > 0 && zone >= 1 && zone <= 2, "Z = 7.9 ohm at 37.5 deg: tripped in zone %d after %.0f ms", zone, t * 1000);
  }
  reset_relay();

  section("heavy load (3 A at 30 deg) stays out");
  Vp = 63.5; Ip = 3.0 * cexp(-I * 30 * M_PI / 180);
  sim_run_ms(2000);
  expect(!pin_read(TRIP), "no trip: load blinder");

  return sim_finish();
}
