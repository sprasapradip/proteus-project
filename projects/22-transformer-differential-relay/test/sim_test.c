/*
 * Transformer differential relay test (simavr).
 *   tools/build_firmware.sh .../transformer_diff_relay.ino /tmp/d.hex
 *   gcc -I tools/sim projects/22-transformer-differential-relay/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * HV and LV CT currents are generated in per unit of the 500 kVA rating and
 * scaled to each CT's secondary: load, through faults with CT mismatch,
 * internal faults, magnetising inrush, CT-saturated internal faults and
 * overexcitation. Trip time is measured from the instant the event starts.
 */
#include "simtest.h"

enum { TRIP = 7, LED_H2 = 10, LED_H5 = 11, RESET = 2 };
#define IN_HV (500000.0 / (sqrt(3) * 11000.0) / 50.0)
#define IN_LV (500000.0 / (sqrt(3) * 400.0) / 1000.0)
#define MV_HV 160.0           /* burden, mV per secondary amp */
#define MV_LV 120.0

enum Mode { M_THROUGH, M_INTERNAL, M_INRUSH, M_SATURATED, M_OVEREXC };
static int mode = M_THROUGH;
static double load = 1.0, fault = 0, mismatch = 1.0, t_ev = 0;
static double trip_at = -1;

static double hv_lv(int ch, double t) {
  double w = 2 * M_PI * 50 * t, hv = 0, lv = 0;   /* per unit, into the transformer */
  double s = sin(w);
  switch (mode) {
    case M_THROUGH:  hv = load * s; lv = -load * mismatch * s; break;
    case M_INTERNAL: hv = (load + fault) * s; lv = -load * s; break;
    case M_INRUSH: {                                 /* energising from HV, LV open */
      double p = 6.0 / M_SQRT2 * exp(-(t - t_ev) / 1.0);   /* 6 pu peak */
      hv = s > 0 ? p * s : 0;                        /* one-sided, gapped waveform */
      break;
    }
    case M_SATURATED:                                /* big internal fault, CT saturating */
      hv = fault * (s + 0.20 * sin(2 * w));
      break;
    case M_OVEREXC:                                  /* over-fluxed core: 5th in the magnetising current */
      hv = load * s + 0.6 * (sin(w) + 0.40 * sin(5 * w));
      lv = -load * s;
      break;
  }
  /* amplitudes above are rms per unit; x sqrt2 for the instantaneous value */
  double mv = ch == 0 ? hv * IN_HV * MV_HV : lv * IN_LV * MV_LV;
  return 2500 + mv * M_SQRT2;
}
static double wave(int ch, double t) { return ch <= 1 ? hv_lv(ch, t) : -1; }

static void watch(unsigned long now) { (void)now; if (trip_at < 0 && pin_read(TRIP)) trip_at = sim_time_s(); }

static void reset_relay(void) {
  mode = M_THROUGH; load = 1.0; fault = 0; mismatch = 1.0;
  sim_run_ms(200);
  pin_drive(RESET, 0); sim_run_ms(20); pin_drive(RESET, 1);
  sim_run_ms(200);
  trip_at = -1;
}
static double event(int m, double secs) {
  trip_at = -1;
  t_ev = sim_time_s();
  mode = m;
  for (int k = 0; k < secs * 1000 && trip_at < 0; k++) sim_run_ms(1);
  return trip_at < 0 ? -1 : trip_at - t_ev;
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s transformer_diff_relay.elf\n", argv[0]); return 2; }
  sim_load(argv[1]);
  adc_wave(wave);
  pin_drive(RESET, 1);
  sim_on_ms = watch;
  size_t m;
  double t;

  section("full load (1 pu through)");
  sim_run_ms(1500);
  m = sim_uart_mark();
  sim_run_ms(600);
  double i1 = uart_value(m, "I1="), i2 = uart_value(m, "I2="), id = uart_value(m, "Id=");
  expect(fabs(i1 - 1.0) < 0.02 && fabs(i2 - 1.0) < 0.02, "HV %.3f pu, LV %.3f pu (1.0)", i1, i2);
  expect(id < 0.02, "differential %.3f pu (ratio matching and skew correction work)", id);
  expect(!pin_read(TRIP), "no trip");

  section("external fault: 8 pu through, LV CT 5 % low");
  m = sim_uart_mark();
  load = 8.0; mismatch = 0.95;
  sim_run_ms(1000);
  id = uart_value(m, "Id="); double thr = uart_value(m, "thr=");
  expect(!pin_read(TRIP), "stable: no trip");
  expect(id < thr, "Id %.3f pu stays under the biased threshold %.3f pu", id, thr);
  reset_relay();

  section("internal fault 3 pu");
  load = 0.5; fault = 3.0;
  m = sim_uart_mark();
  t = event(M_INTERNAL, 0.5);
  sim_run_ms(50);
  expect(t > 0 && t < 0.040, "trips in %.0f ms", t * 1000);
  expect(strstr(uart_text(m), "TRIP,by=87T") != NULL, "by the biased element");
  reset_relay();

  section("low-level internal fault 0.45 pu under 1 pu load");
  load = 1.0; fault = 0.45;
  t = event(M_INTERNAL, 0.5);
  expect(t > 0 && t < 0.060, "trips in %.0f ms", t * 1000);
  reset_relay();

  section("magnetising inrush (6 pu peak, gapped, decaying)");
  m = sim_uart_mark();
  t = event(M_INRUSH, 1.5);
  expect(t < 0, "no trip for 1.5 s of inrush");
  expect(strstr(uart_text(m), "BLOCK,inrush") != NULL, "blocked by 2nd harmonic");
  {
    const char *b = strstr(uart_text(m), "BLOCK,inrush,h2=");
    double h2 = b ? atof(b + 16) : 0;
    expect(h2 > 30, "2nd harmonic %.1f %% of the differential when the block starts (gapped waveform)", h2);
  }
  reset_relay();

  section("heavy internal fault with CT saturation (12 pu, 20 % 2nd)");
  fault = 12.0;
  m = sim_uart_mark();
  t = event(M_SATURATED, 0.5);
  sim_run_ms(50);
  expect(t > 0 && t < 0.030, "trips in %.0f ms despite the 2nd harmonic", t * 1000);
  expect(strstr(uart_text(m), "TRIP,by=HIGHSET") != NULL, "by the unrestrained high-set");
  reset_relay();

  section("overexcitation (40 % 5th in the magnetising current)");
  load = 1.0;
  m = sim_uart_mark();
  t = event(M_OVEREXC, 1.0);
  expect(t < 0, "no trip");
  expect(strstr(uart_text(m), "BLOCK,overexcitation") != NULL, "blocked by 5th harmonic");
  reset_relay();

  section("trip latch and reset");
  load = 0.5; fault = 2.0;
  t = event(M_INTERNAL, 0.5);
  mode = M_THROUGH; fault = 0;
  sim_run_ms(300);
  expect(pin_read(TRIP), "stays tripped after the fault is gone");
  reset_relay();
  expect(!pin_read(TRIP), "reset");

  return sim_finish();
}
