/*
 * Synchro-check relay / auto-synchroniser test (simavr).
 *   tools/build_firmware.sh .../synchro_check.ino /tmp/s.hex
 *   gcc -I tools/sim projects/25-synchro-check-relay/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * Two phase accumulators, bus and generator, drive the zero-crossing inputs
 * edge by edge. The generator's speed and voltage follow the relay's
 * governor and AVR pulses (0.1 Hz/s and 10 V/s while a pulse is on). When
 * the CLOSE output rises, the breaker's main contacts touch 80 ms later:
 * the test records the true phase angle at that instant.
 */
#include "simtest.h"

enum { BUS = 2, GEN = 3, RF = 4, LF = 5, RV = 6, LV = 7, CLOSE = 8, MODE = 10 };

static double f_bus, f_gen, v_bus, v_gen, th_bus, th_gen;   /* phase in cycles */
static int bus_alive, lvl_b, lvl_g;
static double now_s, t_cmd, angle_contact;
static int contacted, raise_seen;
static unsigned long long steps;

static void reset_plant(double fg, double vg, double phase_deg, double vb) {
  f_bus = 50.0; v_bus = vb; f_gen = fg; v_gen = vg;
  th_bus = 0; th_gen = phase_deg / 360.0; bus_alive = vb > 1;
  lvl_b = lvl_g = 0; now_s = 0; t_cmd = -1; contacted = 0; raise_seen = 0; steps = 0;
}

static double wrap180(double d) { while (d > 180) d -= 360; while (d <= -180) d += 360; return d; }

static void run(double secs) {
  const double dt = 20e-6;
  double end = now_s + secs;
  while (now_s < end && !contacted) {
    avr_cycle_count_t target = (avr_cycle_count_t)(++steps * (SIM_F_CPU * dt));
    while (sim->cycle < target) {
      int st = avr_run(sim);
      if (st == cpu_Done || st == cpu_Crashed) { printf("CPU stopped\n"); exit(2); }
    }
    now_s += dt;
    /* the generator follows the governor and the AVR */
    if (pin_read(RF)) { f_gen += 0.1 * dt; raise_seen = 1; }
    if (pin_read(LF)) { f_gen -= 0.1 * dt; raise_seen = 1; }
    if (pin_read(RV)) { v_gen += 10 * dt; raise_seen = 1; }
    if (pin_read(LV)) { v_gen -= 10 * dt; raise_seen = 1; }
    th_bus += f_bus * dt; th_gen += f_gen * dt;
    int b = bus_alive ? (th_bus - floor(th_bus)) < 0.5 : 0;
    int g = (th_gen - floor(th_gen)) < 0.5;
    if (b != lvl_b) { lvl_b = b; pin_drive(BUS, b); }
    if (g != lvl_g) { lvl_g = g; pin_drive(GEN, g); }
    if ((steps & 255) == 0) { adc_set_mv(0, (int)(v_bus * 10)); adc_set_mv(1, (int)(v_gen * 10)); }
    if (t_cmd < 0 && pin_read(CLOSE)) t_cmd = now_s;
    if (t_cmd >= 0 && now_s - t_cmd >= 0.080) {
      angle_contact = wrap180((th_gen - th_bus) * 360.0);
      contacted = 1;
    }
  }
}

static void start(const char *elf, int check_only, double fg, double vg, double ph, double vb) {
  sim_load(elf);
  reset_plant(fg, vg, ph, vb);
  pin_drive(MODE, check_only ? 0 : 1);
  pin_drive(BUS, 0); pin_drive(GEN, 0);
  adc_set_mv(0, (int)(vb * 10)); adc_set_mv(1, (int)(vg * 10));
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s synchro_check.elf\n", argv[0]); return 2; }
  size_t m;

  section("measurement");
  start(argv[1], 1, 50.3, 230, 90, 230);
  m = sim_uart_mark();
  run(1.0);
  double fb = uart_value(m, "fbus="), fg = uart_value(m, "fgen="), sl = uart_value(m, "slip=");
  /* edges sit on the test's 20 us grid: +-20 us jitter per period */
  expect(fabs(fb - 50.0) < 0.01 && fabs(fg - 50.3) < 0.01, "f_bus %.3f, f_gen %.3f Hz", fb, fg);
  expect(fabs(sl - 0.3) < 0.01, "slip %.3f Hz", sl);
  start(argv[1], 1, 50.0, 230, 60, 230);           /* no slip: the angle stands still */
  m = sim_uart_mark();
  run(1.0);
  expect(fabs(uart_value(m, "angle=") - 60) < 2, "generator 60 deg ahead reads %.1f deg", uart_value(m, "angle="));
  start(argv[1], 1, 50.0, 230, -45, 230);
  m = sim_uart_mark();
  run(1.0);
  expect(fabs(uart_value(m, "angle=") + 45) < 2, "generator 45 deg behind reads %.1f deg", uart_value(m, "angle="));

  section("auto-synchronising: 50.6 Hz, 215 V onto 50.0 Hz, 230 V");
  start(argv[1], 0, 50.6, 215, 120, 230);
  m = sim_uart_mark();
  run(90);
  sim_run_ms(5);
  expect(contacted, "breaker closed (after %.1f s)", now_s);
  expect(raise_seen, "governor and AVR pulses used");
  expect(fabs(angle_contact) < 5, "angle when the contacts touched: %.2f deg", angle_contact);
  expect(f_gen - f_bus > 0 && f_gen - f_bus <= 0.2, "slip at closing %.3f Hz (0..0.2)", f_gen - f_bus);
  expect(fabs(v_gen - v_bus) / v_bus <= 0.05, "voltage difference %.1f %%", 100 * (v_gen - v_bus) / v_bus);

  section("check-only: 50.12 Hz, 228 V");
  start(argv[1], 1, 50.12, 228, -150, 230);
  run(40);
  expect(contacted, "closed (after %.1f s)", now_s);
  expect(!raise_seen, "no regulation pulses in check-only mode");
  expect(fabs(angle_contact) < 5, "angle at contact %.2f deg (breaker time compensated)", angle_contact);

  section("check-only refusals");
  start(argv[1], 1, 50.40, 230, 0, 230);
  run(15);
  expect(!contacted, "slip 0.40 Hz: not closed");
  start(argv[1], 1, 50.10, 212, 0, 230);
  run(15);
  expect(!contacted, "voltage 8 %% low: not closed");
  start(argv[1], 1, 49.90, 230, 0, 230);
  run(15);
  expect(!contacted, "generator slower than the bus (it would motor): not closed");

  section("dead bus");
  start(argv[1], 1, 50.0, 231, 0, 0);
  m = sim_uart_mark();
  run(3);
  sim_run_ms(5);
  expect(contacted, "closed onto the dead bus");
  expect(strstr(uart_text(m), "by=dead-bus") != NULL, "reported as a dead-bus close");

  return sim_finish();
}
