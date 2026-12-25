/*
 * Micro-hydro ELC test (simavr), closed loop.
 *   tools/build_firmware.sh .../micro_hydro_elc.ino /tmp/e.hex
 *   gcc -I tools/sim projects/27-micro-hydro-elc/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * The plant is the turbine and generator, by the swing equation:
 *     (2 H / f0) df/dt = P_turbine - P_consumers - P_ballast      (per unit)
 * with H = 1.5 s and P_turbine = 1.0 pu (no governor). The zero-crossing
 * square wave goes to D2; the gate pulses on D9 are watched, and the firing
 * angle of each half cycle gives the ballast power for that half cycle:
 *     P_ballast = P_max (1 - a/pi + sin(2a)/(2 pi)),  P_max = 1.2 pu
 */
#include "simtest.h"

enum { ZC = 2, GATE = 9, ALARM = 8 };
#define H 1.5
#define F0 50.0

static double f = 50.0, th = 0, now_s = 0, p_cons = 0.4, p_max = 1.2, p_ball = 0;
static int zc_lvl = 0, gen_on = 1;
static double t_cross = 0, half = 0.01, alpha_seen = M_PI;
static int fired_this_half = 0;
static unsigned long long steps = 0;
static double f_min, f_max;

static double pcurve(double a) { return 1 - a / M_PI + sin(2 * a) / (2 * M_PI); }

static void on_gate(struct avr_irq_t *irq, uint32_t v, void *p) {
  (void)irq; (void)p;
  if (v && !fired_this_half) {
    alpha_seen = (now_s - t_cross) / half * M_PI;
    fired_this_half = 1;
  }
}

static void run(double secs) {
  const double dt = 20e-6;
  double end = now_s + secs;
  while (now_s < end) {
    avr_cycle_count_t target = (avr_cycle_count_t)(++steps * (SIM_F_CPU * dt));
    while (sim->cycle < target) {
      int st = avr_run(sim);
      if (st == cpu_Done || st == cpu_Crashed) { printf("CPU stopped\n"); exit(2); }
    }
    now_s += dt;
    f += F0 / (2 * H) * (1.0 - p_cons - p_ball) * dt;
    th += f * dt;
    int z = gen_on ? (th - floor(th)) < 0.5 : 0;
    if (z != zc_lvl) {
      /* a zero crossing: the half cycle that just ended used the angle seen */
      p_ball = fired_this_half ? p_max * pcurve(alpha_seen) : 0;
      if (!fired_this_half) alpha_seen = M_PI;
      half = now_s - t_cross; t_cross = now_s; fired_this_half = 0;
      zc_lvl = z; pin_drive(ZC, z);
    }
    if (f < f_min) f_min = f;
    if (f > f_max) f_max = f;
  }
}
static void watch_from_now(void) { f_min = 1e9; f_max = -1e9; }

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s micro_hydro_elc.elf\n", argv[0]); return 2; }
  sim_load(argv[1]);
  avr_irq_register_notify(avr_io_getirq(sim, AVR_IOCTL_IOPORT_GETIRQ('B'), 1), on_gate, NULL);
  pin_drive(ZC, 0);
  size_t m;

  section("start-up with 0.4 pu village load");
  run(6.0);
  expect(fabs(f - 50) < 0.1, "frequency %.3f Hz", f);
  expect(fabs(p_ball - 0.6) < 0.05, "ballast takes the surplus: %.3f pu (0.6)", p_ball);
  m = sim_uart_mark();
  run(0.6);
  {
    double d = uart_value(m, "ballast=") / 100.0;
    expect(fabs(p_max * d - p_ball) < 0.03, "firing angle %.1f deg gives the demanded power (%.3f vs %.3f pu): curve inverted",
           alpha_seen * 180 / M_PI, p_ball, p_max * d);
  }

  section("evening peak: load 0.4 -> 0.8 pu");
  watch_from_now();
  p_cons = 0.8;
  run(1.5);
  expect(50 - f_min < 1.5, "dip to %.2f Hz", f_min);
  expect(fabs(f - 50) < 0.2, "back to %.3f Hz within 1.5 s", f);
  run(1.5);
  expect(fabs(p_ball - 0.2) < 0.04, "ballast now %.3f pu (0.2)", p_ball);

  section("load drops: 0.8 -> 0.1 pu");
  watch_from_now();
  p_cons = 0.1;
  run(2.0);
  /* 0.7 pu rejected at once: df/dt = 50/(2H) x 0.7 = 11.7 Hz/s at the start */
  expect(f_max - 50 < 2.0, "rise to %.2f Hz for a 0.7 pu load drop", f_max);
  expect(fabs(f - 50) < 0.2, "back to %.3f Hz within 2 s", f);

  section("ballast heater open circuit: over-frequency dump");
  m = sim_uart_mark();
  p_max = 0;
  run(2.0);
  expect(strstr(uart_text(m), "DUMP,f=") != NULL, "dump commanded above 53 Hz (f %.1f Hz)", f);
  expect(alpha_seen < 0.2, "firing at minimum angle (%.1f deg)", alpha_seen * 180 / M_PI);
  p_max = 1.2;
  run(10.0);                                     /* 80 -> 50 Hz at 0.3 pu net: about 6 s */
  expect(fabs(f - 50) < 0.2, "recovers to %.3f Hz when the heater is back", f);

  section("overload: village draws 1.3 pu");
  m = sim_uart_mark();
  p_cons = 1.3;
  run(6.0);
  expect(strstr(uart_text(m), "OVERLOAD") != NULL && pin_read(ALARM), "overload alarm (f %.1f Hz)", f);
  expect(p_ball < 0.01, "no ballast while overloaded");
  p_cons = 0.5;
  run(5.0);
  expect(fabs(f - 50) < 0.2 && !pin_read(ALARM), "recovers to %.3f Hz, alarm cleared", f);

  section("loss of generator voltage");
  gen_on = 0;
  run(0.3);
  expect(pin_read(ALARM), "alarm with no zero crossings");
  {
    int fires = 0;
    for (int k = 0; k < 20; k++) { run(0.01); if (pin_read(GATE)) fires++; }
    expect(fires == 0, "no gate pulses");
  }

  return sim_finish();
}
