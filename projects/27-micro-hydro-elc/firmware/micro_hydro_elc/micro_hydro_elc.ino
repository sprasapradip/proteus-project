/*
 * ============================================================================
 *  Micro-hydro electronic load controller (ELC)          projects/27
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 1.0.0
 *
 *  A village micro-hydro (5 to 100 kW) usually has no speed governor: the
 *  turbine always makes the same power. The ELC keeps the frequency at
 *  50 Hz by sending whatever the village is not using into ballast heaters
 *  (often water heaters, so the surplus heats water for the village):
 *      P_turbine = P_consumers + P_ballast
 *
 *  Ballast control: triac phase-angle control
 *    D2 (INT0, both edges): zero-crossing detector on the generator output.
 *    Every zero crossing re-arms Timer1 (0.5 us ticks): the gate pulse (D9,
 *    200 us through an optocoupler MOC3021 to the BTA41 triac) fires alpha
 *    after the crossing. The power a resistor takes at firing angle alpha is
 *        P(alpha) / Pmax = 1 - alpha/pi + sin(2 alpha) / (2 pi)
 *    which is very non-linear. The controller works in power: it computes
 *    the ballast power it wants, then inverts this curve (lookup table with
 *    interpolation) for the firing angle, so the loop gain is the same at
 *    every load.
 *  Frequency
 *    Period between rising crossings (Timer1), averaged over 2 cycles,
 *    valid from 25 to 100 Hz.
 *  Control (every cycle, 20 ms)
 *    PI on f - 50 Hz in per unit of ballast power: Kp 0.3 /Hz, Ki 0.6 /Hz s,
 *    output 0..1, anti-windup by clamping the integral.
 *  Protection
 *    f > 53 Hz: ballast full on at once (load rejection, a big fault on the
 *      line): the turbine must never run away
 *    f < 47 Hz for 3 s: overload alarm (D8): the village is drawing more
 *      than the turbine makes; shed consumers
 *    no zero crossing for 100 ms: gate off, alarm
 *  Serial 115200: ELC line every 500 ms.
 * ============================================================================
 */
#include <math.h>

const uint8_t PIN_ZC = 2, PIN_GATE = 9, PIN_ALARM = 8, PIN_LED = 13;
const float F0 = 50.0, KP = 0.3, KI = 0.6;
const float F_DUMP = 53.0, F_LOW = 47.0;
const float ALPHA_MIN = 0.10, ALPHA_MAX = 3.04;   // rad: keep clear of the crossings

// ---------------------------------------------------------------- timing ISRs
volatile uint16_t ovf = 0;
volatile uint32_t lastRise = 0, period = 40000;  // ticks (0.5 us)
volatile uint32_t periods2[2] = { 40000, 40000 };
volatile uint8_t pIdx = 0, newCycle = 0;
volatile uint16_t alphaTicks = 0xFFFF;            // 0xFFFF = no firing
volatile uint8_t gateArmed = 0;
volatile uint32_t lastEdgeMs = 0;

ISR(TIMER1_OVF_vect) { ovf++; }

static inline uint32_t stamp() {
  uint16_t lo = TCNT1, hi = ovf;
  if ((TIFR1 & _BV(TOV1)) && lo < 0x8000) hi++;
  return ((uint32_t)hi << 16) | lo;
}

void zcIsr() {
  uint32_t t = stamp();
  if (PIND & _BV(PIN_ZC)) {                       // rising: a full period
    uint32_t p = t - lastRise;
    lastRise = t;
    // 25..100 Hz: the ELC must keep measuring during a runaway or an
    // overload, which is exactly when it matters most
    if (p > 20000UL && p < 80000UL) { periods2[pIdx] = p; pIdx ^= 1; newCycle = 1; }
  }
  lastEdgeMs = millis();
  // arm the gate pulse alpha after this crossing (each half cycle)
  if (alphaTicks != 0xFFFF) {
    OCR1A = (uint16_t)(TCNT1 + alphaTicks);
    TIFR1 = _BV(OCF1A);
    TIMSK1 |= _BV(OCIE1A);
    gateArmed = 1;
  }
}

ISR(TIMER1_COMPA_vect) {                          // fire
  if (gateArmed) {
    PORTB |= _BV(1);                              // D9 high
    OCR1B = OCR1A + 400;                          // 200 us pulse
    TIFR1 = _BV(OCF1B);
    TIMSK1 |= _BV(OCIE1B);
    gateArmed = 0;
  }
  TIMSK1 &= ~_BV(OCIE1A);
}

ISR(TIMER1_COMPB_vect) {                          // end of the gate pulse
  PORTB &= ~_BV(1);
  TIMSK1 &= ~_BV(OCIE1B);
}

// ---------------------------------------------------------------- power curve
// P(alpha)/Pmax for alpha = 0..pi in 32 steps; inverted by interpolation
float pTable[33];
void buildTable() {
  for (uint8_t k = 0; k <= 32; k++) {
    float a = M_PI * k / 32.0;
    pTable[k] = 1.0 - a / M_PI + sin(2 * a) / (2 * M_PI);
  }
}
float alphaFor(float p) {                         // p in 0..1 -> alpha (rad)
  if (p >= pTable[0]) return 0;
  if (p <= 0) return M_PI;
  for (uint8_t k = 1; k <= 32; k++) {
    if (pTable[k] <= p) {                         // the table falls with alpha
      float frac = (pTable[k - 1] - p) / (pTable[k - 1] - pTable[k]);
      return M_PI * (k - 1 + frac) / 32.0;
    }
  }
  return M_PI;
}

// ---------------------------------------------------------------- control
float freq = 50.0, demand = 0, integ = 0, alpha = M_PI;
uint32_t lowSince = 0, tRep = 0, tStart = 0;
bool alarm = false, dumping = false;

void setAlpha(float a) {
  alpha = a;
  uint16_t ticks;
  if (a >= ALPHA_MAX) ticks = 0xFFFF;             // ballast off
  else {
    if (a < ALPHA_MIN) a = ALPHA_MIN;
    float half = period / 2.0;                     // ticks per half cycle
    ticks = (uint16_t)(a / M_PI * half);
  }
  noInterrupts();
  alphaTicks = ticks;
  interrupts();
}

void control() {
  noInterrupts();
  uint32_t p = periods2[0] + periods2[1];
  interrupts();
  period = p / 2;
  freq = 2.0 * 2000000.0 / p;
  float e = freq - F0;                             // + = too fast: more ballast

  if (freq > F_DUMP) {                             // runaway: everything into the ballast
    if (!dumping) { Serial.print(F("DUMP,f=")); Serial.println(freq, 2); }
    dumping = true;
    integ = 1.0;
    demand = 1.0;
  } else {
    dumping = false;
    integ += KI * e * 0.020;
    integ = constrain(integ, -0.2f, 1.0f);
    demand = constrain(KP * e + integ, 0.0f, 1.0f);
  }
  setAlpha(alphaFor(demand));

  if (freq < F_LOW) {
    if (!lowSince) lowSince = millis();
    if (millis() - lowSince >= 3000 && !alarm) { alarm = true; Serial.print(F("OVERLOAD,f=")); Serial.println(freq, 2); }
  } else { lowSince = 0; alarm = false; }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_GATE, OUTPUT); pinMode(PIN_ALARM, OUTPUT); pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_ZC, INPUT);
  buildTable();
  TCCR1A = 0; TCCR1B = _BV(CS11);                 // normal, 0.5 us
  TIMSK1 = _BV(TOIE1);
  attachInterrupt(digitalPinToInterrupt(PIN_ZC), zcIsr, CHANGE);
  setAlpha(M_PI);
  Serial.println(F("Micro-hydro ELC v1.0.0 (projects/27)"));
  tStart = tRep = millis();
}

void loop() {
  uint32_t now = millis();
  if (newCycle) { newCycle = 0; control(); }
  noInterrupts(); uint32_t le = lastEdgeMs; interrupts();
  if ((int32_t)(now - le) > 100) {                // no generator voltage
    setAlpha(M_PI);
    alarm = true;
  }
  digitalWrite(PIN_ALARM, alarm);
  if (now - tRep >= 500) {
    tRep = now;
    Serial.print(F("ELC,t=")); Serial.print((now - tStart) / 1000.0, 1);
    Serial.print(F(",f=")); Serial.print(freq, 3);
    Serial.print(F(",ballast=")); Serial.print(demand * 100, 1);
    Serial.print(F(",alpha_deg=")); Serial.print(alpha * 180 / M_PI, 1);
    Serial.print(F(",alarm=")); Serial.println(alarm);
  }
  digitalWrite(PIN_LED, (now / 500) & 1);
}
