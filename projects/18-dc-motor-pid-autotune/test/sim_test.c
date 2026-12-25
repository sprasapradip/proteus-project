/*
 * DC motor PID + relay auto-tune test (simavr), closed loop.
 *   tools/build_firmware.sh .../motor_pid_autotune.ino /tmp/m.hex
 *   gcc -I tools/sim projects/18-dc-motor-pid-autotune/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * The motor is simulated every 25 us from the PWM duty and direction pins:
 *   L di/dt = V - R i - Ke w        J dw/dt = Kt i - B w - Tc sgn(w) - TL
 * 12 V, R 2 ohm, L 2 mH, Kt = Ke = 0.0382, J 1e-4 kg m2 (tau_m 0.14 s,
 * no-load about 3000 rpm), with a 100-line quadrature encoder driving D2/D4.
 */
#include "simtest.h"

#define REG_ICR1  0x86
#define REG_OCR1A 0x88
enum { ENC_A = 2, ENC_B = 4, IN1 = 7, IN2 = 8 };

static const double R = 2.0, L = 2e-3, KT = 0.0382, KE = 0.0382, J = 1e-4, B = 1e-5, TC = 0.005;
static double w = 0, ia = 0, theta = 0, tl = 0;
static int a_lvl = 0, b_lvl = 0;
static double t_now = 0;
#define STEP_S 25e-6

static void motor_step(void) {
  double duty = (double)reg16(REG_OCR1A) / (reg16(REG_ICR1) + 1);
  int fwd = pin_read(IN1), rev = pin_read(IN2);
  double v = (fwd && !rev) ? 12 * duty : (!fwd && rev) ? -12 * duty : 0;
  ia += (v - R * ia - KE * w) / L * STEP_S;
  double tf = fabs(w) > 0.5 ? TC * (w > 0 ? 1 : -1) : 0;
  double torque = KT * ia - B * w - tf - (w >= 0 ? tl : -tl);
  if (fabs(w) <= 0.5 && fabs(KT * ia) < TC + tl) torque = -w * J / STEP_S;   /* static friction holds */
  w += torque / J * STEP_S;
  theta += w * STEP_S;
  double x = theta / (2 * M_PI) * 100.0;
  double fa = x - floor(x), fb = (x - 0.25) - floor(x - 0.25);
  int a = fa < 0.5, b = fb < 0.5;
  if (b != b_lvl) { b_lvl = b; pin_drive(ENC_B, b); }
  if (a != a_lvl) { a_lvl = a; pin_drive(ENC_A, a); }
  t_now += STEP_S;
}

static double rpm(void) { return w * 60 / (2 * M_PI); }

/* run the AVR and the motor together; record the speed every ms */
static double trace[40000];
static int ntrace;
static void run(double seconds) {
  long steps = (long)(seconds / STEP_S + 0.5);
  for (long k = 0; k < steps; k++) {
    avr_cycle_count_t target = sim->cycle + (avr_cycle_count_t)(SIM_F_CPU * STEP_S);
    while (sim->cycle < target) {
      int st = avr_run(sim);
      if (st == cpu_Done || st == cpu_Crashed) { printf("CPU stopped\n"); exit(2); }
    }
    motor_step();
    if (k % 40 == 0 && ntrace < 40000) trace[ntrace++] = rpm();
  }
}
static void send(const char *s) {
  avr_irq_t *rx = avr_io_getirq(sim, AVR_IOCTL_UART_GETIRQ('0'), UART_IRQ_INPUT);
  for (; *s; s++) { avr_raise_irq(rx, (uint8_t)*s); run(0.002); }
}

/* step response metrics from trace[from..] towards target */
static void metrics(int from, double target, double *os, double *ts, double *sse) {
  double peak = 0;
  int last_out = from;
  for (int k = from; k < ntrace; k++) {
    double y = target > 0 ? trace[k] : -trace[k];
    if (y > peak) peak = y;
    if (fabs(trace[k] - target) > 0.02 * fabs(target)) last_out = k;
  }
  *os = 100.0 * (peak - fabs(target)) / fabs(target);
  *ts = (last_out - from) / 1000.0;
  double s = 0; int n = 0;
  for (int k = ntrace - 300; k < ntrace; k++) { s += trace[k]; n++; }
  *sse = 100.0 * fabs(s / n - target) / fabs(target);
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s motor_pid_autotune.elf\n", argv[0]); return 2; }
  sim_load(argv[1]);
  pin_drive(ENC_A, 0); pin_drive(ENC_B, 0);
  run(0.3);
  size_t m;
  double os, ts, sse;

  section("relay auto-tune at 1500 rpm");
  m = sim_uart_mark();
  send("t\n");
  for (int k = 0; k < 150 && !strstr(uart_text(m), "TUNE,done"); k++) run(0.1);
  double ku = uart_value(m, "Ku="), tu = uart_value(m, "Tu="), kp = uart_value(m, "Kp=");
  expect(strstr(uart_text(m), "TUNE,done") != NULL, "relay test finished");
  expect(tu > 0.01 && tu < 0.5, "ultimate period Tu = %.3f s", tu);
  expect(ku > 0 && kp > 0, "Ku = %.4f %%/rpm, Kp = %.4f", ku, kp);

  section("step 0 -> 1500 rpm with the tuned gains");
  send("x\n"); run(1.0);
  int from = ntrace;
  send("s1500\n"); run(1.5);
  metrics(from, 1500, &os, &ts, &sse);
  expect(os < 15, "overshoot %.1f %%", os);
  expect(ts < 0.8, "settling (2 %%) %.2f s", ts);
  expect(sse < 1, "steady-state error %.2f %%", sse);

  section("load torque step (22 % of stall torque)");
  from = ntrace;
  tl = 0.05; run(1.0);
  double dip = 1e9;
  for (int k = from; k < ntrace; k++) if (trace[k] < dip) dip = trace[k];
  metrics(from, 1500, &os, &ts, &sse);
  expect(100 * (1500 - dip) / 1500 < 15, "speed dip %.1f %%", 100 * (1500 - dip) / 1500);
  expect(ts < 0.6, "back within 2 %% after %.2f s", ts);
  expect(sse < 1, "no steady error under load (%.2f %%)", sse);
  tl = 0;
  run(0.5);

  section("reverse to -1000 rpm");
  from = ntrace;
  send("s-1000\n"); run(2.0);
  metrics(from, -1000, &os, &ts, &sse);
  expect(sse < 1.5, "reached %.0f rpm (error %.2f %%)", trace[ntrace - 1], sse);

  section("stall for 2 s, then release (anti-windup)");
  send("s1500\n"); run(1.5);
  tl = 1.0; run(2.0);
  expect(fabs(rpm()) < 50, "motor stalled (%.0f rpm)", rpm());
  from = ntrace;
  tl = 0; run(1.5);
  metrics(from, 1500, &os, &ts, &sse);
  expect(os < 25, "overshoot after release %.1f %% (integrator did not wind up)", os);
  expect(ts < 1.0, "settled in %.2f s", ts);

  section("rule 3 (no overshoot) re-tune");
  m = sim_uart_mark();
  send("r3\n");
  send("t\n");
  for (int k = 0; k < 150 && !strstr(uart_text(m), "TUNE,done"); k++) run(0.1);
  send("x\n"); run(1.0);
  from = ntrace;
  send("s1500\n"); run(2.0);
  metrics(from, 1500, &os, &ts, &sse);
  if (getenv("TRACE")) for (int k = from; k < from + 400; k += 10) printf("TRUE %d %.0f\n", k - from, trace[k]);
  expect(strstr(uart_text(m), "rule=3") != NULL, "rule 3 selected");
  expect(os < 5, "overshoot %.1f %% with the no-overshoot rule", os);
  expect(sse < 1, "steady-state error %.2f %%", sse);

  return sim_finish();
}
