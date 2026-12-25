/*
 * ============================================================================
 *  Motor protection relay (ANSI 49 / 46 / 50LR / 37 / 66)   projects/26
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 1.0.0
 *
 *  For a 400 V, 11 kW induction motor (full-load current FLC = 20 A), the
 *  kind that runs a borewell or a mill. CT 30/5 A on all three phases.
 *
 *  Measurement
 *    A0, A1, A2: phase currents. Burden sized so 8 x FLC just fits:
 *      FLC = 212 mV rms at the ADC (about 61 counts peak).
 *    4800 conversions/s, cycling the three channels: 32 samples per cycle
 *    each. Sliding DFT (exact, integer) gives each phase's phasor. Channel k
 *    is sampled k ticks after channel 0 (1/3 of its sample period), so its
 *    phasor is rotated back by 2 pi k / (3 N).
 *    Symmetrical components (a = 1 at 120 deg):
 *      I1 = (Ia + a Ib + a^2 Ic) / 3      I2 = (Ia + a^2 Ib + a Ic) / 3
 *  Elements
 *    49  thermal (IEC 60255-149): heating with the equivalent current
 *        Ieq^2 = I1^2 + K2 I2^2 (K2 = 6: negative sequence heats the rotor),
 *        theta' = (Ieq^2 / (k FLC)^2 - theta) / tau, k = 1.05, trip at 1.
 *        tau = 600 s running, 3 x tau when stopped (no fan cooling).
 *        Cold trip time: t = tau ln(I^2 / (I^2 - (k FLC)^2))
 *        Alarm at 95 %, restart inhibited after a trip until theta < 50 %.
 *    46  negative sequence: I2/I1 > 20 % for 2 s, or > 40 % (phase loss)
 *        for 1 s
 *    48/50LR  start longer than 10 s (I > 1.1 FLC), or a running stall
 *        (I > 3 FLC for 2 s after the start)
 *    37  undercurrent 0.1..0.3 FLC for 5 s while running (dry pump)
 *    66  more than 3 starts in 60 minutes: next start inhibited
 *  Outputs: D7 trip (contactor interlock, latched), D8 thermal alarm,
 *    D9 start inhibit, D2 reset button. Serial 115200 status every second.
 * ============================================================================
 */
#include <math.h>

#ifndef TAU_H_S
#define TAU_H_S 600.0           // thermal time constant, running (s)
#endif
#ifndef START_WINDOW_S
#define START_WINDOW_S 3600UL   // starts-per-hour window (s)
#endif

const uint8_t N = 32;
const float FLC = 20.0;                            // motor full-load current, A
const float A_PER_COUNT = FLC / (0.212 / (5.0 / 1024.0));   // primary A per count
const float K_FACTOR = 1.05, K2 = 6.0;
const uint8_t PIN_TRIP = 7, PIN_ALARM = 8, PIN_INHIBIT = 9, PIN_RESET = 2;

// ---------------------------------------------------------------- sampling
int16_t cosT[N], sinT[N];
volatile int16_t buf[3][N];
volatile int32_t re[3], im[3];
volatile uint8_t idx = 0, ch = 0;
const int16_t OFF = 512;

ISR(TIMER1_COMPA_vect) {
  int16_t raw = ADC;
  uint8_t c = ch;
  ch = (ch + 1) % 3;
  ADMUX = (ADMUX & 0xF0) | ch;
  ADCSRA |= _BV(ADSC);
  int16_t x = raw - OFF, d = x - buf[c][idx];
  buf[c][idx] = x;
  re[c] += (int32_t)d * cosT[idx];
  im[c] += (int32_t)d * sinT[idx];
  if (c == 2 && ++idx >= N) idx = 0;
}

// ---------------------------------------------------------------- state
float ia, ib, ic, i1, i2, unb, theta = 0;
enum St : uint8_t { STOPPED, STARTING, RUNNING, TRIPPED };
const char *const ST_NAME[] = { "STOPPED", "STARTING", "RUNNING", "TRIPPED" };
St st = STOPPED;
uint32_t tState = 0, t46 = 0, tStall = 0, tUnder = 0, tEval = 0, tRep = 0, tStart0 = 0;
uint32_t starts[4] = { 0, 0, 0, 0 };
uint8_t nStarts = 0;
char tripWhy[24] = "";
bool inhibit = false;

void phasors(float *mag, float *pr, float *pi) {
  noInterrupts();
  int32_t r[3] = { re[0], re[1], re[2] }, j[3] = { im[0], im[1], im[2] };
  interrupts();
  for (uint8_t k = 0; k < 3; k++) {
    float a = r[k] / 16384.0 * 2.0 / N / M_SQRT2 * A_PER_COUNT;   // rms phasor
    float b = j[k] / 16384.0 * 2.0 / N / M_SQRT2 * A_PER_COUNT;
    float rot = -2.0 * M_PI * k / (3.0 * N);       // channel k sampled k ticks later
    pr[k] = a * cos(rot) - b * sin(rot);
    pi[k] = a * sin(rot) + b * cos(rot);
    mag[k] = sqrt(pr[k] * pr[k] + pi[k] * pi[k]);
  }
}

void trip(const char *why) {
  if (st == TRIPPED) return;
  st = TRIPPED;
  tState = millis();
  strncpy(tripWhy, why, sizeof tripWhy - 1);
  digitalWrite(PIN_TRIP, HIGH);
  Serial.print(F("TRIP,")); Serial.print(why);
  Serial.print(F(",Ia=")); Serial.print(ia, 1);
  Serial.print(F(",I2/I1=")); Serial.print(unb, 1);
  Serial.print(F(",theta=")); Serial.print(theta * 100, 1);
  Serial.print(F(",t=")); Serial.println((millis() - tStart0) / 1000.0, 2);
}

void evaluate(float dt, uint32_t now) {
  float mag[3], pr[3], pi[3];
  phasors(mag, pr, pi);
  ia = mag[0]; ib = mag[1]; ic = mag[2];
  // a = -0.5 + j 0.866, a^2 = -0.5 - j 0.866
  const float c = -0.5, s = 0.8660254;
  float bR = pr[1], bI = pi[1], cR = pr[2], cI = pi[2];
  float i1r = (pr[0] + (c * bR - s * bI) + (c * cR + s * cI)) / 3;
  float i1i = (pi[0] + (s * bR + c * bI) + (-s * cR + c * cI)) / 3;
  float i2r = (pr[0] + (c * bR + s * bI) + (c * cR - s * cI)) / 3;
  float i2i = (pi[0] + (-s * bR + c * bI) + (s * cR + c * cI)) / 3;
  i1 = sqrt(i1r * i1r + i1i * i1i);
  i2 = sqrt(i2r * i2r + i2i * i2i);
  unb = i1 > 0.1 * FLC ? 100.0 * i2 / i1 : 0;
  float imax = max(ia, max(ib, ic));

  // 49 thermal: always integrated, heating or cooling
  float ieq2 = i1 * i1 + K2 * i2 * i2;
  float tau = (st == RUNNING || st == STARTING) ? TAU_H_S : 3 * TAU_H_S;
  theta += (ieq2 / sq(K_FACTOR * FLC) - theta) * dt / tau;
  if (theta < 0) theta = 0;

  switch (st) {
    case STOPPED:
      // Every rise from standstill is a start (and counts towards 66). The
      // DFT takes a cycle to follow the step, so whether it was a real start
      // is decided in STARTING, not on this first, still-rising reading.
      if (imax > 0.5 * FLC) {
        st = STARTING; tState = now;
        if (nStarts < 4) nStarts++;
        memmove(starts + 1, starts, 3 * sizeof(uint32_t));
        starts[0] = now;
        Serial.print(F("START,n_in_window=")); Serial.println(nStarts);
      }
      break;
    case STARTING:
      if (now - tState >= 100 && imax < 1.1 * FLC) {
        Serial.print(F("RUNNING,start_s=")); Serial.println((now - tState) / 1000.0, 2);
        st = RUNNING; tState = now;
      }
      else if (now - tState > 10000) trip("48 start too long");
      break;
    case RUNNING:
      if (imax < 0.05 * FLC) { st = STOPPED; tState = now; break; }
      if (imax > 3 * FLC) { if (!tStall) tStall = now; if (now - tStall >= 2000) trip("50LR stall"); }
      else tStall = 0;
      if (imax < 0.3 * FLC && imax > 0.1 * FLC) { if (!tUnder) tUnder = now; if (now - tUnder >= 5000) trip("37 undercurrent"); }
      else tUnder = 0;
      break;
    case TRIPPED:
      break;
  }
  if (st != STARTING && st != RUNNING) {
    // stopped or tripped: delay timers must not carry over. A stop makes the
    // three DFT windows see the step at slightly different moments, so
    // I2/I1 spikes for a few ms; a timer left running from that would make
    // the next start trip at once.
    t46 = tStall = tUnder = 0;
  } else {
    if (theta >= 1.0) trip("49 thermal");
    float lim = unb > 40 ? 1000 : 2000;
    if (unb > 20) { if (!t46) t46 = now; if (now - t46 >= lim) trip(unb > 40 ? "46 phase loss" : "46 unbalance"); }
    else t46 = 0;
  }
  // 66: count starts still inside the window
  uint8_t n = 0;
  for (uint8_t k = 0; k < 4; k++) if (starts[k] && now - starts[k] < START_WINDOW_S * 1000UL) n++;
  nStarts = n;
  inhibit = nStarts >= 3 || (st == TRIPPED && theta > 0.5);
  digitalWrite(PIN_INHIBIT, inhibit);
  digitalWrite(PIN_ALARM, theta > 0.95);
}

void setup() {
  Serial.begin(115200);
  for (uint8_t n = 0; n < N; n++) {
    cosT[n] = (int16_t)(16384.0 * cos(2 * M_PI * n / N));
    sinT[n] = (int16_t)(-16384.0 * sin(2 * M_PI * n / N));
  }
  pinMode(PIN_TRIP, OUTPUT); pinMode(PIN_ALARM, OUTPUT); pinMode(PIN_INHIBIT, OUTPUT);
  pinMode(PIN_RESET, INPUT_PULLUP);
  ADMUX = _BV(REFS0);
  ADCSRA = _BV(ADEN) | _BV(ADPS2) | _BV(ADPS0);    // /32: 26 us, fits 208 us
  ADCSRA |= _BV(ADSC);
  TCCR1A = 0; TCCR1B = _BV(WGM12) | _BV(CS10);
  OCR1A = 16000000 / 4800 - 1;                     // 4800 conversions/s
  TIMSK1 = _BV(OCIE1A);
  Serial.println(F("Motor protection relay 49/46/48/50LR/37/66 v1.0.0 (projects/26), FLC 20 A"));
  tStart0 = tEval = tRep = millis();
}

void loop() {
  uint32_t now = millis();
  // the first measuring window after reset holds junk (the first ADC result,
  // a half-filled DFT): start evaluating after 100 ms
  if (now - tEval >= 10) {
    float dt = (now - tEval) / 1000.0;
    tEval = now;
    if (now - tStart0 >= 100) evaluate(dt, now);
  }
  if (st == TRIPPED && !digitalRead(PIN_RESET)) {
    if (theta < 0.5) {
      st = STOPPED; digitalWrite(PIN_TRIP, LOW); t46 = tStall = tUnder = 0;
      Serial.println(F("RESET"));
    } else { Serial.print(F("RESET refused, theta=")); Serial.println(theta * 100, 1); delay(200); }
  }
  if (now - tRep >= 1000) {
    tRep = now;
    Serial.print(F("MPR,Ia=")); Serial.print(ia, 2);
    Serial.print(F(",Ib=")); Serial.print(ib, 2);
    Serial.print(F(",Ic=")); Serial.print(ic, 2);
    Serial.print(F(",I1=")); Serial.print(i1, 2);
    Serial.print(F(",I2=")); Serial.print(i2, 2);
    Serial.print(F(",unb=")); Serial.print(unb, 1);
    Serial.print(F(",theta=")); Serial.print(theta * 100, 1);
    Serial.print(F(",state=")); Serial.print(ST_NAME[st]);
    Serial.print(F(",inhibit=")); Serial.println(inhibit);
  }
}
