/*
 * ============================================================================
 *  Under-frequency load shedding relay with ROCOF       projects/21
 *  (ANSI 81U / 81R / 81O)
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 1.0.0
 *
 *  When a big generator trips, frequency falls. If it falls far enough the
 *  remaining units trip too and the grid collapses. This relay sheds feeders
 *  in stages to stop the fall, and puts them back one at a time afterwards.
 *
 *  Measurement
 *    D2 (INT0): square wave from a zero-crossing detector on the bus PT.
 *    Each rising edge is time-stamped with Timer1 (0.5 us ticks + overflow
 *    count). Frequency = 5 periods averaged (100 ms window, refreshed
 *    every cycle). ROCOF = least-squares slope of the last 10 frequency
 *    values (200 ms), which rejects the noise a two-point difference has.
 *    A0: bus voltage (rectified, 230 V = 2.30 V) for under-voltage blocking.
 *  Stages (example settings, change in STAGES[])
 *    1  49.0 Hz  200 ms        3  48.4 Hz  200 ms
 *    2  48.7 Hz  200 ms        4  48.0 Hz  100 ms
 *    Anticipatory (81R): f < 49.5 Hz and df/dt < -1.0 Hz/s for 100 ms
 *      sheds stages 1 and 2 at once, before 49.0 Hz is reached.
 *    81O: f > 51.5 Hz for 500 ms closes the over-frequency alarm output.
 *  Restoration
 *    f > 49.8 Hz and df/dt >= -0.05 Hz/s for 30 s, then one stage every 30 s,
 *    last shed first. Any new fall stops it.
 *  Blocking
 *    Bus voltage < 70 %: no shedding (a nearby fault distorts zero crossings)
 *    No zero crossing for 100 ms (loss of signal): no shedding, LOS alarm
 *  Outputs: D4..D7 stage 1..4 trip relays, D8 81O alarm, D9 LOS / block,
 *    D13 heartbeat. Serial 115200: FREQ line every 200 ms, SHED / RESTORE.
 * ============================================================================
 */
#include <math.h>

#ifndef TIME_SCALE_PERCENT
#define TIME_SCALE_PERCENT 100
#endif

const uint8_t PIN_ZC = 2, PIN_OF = 8, PIN_BLOCK = 9, PIN_LED = 13;
const uint8_t STAGE_PIN[4] = { 4, 5, 6, 7 };
struct Stage { float f; uint16_t delayMs; };
const Stage STAGES[4] = { { 49.0, 200 }, { 48.7, 200 }, { 48.4, 200 }, { 48.0, 100 } };
const float ROCOF_F = 49.5, ROCOF_SLOPE = -1.0;   // anticipatory stage
const uint16_t ROCOF_MS = 100;
const float F_OVER = 51.5, F_RESTORE = 49.8;
const uint32_t RESTORE_MS = 30000UL;
const float V_BLOCK = 0.70 * 230.0;

static uint32_t scaled(uint32_t ms) { return ms * TIME_SCALE_PERCENT / 100; }

// ---------------------------------------------------------------- capture
volatile uint16_t ovf = 0;
volatile uint32_t lastEdge = 0;
volatile uint32_t periods[8];                    // ticks of the last 8 periods
volatile uint8_t pHead = 0, pCount = 0;
volatile uint8_t newCycle = 0;
volatile uint32_t edgeMs = 0;

ISR(TIMER1_OVF_vect) { ovf++; }

void zcIsr() {
  uint16_t lo = TCNT1;
  uint16_t hi = ovf;
  if ((TIFR1 & _BV(TOV1)) && lo < 0x8000) hi++;  // overflow pending, not yet counted
  uint32_t t = ((uint32_t)hi << 16) | lo;
  uint32_t p = t - lastEdge;
  lastEdge = t;
  if (p > 2 * 18000UL && p < 2 * 23000UL) {      // 43.5 .. 55.5 Hz in 0.5 us ticks
    periods[pHead] = p;
    pHead = (pHead + 1) & 7;
    if (pCount < 8) pCount++;
    newCycle = 1;
  }
  edgeMs = millis();
}

// ---------------------------------------------------------------- state
float freq = 50.0, rocof = 0.0, vbus = 230;
float fHist[10];
uint8_t fHistN = 0;
bool shed[4] = { false, false, false, false };
uint8_t shedOrder[4], shedCount = 0;
uint32_t below[4] = { 0, 0, 0, 0 }, rocofSince = 0, overSince = 0;
uint32_t restoreSince = 0, lastRestore = 0, tReport = 0, tStart = 0;
bool blocked = false, los = false;

float measureFreq() {                            // 5-period average
  uint32_t sum = 0;
  noInterrupts();
  for (uint8_t k = 0; k < 5; k++) sum += periods[(pHead - 1 - k) & 7];
  interrupts();
  return 5.0 * 2000000.0 / sum;
}

// least-squares slope of the last 10 values, one per cycle (20 ms apart)
float slope() {
  if (fHistN < 10) return 0;
  float sx = 0, sy = 0, sxy = 0, sxx = 0;
  for (uint8_t k = 0; k < 10; k++) {
    float x = k * (1.0 / freq), y = fHist[k];
    sx += x; sy += y; sxy += x * y; sxx += x * x;
  }
  return (10 * sxy - sx * sy) / (10 * sxx - sx * sx);
}

void doShed(uint8_t s, const char *why) {
  if (shed[s]) return;
  shed[s] = true;
  shedOrder[shedCount++] = s;
  digitalWrite(STAGE_PIN[s], HIGH);
  restoreSince = 0;
  Serial.print(F("SHED,stage=")); Serial.print(s + 1);
  Serial.print(F(",f=")); Serial.print(freq, 3);
  Serial.print(F(",rocof=")); Serial.print(rocof, 2);
  Serial.print(F(",by=")); Serial.print(why);
  Serial.print(F(",t=")); Serial.println((millis() - tStart) / 1000.0, 3);
}

void restoreOne() {
  if (!shedCount) return;
  uint8_t s = shedOrder[--shedCount];
  shed[s] = false;
  digitalWrite(STAGE_PIN[s], LOW);
  Serial.print(F("RESTORE,stage=")); Serial.print(s + 1);
  Serial.print(F(",f=")); Serial.print(freq, 3);
  Serial.print(F(",t=")); Serial.println((millis() - tStart) / 1000.0, 3);
}

void setup() {
  Serial.begin(115200);
  for (uint8_t s = 0; s < 4; s++) pinMode(STAGE_PIN[s], OUTPUT);
  pinMode(PIN_OF, OUTPUT); pinMode(PIN_BLOCK, OUTPUT); pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_ZC, INPUT);
  TCCR1A = 0;
  TCCR1B = _BV(CS11);                            // normal mode, /8: 0.5 us
  TIMSK1 = _BV(TOIE1);
  attachInterrupt(digitalPinToInterrupt(PIN_ZC), zcIsr, RISING);
  Serial.println(F("Under-frequency load shedding relay 81U/81R/81O v1.0.0 (projects/21)"));
  tStart = tReport = millis();
}

void loop() {
  uint32_t now = millis();

  if (newCycle) {
    newCycle = 0;
    if (pCount >= 5) {
      freq = measureFreq();
      if (fHistN < 10) fHist[fHistN++] = freq;
      else { memmove(fHist, fHist + 1, 9 * sizeof(float)); fHist[9] = freq; }
      rocof = slope();
    }
  }
  vbus = analogRead(A0) * (5.0 / 1023.0) * 100.0;
  noInterrupts(); uint32_t e = edgeMs; interrupts();
  // signed: an edge stamped after 'now' was read must not wrap to 49 days
  los = (int32_t)(now - e) > 100;
  blocked = los || vbus < V_BLOCK || pCount < 5;
  digitalWrite(PIN_BLOCK, blocked);

  if (!blocked) {
    // definite-time stages
    for (uint8_t s = 0; s < 4; s++) {
      if (freq < STAGES[s].f) {
        if (!below[s]) below[s] = now;
        if (now - below[s] >= STAGES[s].delayMs) doShed(s, "81U");
      } else below[s] = 0;
    }
    // anticipatory ROCOF stage
    if (freq < ROCOF_F && rocof < ROCOF_SLOPE) {
      if (!rocofSince) rocofSince = now;
      if (now - rocofSince >= ROCOF_MS) { doShed(0, "81R"); doShed(1, "81R"); }
    } else rocofSince = 0;
    // over-frequency alarm
    if (freq > F_OVER) {
      if (!overSince) overSince = now;
      if (now - overSince >= 500 && !digitalRead(PIN_OF)) {
        digitalWrite(PIN_OF, HIGH);
        Serial.print(F("OVERFREQ,f=")); Serial.println(freq, 3);
      }
    } else { overSince = 0; digitalWrite(PIN_OF, LOW); }
    // restoration
    if (shedCount && freq > F_RESTORE && rocof >= -0.05) {
      if (!restoreSince) restoreSince = now;
      if (now - restoreSince >= scaled(RESTORE_MS) && now - lastRestore >= scaled(RESTORE_MS)) {
        restoreOne();
        lastRestore = now;
      }
    } else restoreSince = 0;
  } else {
    for (uint8_t s = 0; s < 4; s++) below[s] = 0;
    rocofSince = overSince = restoreSince = 0;
  }

  if (now - tReport >= 200) {
    tReport = now;
    Serial.print(F("FREQ,t=")); Serial.print((now - tStart) / 1000.0, 2);
    Serial.print(F(",f=")); Serial.print(freq, 3);
    Serial.print(F(",rocof=")); Serial.print(rocof, 3);
    Serial.print(F(",V=")); Serial.print(vbus, 0);
    Serial.print(F(",shed=")); for (uint8_t s = 0; s < 4; s++) Serial.print(shed[s]);
    Serial.print(F(",block=")); Serial.print(blocked);
    Serial.print(F(",los=")); Serial.println(los);
  }
  digitalWrite(PIN_LED, (now / 500) & 1);
}
