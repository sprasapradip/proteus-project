/*
 * NILM baseline test (simavr): a simulated house.
 *   tools/build_firmware.sh .../nilm_baseline.ino /tmp/n.hex
 *   gcc -I tools/sim projects/31-nilm-load-disaggregation/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * Each appliance is a fundamental current (from P and Q at 230 V) plus a
 * 3rd harmonic given relative to the voltage: v = 230 sqrt2 cos(wt),
 * i = sqrt2 Re(I1 e^jwt + I3 e^j3wt). The same appliances are in the
 * firmware's built-in library; some cases are chosen to show where an
 * event-based P/Q/I3 classifier is right and where it can't be.
 */
#include "simtest.h"
#include <complex.h>

struct appl { const char *name; double p, q, h3r, h3i; int on; };
static struct appl house[] = {
  { "standby",  30,    5,  0.05, 0, 1 },  /* router, TV standby: always on */
  { "kettle", 1500,    0,  0.00, 0, 0 },
  { "fridge",  120,   95,  0.05, 0, 0 },
  { "pump",    750,  560,  0.08, 0, 0 },
  { "tv",       90,  -15,  0.30, 0, 0 },
  { "laptop",   60,  -10,  0.22, 0, 0 },
  { "ricecook", 700,   0,  0.00, 0, 0 },
  { "led",       9,   -2,  0.03, 0, 0 },
  { "heater2", 1500,   0,  0.00, 0, 0 },  /* a second 1500 W resistive heater: same signature as the kettle */
  { "dryer",  1000,  150,  0.60, 0.20, 0 },/* hair dryer: not in the library */
};
enum { STBY, KETTLE, FRIDGE, PUMP, TV, LAPTOP, RICE, LED, HEATER2, DRYER, NAPP };

static double wave(int ch, double t) {
  double w = 2 * M_PI * 50 * t;
  if (ch == 0) return 2500 + 1000 * M_SQRT2 * cos(w);
  if (ch == 1) {
    double i = 0;
    for (int k = 0; k < NAPP; k++) {
      if (!house[k].on) continue;
      double complex I1 = (house[k].p - I * house[k].q) / 230.0;   /* conj(S/V) */
      double complex I3 = house[k].h3r + I * house[k].h3i;
      i += M_SQRT2 * (creal(I1 * cexp(I * w)) + creal(I3 * cexp(I * 3 * w)));
    }
    return 2500 + 60 * i;
  }
  return -1;
}

static int correct = 0, total = 0;
/* switch, wait 1.5 s, return the event line text (or "") */
static const char *step(int k, int on) {
  static char line[200];
  size_t m = sim_uart_mark();
  house[k].on = on;
  sim_run_ms(1500);
  const char *e = strstr(uart_text(m), "EVENT");
  if (!e) return "";
  const char *nl = strchr(e, '\n');
  size_t n = nl ? (size_t)(nl - e) : strlen(e);
  if (n >= sizeof line) n = sizeof line - 1;
  memcpy(line, e, n); line[n] = 0;
  if (n && line[n - 1] == '\r') line[n - 1] = 0;
  return line;
}
static void want(int k, int on, const char *expect_txt, const char *why) {
  const char *l = step(k, on);
  int ok = strstr(l, expect_txt) != NULL;
  total++; correct += ok;
  expect(ok, "%s %s -> \"%s\"  (%s)", house[k].name, on ? "on" : "off", *l ? strstr(l, on ? "ON" : "OFF") ? strstr(l, on ? "ON" : "OFF") : l : "no event", why);
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s nilm_baseline.elf\n", argv[0]); return 2; }
  sim_load(argv[1]);
  adc_wave(wave);
  sim_run_ms(1500);

  section("single switching events");
  want(FRIDGE, 1, "ON fridge", "motor, lagging pf");
  want(KETTLE, 1, "ON kettle", "resistive");
  want(TV, 1, "ON tv", "rectifier: large I3");
  want(LAPTOP, 1, "ON laptop", "smaller rectifier, told apart from the TV by P and I3");
  want(KETTLE, 0, "OFF kettle", "");
  want(PUMP, 1, "ON pump", "");
  want(TV, 0, "OFF tv", "with the pump and fridge running");
  {
    size_t m = sim_uart_mark();
    sim_run_ms(2100);
    double un = uart_value(m, "unexplained=");
    expect(fabs(un) < 15, "power explained by the appliances it believes on: %.0f W left over", un);
  }

  section("the limits of a P, Q, I3 signature");
  {
    const char *l = step(LED, 1);
    expect(*l == 0, "9 W LED lamp: no event (below the 25 W threshold)");
    size_t m = sim_uart_mark();
    sim_run_ms(2100);
    double un = uart_value(m, "unexplained=");
    expect(un > 5 && un < 14, "it shows up only as %.0f W of unexplained power", un);
  }
  {
    const char *l = step(HEATER2, 1);
    int ok = strstr(l, "ON kettle") != NULL;
    expect(ok, "a second 1500 W heater is reported as \"ON kettle\": identical signatures can't be told apart");
    total += 1;                                    /* a wrong answer, counted as one */
    step(HEATER2, 0);
  }
  {
    size_t m = sim_uart_mark();
    house[PUMP].on = 0;
    sim_run_ms(60);                                /* two switchings 60 ms apart */
    house[RICE].on = 1;
    sim_run_ms(1500);
    const char *t = uart_text(m);
    expect(strstr(t, "unknown") != NULL && strstr(t, "OFF pump") == NULL && strstr(t, "ON ricecook") == NULL,
           "pump off and rice cooker on 60 ms apart merge into one unknown event");
    step(RICE, 0);
    total += 2;                                    /* two real events, both missed */
  }

  section("learning a new appliance");
  want(DRYER, 1, "ON unknown", "hair dryer, not in the library");
  {
    size_t m = sim_uart_mark();
    uart_send("Ldryer\n");
    sim_run_ms(100);
    double pl = uart_value(m, "LEARN,dryer,P=");
    expect(fabs(pl - 1000) < 15, "learned from the last event: P = %.0f W", pl);
  }
  want(DRYER, 0, "OFF dryer", "recognised from then on");
  want(DRYER, 1, "ON dryer", "");
  want(DRYER, 0, "OFF dryer", "");

  section("slow drift (compressor warming up) is not an event");
  {
    size_t m = sim_uart_mark();
    for (int k = 0; k < 100; k++) { house[FRIDGE].p -= 0.4; sim_run_ms(100); }
    expect(strstr(uart_text(m), "EVENT") == NULL, "40 W drift over 10 s: no event");
  }

  printf("\nswitching events with the right answer (unknown counts as right for the dryer): %d of %d (%.0f %%)\n", correct, total, 100.0 * correct / total);
  return sim_finish();
}
