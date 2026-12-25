/*
 * Numerical overcurrent relay test (simavr): trip times against IEC 60255-151.
 *   tools/build_firmware.sh .../overcurrent_relay.ino /tmp/oc.hex
 *   gcc -I tools/sim projects/20-idmt-overcurrent-relay/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * Fault currents are real waveforms (with harmonics or a decaying DC offset
 * when asked). The trip time is measured from the instant the fault starts
 * to the trip contact (D7), and compared with the curve formula, allowing
 * IEC 60255-151 class 5: 5 % or 40 ms, whichever is larger.
 */
#include "simtest.h"

enum { TRIP = 7, RESET = 2 };
#define CT 100.0
#define MV_PER_A_SEC 50.0

static double ip = 50, ie = 0, h3 = 0, dc_tau = 0;   /* primary amps rms */
static double t_fault = -1;
static double trip_at = -1;

static double wave(int ch, double t) {
  double w = 2 * M_PI * 50 * t;
  if (ch == 0) {
    double i = ip / CT * M_SQRT2 * (sin(w) + h3 * sin(3 * w));
    if (dc_tau > 0 && t_fault >= 0) {              /* fault at a voltage zero: full offset */
      double tf = t - t_fault;
      i = ip / CT * M_SQRT2 * (sin(w - 2 * M_PI * 50 * t_fault - M_PI / 2) + exp(-tf / dc_tau));
    }
    return 2500 + i * MV_PER_A_SEC;
  }
  if (ch == 1) return 2500 + ie / CT * M_SQRT2 * sin(w) * MV_PER_A_SEC;
  return -1;
}

static void watch(unsigned long now) {
  (void)now;
  if (trip_at < 0 && pin_read(TRIP)) trip_at = sim_time_s();
}

static void cmd(const char *s) { uart_send(s); uart_send("\n"); }

static void reset_relay(void) {
  ip = 50; ie = 0; h3 = 0; dc_tau = 0; t_fault = -1;
  sim_run_ms(200);
  pin_drive(RESET, 0); sim_run_ms(30); pin_drive(RESET, 1);
  sim_run_ms(200);
  trip_at = -1;
}

/* apply a fault, return the measured trip time in s (or -1) */
static double fault(double amps, double max_s) {
  trip_at = -1;
  t_fault = sim_time_s();
  ip = amps;
  for (double t = 0; t < max_s && trip_at < 0; t += 0.01) sim_run_ms(10);
  double r = trip_at < 0 ? -1 : trip_at - t_fault;
  return r;
}

static double iec(double k, double a, double tms, double m) { return tms * k / (pow(m, a) - 1); }
static int within(double got, double want) {
  double tol = fmax(0.05 * want, 0.040);
  return got > 0 && fabs(got - want) <= tol;
}

static void check(const char *name, double k, double a, double tms, double m) {
  double want = iec(k, a, tms, m);
  double got = fault(m * 100, want * 1.5 + 0.5);
  expect(within(got, want), "%s M=%-4.1f trip %.3f s (curve %.3f s)", name, m, got, want);
  reset_relay();
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s overcurrent_relay.elf\n", argv[0]); return 2; }
  sim_load(argv[1]);
  adc_wave(wave);
  pin_drive(RESET, 1);
  sim_on_ms = watch;
  sim_run_ms(1500);
  size_t m;

  section("load current and pick-up threshold");
  m = sim_uart_mark();
  ip = 95;                                         /* 0.95 x Is */
  sim_run_ms(3000);
  expect(!pin_read(TRIP), "no trip at 0.95 x Is");
  expect(fabs(uart_value(m, "phase=") - 95) < 2, "measures %.1f A (95)", uart_value(m, "phase="));
  expect(strstr(uart_text(m), "pickup=1") == NULL, "no pick-up at 0.95 x Is");
  m = sim_uart_mark();
  ip = 108;
  sim_run_ms(1200);
  expect(strstr(uart_text(m), "pickup=1") != NULL, "picks up at 1.08 x Is");
  reset_relay();

  section("IEC standard inverse, TMS 0.1");
  check("SI", 0.14, 0.02, 0.1, 2);
  check("SI", 0.14, 0.02, 0.1, 5);
  check("SI", 0.14, 0.02, 0.1, 10);

  section("IEC very inverse, TMS 0.1");
  cmd("c1");
  check("VI", 13.5, 1, 0.1, 2);
  check("VI", 13.5, 1, 0.1, 5);

  section("IEC extremely inverse, TMS 0.2");
  cmd("c2"); cmd("t0.2");
  check("EI", 80, 2, 0.2, 5);
  check("EI", 80, 2, 0.2, 10);

  section("IEEE moderately inverse, TD 1");
  cmd("c4"); cmd("t1");
  {
    double want = 1 * (0.0515 / (pow(5, 0.02) - 1) + 0.114);
    double got = fault(500, want * 1.5);
    expect(within(got, want), "MI M=5 trip %.3f s (curve %.3f s)", got, want);
    reset_relay();
  }

  section("harmonics and DC offset are filtered out");
  cmd("c0"); cmd("t0.1");
  h3 = 0.3;
  {
    double want = iec(0.14, 0.02, 0.1, 2);
    double got = fault(200, 3);
    expect(within(got, want), "2 x Is with 30 %% 3rd harmonic: %.3f s (%.3f)", got, want);
    reset_relay();
    dc_tau = 0.06;
    want = iec(0.14, 0.02, 0.1, 5);
    got = fault(500, 2);
    expect(within(got, want), "5 x Is with full DC offset (tau 60 ms): %.3f s (%.3f)", got, want);
    reset_relay();
  }

  section("50 high-set (15 x Is)");
  m = sim_uart_mark();
  {
    double got = fault(2000, 0.5);
    sim_run_ms(50);
    expect(got > 0 && got < 0.040, "20 x Is trips in %.0f ms (< 40 ms)", got * 1000);
    expect(strstr(uart_text(m), "element=50") != NULL, "tripped by element 50");
  }
  reset_relay();

  section("51N earth fault, definite time 0.5 s");
  m = sim_uart_mark();
  trip_at = -1;
  t_fault = sim_time_s();
  ie = 40;
  for (int k = 0; k < 150 && trip_at < 0; k++) sim_run_ms(10);
  double got = trip_at - t_fault;
  sim_run_ms(50);                                  /* the TRIP line follows the contact */
  expect(within(got, 0.5), "earth fault 40 A trips in %.3f s (0.5)", got);
  expect(strstr(uart_text(m), "element=51N") != NULL, "tripped by element 51N");

  section("latched trip, reset, event record");
  ie = 0;
  sim_run_ms(500);
  expect(pin_read(TRIP), "trip contact stays closed after the fault clears");
  reset_relay();
  expect(!pin_read(TRIP), "reset opens it");
  m = sim_uart_mark();
  uart_send("e\n");
  sim_run_ms(300);
  expect(strstr(uart_text(m), "EV,51N,") != NULL, "latest event is the 51N trip");

  return sim_finish();
}
