/*
 * ============================================================================
 *  11 kV feeder fault locator, single-ended impedance      projects/32
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 0.9.0 (research baseline)
 *
 *  Where on a 20 km radial 11 kV feeder is the fault? From the substation
 *  end only (one PT, one CT), the way a numerical feeder relay estimates it
 *  for the line crew. Positive-sequence loop (three-phase faults); the same
 *  code serves a phase-earth loop with V and I + k0 I0.
 *
 *  Feeder: ACSR Dog, z1 = 0.27 + j0.36 ohm/km (primary). Main line 20 km,
 *  lateral A tees off at 6 km (5 km long), lateral B at 12 km (4 km).
 *  Measurement (scaled to primary in firmware)
 *    A0 phase voltage: 6350 V = 1.0 V rms on the 2.5 V bias
 *    A1 phase current: 3000 A = 1.0 V rms
 *    32 samples per cycle per channel, sliding DFTs, I rotated back pi/32.
 *  Methods, with V, I during the fault and Ipre before it, dI = I - Ipre
 *    Reactance:  d = Im(V / I) / x1
 *    Takagi:     d = Im(V conj(dI)) / Im(z1 I conj(dI))
 *      (the fault resistance drops out if the fault current is in phase
 *       with dI, i.e. if the network on both sides of the fault has the
 *       same impedance angle; on a radial feeder with load it doesn't)
 *    Load-compensated (iterative): the load beyond the fault is estimated
 *      from the pre-fault apparent impedance, Zload = Vpre/Ipre - L z1,
 *      lumped at the feeder end. For a trial d, the current into the
 *      remote side is (V - d z1 I) / ((L - d) z1 + Zload), so the fault
 *      current is IF = I - that; then d = Im(V conj(IF)) / Im(z1 I conj(IF)).
 *      Starting from Takagi, 6 iterations. Exact if the load really is
 *      lumped at the end, which it isn't on a real feeder.
 *  Then every point on the feeder at that electrical distance is listed:
 *    a radial feeder with laterals gives one candidate per branch.
 *  Fault detector: |I| > 200 A and more than twice the value 2 cycles ago.
 *    A fault through a few tens of ohms at the far end draws less than
 *    that: high-impedance faults need other detectors (open problem).
 *  Serial 115200: FAULT line with both estimates and the candidates.
 * ============================================================================
 */
#include <math.h>

const uint8_t N = 32;
const float V_PER_COUNT = 6350.0 * (5.0 / 1024.0);
const float A_PER_COUNT = 3000.0 * (5.0 / 1024.0);
const float R1 = 0.27, X1 = 0.36;                  // ohm/km
const float L_KM = 20.0;                           // main line length
const float I_PICKUP = 200.0;
struct Section { const char *name; float tee_km, len_km; };
const Section FEEDER[] = { { "main", 0, 20 }, { "lateral A", 6, 5 }, { "lateral B", 12, 4 } };
const uint8_t N_SEC = 3;

int16_t cosT[N], sinT[N];
volatile int16_t bufV[N], bufI[N];
volatile int32_t reV, imV, reI, imI;
volatile uint8_t idx = 0, ch = 0;

ISR(TIMER1_COMPA_vect) {
  int16_t raw = ADC;
  ADMUX = (ADMUX & 0xF0) | (ch ? 0 : 1);
  ADCSRA |= _BV(ADSC);
  int16_t x = raw - 512;
  if (ch == 0) {
    int16_t d = x - bufV[idx]; bufV[idx] = x;
    reV += (int32_t)d * cosT[idx]; imV += (int32_t)d * sinT[idx];
  } else {
    int16_t d = x - bufI[idx]; bufI[idx] = x;
    reI += (int32_t)d * cosT[idx]; imI += (int32_t)d * sinT[idx];
    if (++idx >= N) idx = 0;
  }
  ch ^= 1;
}

struct Cx { float r, i; };
static Cx cmul(Cx a, Cx b) { return { a.r * b.r - a.i * b.i, a.r * b.i + a.i * b.r }; }
static Cx conj_(Cx a) { return { a.r, -a.i }; }
static Cx csub(Cx a, Cx b) { return { a.r - b.r, a.i - b.i }; }
static float cabs_(Cx a) { return sqrt(a.r * a.r + a.i * a.i); }
static Cx cdiv(Cx a, Cx b) { float d = b.r * b.r + b.i * b.i; return { (a.r * b.r + a.i * b.i) / d, (a.i * b.r - a.r * b.i) / d }; }
static Cx cscale(Cx a, float k) { return { a.r * k, a.i * k }; }
static Cx cadd(Cx a, Cx b) { return { a.r + b.r, a.i + b.i }; }
static float takagiLike(Cx v, Cx i, Cx ref, Cx z1) {
  Cx num = cmul(v, conj_(ref));
  Cx den = cmul(cmul(z1, i), conj_(ref));
  return num.i / den.i;
}

struct Snap { Cx v, i; };
Snap hist[16];                                     // every 5 ms: 80 ms
uint8_t hIdx = 0, hN = 0;
bool faultSeen = false;
uint32_t tDetect = 0, tEval = 0, tRep = 0, tStart = 0;
Snap pre;

Snap measure() {
  noInterrupts();
  int32_t a = reV, b = imV, c = reI, d = imI;
  interrupts();
  const float k = 2.0 / N / M_SQRT2 / 16384.0;
  Snap s;
  s.v = { a * k * V_PER_COUNT, b * k * V_PER_COUNT };
  Cx i0 = { c * k * A_PER_COUNT, d * k * A_PER_COUNT };
  float rot = -M_PI / N;
  s.i = { i0.r * cos(rot) - i0.i * sin(rot), i0.r * sin(rot) + i0.i * cos(rot) };
  return s;
}

void locate(const Snap &f) {
  Cx z1 = { R1, X1 };
  Cx di = csub(f.i, pre.i);
  // reactance method
  float d2 = f.i.r * f.i.r + f.i.i * f.i.i;
  Cx z = { (f.v.r * f.i.r + f.v.i * f.i.i) / d2, (f.v.i * f.i.r - f.v.r * f.i.i) / d2 };
  float dX = z.i / X1;
  // Takagi
  float dT = takagiLike(f.v, f.i, di, z1);
  // load-compensated, iterative
  Cx zload = csub(cdiv(pre.v, pre.i), cscale(z1, L_KM));
  float dC = dT;
  for (uint8_t it = 0; it < 6; it++) {
    float dd = constrain(dC, 0.0f, L_KM);
    Cx zrem = cadd(cscale(z1, L_KM - dd), zload);
    Cx iRem = cdiv(csub(f.v, cscale(cmul(z1, f.i), dd)), zrem);
    Cx iF = csub(f.i, iRem);
    dC = takagiLike(f.v, f.i, iF, z1);
  }
  Serial.print(F("FAULT,I=")); Serial.print(cabs_(f.i), 0);
  Serial.print(F(",Ipre=")); Serial.print(cabs_(pre.i), 0);
  Serial.print(F(",R=")); Serial.print(z.r, 2);
  Serial.print(F(",X=")); Serial.print(z.i, 2);
  Serial.print(F(",reactance_km=")); Serial.print(dX, 2);
  Serial.print(F(",takagi_km=")); Serial.print(dT, 2);
  Serial.print(F(",comp_km=")); Serial.print(dC, 2);
  // candidates at the load-compensated distance
  Serial.print(F(",candidates="));
  bool any = false;
  for (uint8_t s = 0; s < N_SEC; s++) {
    float along = dC - FEEDER[s].tee_km;
    if (along >= 0 && along <= FEEDER[s].len_km + 0.3) {
      if (any) Serial.print('|');
      Serial.print(FEEDER[s].name); Serial.print(' '); Serial.print(along, 1); Serial.print(F(" km"));
      if (s) Serial.print(F(" past the tee"));
      any = true;
    }
  }
  if (!any) Serial.print(F("beyond the feeder"));
  Serial.println();
}

void setup() {
  Serial.begin(115200);
  for (uint8_t n = 0; n < N; n++) {
    cosT[n] = (int16_t)(16384.0 * cos(2 * M_PI * n / N));
    sinT[n] = (int16_t)(-16384.0 * sin(2 * M_PI * n / N));
  }
  ADMUX = _BV(REFS0);
  ADCSRA = _BV(ADEN) | _BV(ADPS2) | _BV(ADPS1);
  ADCSRA |= _BV(ADSC);
  TCCR1A = 0; TCCR1B = _BV(WGM12) | _BV(CS10);
  OCR1A = 16000000 / 3200 - 1;
  TIMSK1 = _BV(OCIE1A);
  Serial.println(F("Feeder fault locator v0.9.0 (projects/32): reactance, Takagi, load-compensated; 11 kV, 20 km + 2 laterals"));
  tStart = tEval = tRep = millis();
}

void loop() {
  uint32_t now = millis();
  if (now - tEval < 5) return;
  tEval = now;
  if (now - tStart < 100) return;
  Snap s = measure();
  float im = cabs_(s.i);
  if (!faultSeen) {
    float old = hN >= 8 ? cabs_(hist[(hIdx + 16 - 8) % 16].i) : im;
    if (hN >= 12 && im > I_PICKUP && im > 2 * old) {
      faultSeen = true; tDetect = now;
      pre = hist[(hIdx + 16 - 12) % 16];            // 60 ms before: clean load
    } else {
      hist[hIdx] = s; hIdx = (hIdx + 1) % 16; if (hN < 16) hN++;
    }
  } else if (tDetect && now - tDetect >= 40) {      // window full of fault
    locate(s);
    tDetect = 0;
  } else if (!tDetect && im < I_PICKUP) {          // cleared: re-arm
    faultSeen = false; hN = 0;
    Serial.println(F("CLEARED"));
  }
  if (now - tRep >= 1000 && !faultSeen) {
    tRep = now;
    Serial.print(F("LOAD,V=")); Serial.print(cabs_(s.v), 0);
    Serial.print(F(",I=")); Serial.println(im, 1);
  }
}
