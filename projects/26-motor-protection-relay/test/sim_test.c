/*
 * Motor protection relay test (simavr).
 *   tools/build_firmware.sh .../motor_protection_relay.ino /tmp/fast.hex -DTAU_H_S=20 -DSTART_WINDOW_S=60
 *   tools/build_firmware.sh .../motor_protection_relay.ino /tmp/real.hex -DSTART_WINDOW_S=60
 *   gcc -I tools/sim projects/26-motor-protection-relay/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *   /tmp/t /tmp/fast.elf /tmp/real.elf
 *
 * Three phase currents are generated from phasors (magnitude in multiples
 * of FLC and angle), so unbalance and phase loss are exact. The thermal
 * element is tested on a build with tau = 20 s (6.45 s cold trip at 2 FLC
 * instead of 3 minutes); start, stall and undercurrent on the real
 * tau = 600 s build, where the thermal element doesn't get there first.
 */
#include "simtest.h"

enum { TRIP = 7, ALARM = 8, INHIBIT = 9, RESET = 2 };
#define FLC 20.0
#define MV_PER_FLC 212.0                     /* mV rms at the ADC for 1 FLC */

static double mag[3] = { 0, 0, 0 }, ang[3] = { 0, -120, 120 };
static double trip_at = -1;

static void phases(double a, double b, double c) { mag[0] = a; mag[1] = b; mag[2] = c; ang[0] = 0; ang[1] = -120; ang[2] = 120; }
static double wave(int ch, double t) {
  if (ch > 2) return -1;
  double w = 2 * M_PI * 50 * t + ang[ch] * M_PI / 180;
  return 2500 + mag[ch] * MV_PER_FLC * M_SQRT2 * sin(w);
}
static void watch(unsigned long now) { (void)now; if (trip_at < 0 && pin_read(TRIP)) trip_at = sim_time_s(); }
static void boot(const char *elf) {
  sim_load(elf);
  adc_wave(wave);
  pin_drive(RESET, 1);
  sim_on_ms = watch;
  trip_at = -1;
}
/* run until a trip or max_s; returns seconds to trip or -1 */
static double until_trip(double max_s) {
  double t0 = sim_time_s();
  trip_at = -1;
  for (int k = 0; k < max_s * 100 && trip_at < 0; k++) sim_run_ms(10);
  sim_run_ms(30);
  return trip_at < 0 ? -1 : trip_at - t0;
}
static void press_reset(void) { pin_drive(RESET, 0); sim_run_ms(50); pin_drive(RESET, 1); sim_run_ms(250); }

int main(int argc, char **argv) {
  if (argc < 3) { fprintf(stderr, "usage: %s fast.elf real.elf\n", argv[0]); return 2; }
  size_t m;
  double t;

  section("measurement, balanced full load");
  boot(argv[1]);
  phases(1, 1, 1);
  sim_run_ms(1500);
  m = sim_uart_mark();
  sim_run_ms(1100);
  expect(fabs(uart_value(m, "Ia=") - FLC) < 0.4 && fabs(uart_value(m, "Ib=") - FLC) < 0.4 && fabs(uart_value(m, "Ic=") - FLC) < 0.4,
         "phase currents %.2f %.2f %.2f A (20)", uart_value(m, "Ia="), uart_value(m, "Ib="), uart_value(m, "Ic="));
  expect(fabs(uart_value(m, "I1=") - FLC) < 0.4, "positive sequence %.2f A", uart_value(m, "I1="));
  expect(uart_value(m, "unb=") < 1.5, "unbalance %.2f %% (channel skew corrected)", uart_value(m, "unb="));

  section("49 thermal, cold, 2 x FLC (tau 20 s)");
  boot(argv[1]);
  phases(2, 2, 2);
  m = sim_uart_mark();
  t = until_trip(20);
  {
    double want = 20.0 * log(4.0 / (4.0 - 1.05 * 1.05));
    expect(t > 0 && fabs(t - want) / want < 0.05, "trip after %.2f s (IEC 60255-149: %.2f s)", t, want);
    expect(strstr(uart_text(m), "TRIP,49 thermal") != NULL, "by the thermal element");
  }
  phases(0, 0, 0);
  press_reset();
  expect(pin_read(TRIP), "reset refused while hot");
  expect(pin_read(INHIBIT), "restart inhibited");
  sim_run_ms(45000);                         /* cools with 3 tau = 60 s: 50 % after 41.6 s */
  press_reset();
  expect(!pin_read(TRIP), "reset accepted once theta < 50 %%");

  section("46 phase loss while running");
  boot(argv[1]);
  phases(1, 1, 1);
  sim_run_ms(2000);
  m = sim_uart_mark();
  mag[0] = sqrt(3); ang[0] = 0; mag[1] = sqrt(3); ang[1] = 180; mag[2] = 0;   /* single phasing */
  t = until_trip(5);
  expect(t > 0 && t < 1.3, "trip after %.2f s", t);
  expect(strstr(uart_text(m), "TRIP,46 phase loss") != NULL, "reported as phase loss");

  section("46 unbalance (one phase at 40 %)");
  boot(argv[1]);
  phases(1, 1, 1);
  sim_run_ms(2000);
  m = sim_uart_mark();
  phases(1, 0.4, 1);
  t = until_trip(5);
  {
    /* I2/I1 for (1, 0.4, 1): I1 = (1+0.4+1)/3, I2 = (1-0.4)/3 in magnitude */
    double ratio = (0.6 / 3) / (2.4 / 3);
    expect(t > 1.9 && t < 2.3, "trip after %.2f s (2 s at I2/I1 = %.1f %%)", t, 100 * ratio);
    expect(strstr(uart_text(m), "TRIP,46 unbalance") != NULL, "reported as unbalance");
  }

  section("starts, stall and undercurrent (tau 600 s)");
  boot(argv[2]);
  m = sim_uart_mark();
  for (int k = 0; k < 3; k++) {
    phases(6, 6, 6); sim_run_ms(3000);          /* direct-on-line start: 6 x FLC for 3 s */
    phases(1, 1, 1); sim_run_ms(2000);
    if (k < 2) { phases(0, 0, 0); sim_run_ms(2000); }
  }
  expect(!pin_read(TRIP), "three normal starts, no trip");
  expect(strstr(uart_text(m), "RUNNING,start_s=3") != NULL, "start time measured (about 3 s)");
  expect(pin_read(INHIBIT), "a 4th start within the hour is inhibited (66)");
  m = sim_uart_mark();
  phases(3.5, 3.5, 3.5);
  t = until_trip(5);
  expect(t > 1.9 && t < 2.3 && strstr(uart_text(m), "50LR stall"), "running stall at 3.5 FLC: trip after %.2f s", t);

  boot(argv[2]);
  phases(1, 1, 1);
  sim_run_ms(1500);
  m = sim_uart_mark();
  phases(0.2, 0.2, 0.2);
  t = until_trip(8);
  expect(t > 4.9 && t < 5.4 && strstr(uart_text(m), "37 undercurrent"), "dry running at 0.2 FLC: trip after %.2f s", t);

  boot(argv[2]);
  m = sim_uart_mark();
  phases(6, 6, 6);                              /* locked rotor: never accelerates */
  t = until_trip(15);
  expect(t > 9.9 && t < 10.4 && strstr(uart_text(m), "48 start too long"), "locked rotor: trip at %.2f s (10 s start limit)", t);

  return sim_finish();
}
