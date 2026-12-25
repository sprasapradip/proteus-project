/*
 * ============================================================================
 *  Series arc-fault detection (AFDD) baseline               projects/35
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 0.9.0 (research baseline)
 *
 *  A loose terminal or a cracked cable in house wiring arcs in series with
 *  the load. The current is lower than normal, so no MCB or RCD trips, and
 *  the arc starts a fire. An arc-fault detection device (IEC 62606) looks
 *  for the arc's signature in the current:
 *    shoulders   the arc only conducts once the supply voltage exceeds its
 *                arc voltage, so the current sits at zero around each zero
 *                crossing
 *    HF noise    broadband noise while the arc burns (1-20 MHz in real
 *                devices; here the output of an analog band-pass and
 *                envelope detector, on A1)
 *    randomness  the arc re-strikes differently every half cycle, so its
 *                current area and shoulder length jump around
 *  Dimmers have shoulders, motors have HF noise, switch-mode supplies have
 *  long flat stretches. Only an arc has all three.
 *
 *  Measurement
 *    A0 current, 60 mV/A on a 2.5 V bias; A1 HF envelope (mV)
 *    12.8 kHz alternating: 64 current samples per half cycle.
 *    Half cycles are split by polarity with hysteresis (8 % of the last
 *    peak, at least 0.3 A); per half cycle: flat samples (|i| below that
 *    threshold), area, rms, mean HF.
 *  Decision
 *    arcing half cycle: flat >= 7 samples (about 1 ms), HF >= 300 mV, and
 *      (area changed by more than 4 % or flat by 2 samples or more from the
 *      previous half cycle)
 *    trip: 8 arcing half cycles within the IEC 62606 limit for the current:
 *      2.5 A 1 s, 5 A 0.5 s, 10 A 0.25 s, 16 A 0.15 s, 32 A 0.12 s
 *  D7 trip (latched), D2 reset. Serial 115200: AFD status every second.
 * ============================================================================
 */
#include <math.h>

const float A_PER_COUNT = (5.0 / 1024.0) / 0.060;
const uint8_t FLAT_MIN = 7;
const uint16_t HF_MIN = 300;                       // mV
const uint8_t N_ARC = 8;

struct Half { uint8_t n, flat; uint16_t peak; uint32_t area, ssq; uint32_t hf; };
volatile Half ring[8];
volatile uint8_t wr = 0, rd = 0;
volatile uint8_t ch = 0;
volatile int8_t pol = 0;
volatile uint16_t thr = 6;                         // counts
volatile Half cur;

ISR(TIMER1_COMPA_vect) {
  int16_t raw = ADC;
  uint8_t c = ch;
  ch ^= 1;
  ADMUX = (ADMUX & 0xF0) | ch;
  ADCSRA |= _BV(ADSC);
  if (c == 1) { cur.hf += (uint32_t)raw; return; }

  int16_t x = raw - 512;
  uint16_t a = x < 0 ? -x : x;
  int8_t np = pol;
  if (x > (int16_t)thr) np = 1;
  else if (x < -(int16_t)thr) np = -1;
  if (np != pol && pol != 0) {                     // a new half cycle starts
    uint8_t nx = (wr + 1) & 7;
    if (nx != rd) {
      ring[wr].n = cur.n; ring[wr].flat = cur.flat; ring[wr].peak = cur.peak;
      ring[wr].area = cur.area; ring[wr].ssq = cur.ssq; ring[wr].hf = cur.hf;
      wr = nx;
    }
    uint16_t t = cur.peak / 12;                    // about 8 %
    thr = t < 4 ? 4 : t;                           // 0.3 A minimum
    cur.n = 0; cur.flat = 0; cur.peak = 0; cur.area = 0; cur.ssq = 0; cur.hf = 0;
  }
  pol = np;
  if (cur.n < 255) cur.n++;
  if (a <= thr && cur.flat < 255) cur.flat++;
  if (a > cur.peak) cur.peak = a;
  cur.area += a;
  cur.ssq += (uint32_t)a * a;
}

// ---------------------------------------------------------------- decision
uint32_t arcT[N_ARC];                              // times of the last arcing half cycles (ms)
uint8_t arcI = 0;
float prevArea = 0, irms = 0;
uint8_t prevFlat = 0;
bool tripped = false;
uint32_t nHalf = 0, nArc = 0, tRep = 0, firstArc = 0;
float lastHf = 0; uint8_t lastFlat = 0;

float tripWindow(float i) {                        // IEC 62606 limits, log-interpolated
  const float I[5] = { 2.5, 5, 10, 16, 32 }, T[5] = { 1.0, 0.5, 0.25, 0.15, 0.12 };
  if (i <= I[0]) return T[0];
  for (uint8_t k = 0; k < 4; k++)
    if (i <= I[k + 1]) {
      float f = log(i / I[k]) / log(I[k + 1] / I[k]);
      return T[k] * pow(T[k + 1] / T[k], f);
    }
  return T[4];
}

void halfCycle(const Half &h, uint32_t now) {
  nHalf++;
  if (h.n < 40 || h.n > 90) return;                // not a mains half cycle
  float area = h.area;
  irms = sqrt((float)h.ssq / h.n) * A_PER_COUNT;
  float hf = (float)h.hf / h.n * (5000.0 / 1024.0);
  bool random_ = prevArea > 0 && (fabs(area - prevArea) / area > 0.04 || abs((int)h.flat - (int)prevFlat) >= 2);
  bool arcing = h.flat >= FLAT_MIN && hf >= HF_MIN && random_ && irms > 0.5;
  prevArea = area; prevFlat = h.flat;
  lastHf = hf; lastFlat = h.flat;
  if (!arcing || tripped) return;
  nArc++;
  if (!firstArc) firstArc = now;
  arcT[arcI] = now;
  arcI = (arcI + 1) % N_ARC;
  // the oldest of the last N_ARC arcing half cycles
  uint32_t oldest = arcT[arcI];
  float win = tripWindow(irms) * 1000;
  if (oldest && now - oldest <= win) {
    tripped = true;
    digitalWrite(7, HIGH);
    Serial.print(F("TRIP,Irms=")); Serial.print(irms, 2);
    Serial.print(F(",window_s=")); Serial.print(win / 1000, 3);
    Serial.print(F(",8 arcing half cycles in ")); Serial.print((now - oldest) / 1000.0, 3);
    Serial.print(F(" s,flat=")); Serial.print(h.flat);
    Serial.print(F(",hf=")); Serial.println(hf, 0);
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(7, OUTPUT); pinMode(2, INPUT_PULLUP);
  ADMUX = _BV(REFS0);
  ADCSRA = _BV(ADEN) | _BV(ADPS2);                 // /16: 13 us per conversion
  ADCSRA |= _BV(ADSC);
  TCCR1A = 0; TCCR1B = _BV(WGM12) | _BV(CS10);
  OCR1A = 16000000 / 12800 - 1;
  TIMSK1 = _BV(OCIE1A);
  Serial.println(F("AFDD baseline v0.9.0 (projects/35): shoulders + HF + randomness, IEC 62606 windows"));
  tRep = millis();
}

void loop() {
  while (rd != wr) {
    Half h;
    noInterrupts();
    h.n = ring[rd].n; h.flat = ring[rd].flat; h.peak = ring[rd].peak;
    h.area = ring[rd].area; h.ssq = ring[rd].ssq; h.hf = ring[rd].hf;
    rd = (rd + 1) & 7;
    interrupts();
    halfCycle(h, millis());
  }
  if (tripped && !digitalRead(2)) {
    tripped = false; digitalWrite(7, LOW);
    memset(arcT, 0, sizeof arcT); firstArc = 0;
    Serial.println(F("RESET"));
  }
  if (millis() - tRep >= 1000) {
    tRep = millis();
    Serial.print(F("AFD,Irms=")); Serial.print(irms, 2);
    Serial.print(F(",flat=")); Serial.print(lastFlat);
    Serial.print(F(",hf=")); Serial.print(lastHf, 0);
    Serial.print(F(",arcing_half_cycles=")); Serial.print(nArc);
    Serial.print(F(",trip=")); Serial.println(tripped);
  }
}
