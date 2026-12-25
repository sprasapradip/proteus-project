/*
 * DSP filter lab test (simavr).
 *   tools/build_firmware.sh .../dsp_filter_lab.ino /tmp/f.hex
 *   gcc -I tools/sim projects/29-dsp-filter-lab/test/sim_test.c -o /tmp/t -lsimavr -lelf -lm
 *
 * A 1 V amplitude sine on A0 at each test frequency; the chip measures its
 * own gain. Expected values are the ideal (floating point) responses from
 * tools/design_filters.py; in the stop band the check is a bound, because
 * the 10-bit ADC's quantisation noise sets a floor near -55 dB.
 */
#include "simtest.h"

static double freq = 50;
static double wave(int ch, double t) { return ch == 0 ? 2500 + 1000 * sin(2 * M_PI * freq * t) : -1; }

static double gain_at(double f) {
  freq = f;
  sim_run_ms(1300);                              /* settle (the notch's tau is 65 ms) */
  size_t m = sim_uart_mark();
  sim_run_ms(1100);
  return uart_value(m, "dB=");
}
static void mode(char c) { char b[2] = { c, 0 }; uart_send(b); sim_run_ms(20); }

struct pt { double f, want; int bound; };        /* bound: pass if dB < want */
static void sweep(char c, const char *name, const struct pt *p, int n) {
  char title[64];
  snprintf(title, sizeof title, "%s", name);
  section(title);
  mode(c);
  for (int k = 0; k < n; k++) {
    double g = gain_at(p[k].f);
    if (p[k].bound) expect(g < p[k].want, "%5.0f Hz  %7.2f dB  (stop band, below %.0f)", p[k].f, g, p[k].want);
    else expect(fabs(g - p[k].want) < 0.25, "%5.0f Hz  %7.2f dB  (design %.2f)", p[k].f, g, p[k].want);
  }
}

int main(int argc, char **argv) {
  if (argc < 2) { fprintf(stderr, "usage: %s dsp_filter_lab.elf\n", argv[0]); return 2; }
  sim_load(argv[1]);
  adc_wave(wave);
  pin_drive(2, 1);
  sim_run_ms(200);

  const struct pt by[] = { { 50, 0, 0 }, { 400, 0, 0 } };
  sweep('0', "BYPASS", by, 2);

  const struct pt fir[] = { { 10, -0.00, 0 }, { 50, -0.10, 0 }, { 100, -6.05, 0 }, { 200, -45, 1 }, { 300, -45, 1 }, { 400, -45, 1 } };
  sweep('1', "FIR 31 taps, Hamming, fc 100 Hz", fir, 6);

  const struct pt nt[] = { { 10, -0.00, 0 }, { 25, -0.02, 0 }, { 45, -0.86, 0 }, { 50, -35, 1 }, { 100, -0.02, 0 } };
  sweep('2', "NOTCH 50 Hz, Q 10", nt, 5);

  const struct pt lp[] = { { 10, 0.00, 0 }, { 50, -0.01, 0 }, { 100, -3.01, 0 }, { 200, -27.97, 0 }, { 400, -45, 1 } };
  sweep('3', "LPF Butterworth 4th order 100 Hz", lp, 5);

  const struct pt ma[] = { { 10, -0.58, 0 }, { 25, -3.92, 0 }, { 50, -40, 1 }, { 150, -40, 1 } };
  sweep('4', "MA 20 points", ma, 4);

  section("aliasing: there is no anti-alias filter in software");
  mode('1');
  {
    double g = gain_at(900);
    expect(fabs(g - (-6.05)) < 0.3, "900 Hz into the FIR: %.2f dB, the same as 100 Hz (900 aliases to 100)", g);
  }
  mode('2');
  {
    double g = gain_at(950);
    expect(g < -35, "950 Hz into the notch: %.2f dB, removed as if it were 50 Hz", g);
  }

  section("CPU budget (16000 cycles per sample)");
  {
    size_t m;
    const char *names[] = { "FIR", "NOTCH", "LPF", "MA" };
    for (int k = 1; k <= 4; k++) {
      mode('0' + k);
      freq = 50;
      sim_run_ms(1100);
      m = sim_uart_mark();
      sim_run_ms(1100);
      double c = uart_value(m, "isr_cycles=");
      expect(c > 0 && c < 8000, "%-5s worst ISR %4.0f cycles (%.0f %% of the sample period)", names[k - 1], c, 100 * c / 16000);
    }
  }

  return sim_finish();
}
