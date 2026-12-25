/*
 * ============================================================================
 *  Non-intrusive load monitoring (NILM), event-based       projects/31
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 0.9.0 (research baseline)
 *
 *  One meter at the service entrance tells which appliances in the house
 *  are on, from the changes in the total current (G. W. Hart, 1992).
 *
 *  Measurement
 *    A0 voltage (230 V = 1.0 V rms on the 2.5 V bias), A1 current (60 mV/A).
 *    3200 conversions/s alternating: 32 samples per cycle per channel.
 *    Sliding DFTs: V at k = 1, I at k = 1, 3, 5. The current is sampled one
 *    tick later than the voltage, so harmonic k is rotated back k pi / N.
 *    Per cycle: P, Q (fundamental) and the 3rd harmonic current as a phasor
 *    referred to the voltage (rotated by -3 theta_V), so it means the same
 *    thing every cycle: the current pulses of a capacitor-input rectifier
 *    (TV, laptop, phone charger) give a large I3 in phase with V^3 (0 deg).
 *  Events
 *    Steady state: the last 8 cycles' P within 8 W + 1 %. When the load
 *    becomes steady again after a change, the signature is the difference
 *    between the new and the previous steady state:
 *        (dP, dQ, dI3re, dI3im)
 *    An event needs |dP| or |dQ| above 25 W / var.
 *  Classification
 *    Nearest neighbour in a library of appliance signatures, each feature
 *    scaled by its own tolerance. A negative dP is matched as an appliance
 *    switching off. d < 2: match; two matches under 2: ambiguous; none:
 *    unknown. 'L<name>' on the serial port learns the last event as a new
 *    appliance (stored in EEPROM, up to 6).
 *  Output (115200): EVENT lines, and NILM status every 2 s with the
 *    appliances believed on and the power not explained by them.
 *
 *  This is a baseline. The README's "Open problems" lists what it cannot do.
 * ============================================================================
 */
#include <EEPROM.h>
#include <math.h>

const uint8_t N = 32;
const float V_PER_COUNT = 230.0 * (5.0 / 1024.0);
const float A_PER_COUNT = (1.0 / 0.060) * (5.0 / 1024.0);
const float EV_MIN = 25.0;

// ---------------------------------------------------------------- DFT
int16_t cosT[N], sinT[N];
volatile int16_t bufV[N], bufI[N];
volatile int32_t vr, vi, ir[3], ii[3];
volatile uint8_t idx = 0, ch = 0;
volatile uint8_t cycles = 0;
const uint8_t KH[3] = { 1, 3, 5 };

ISR(TIMER1_COMPA_vect) {
  int16_t raw = ADC;
  ADMUX = (ADMUX & 0xF0) | (ch ? 0 : 1);
  ADCSRA |= _BV(ADSC);
  int16_t x = raw - 512;
  if (ch == 0) {
    int16_t d = x - bufV[idx]; bufV[idx] = x;
    vr += (int32_t)d * cosT[idx]; vi += (int32_t)d * sinT[idx];
  } else {
    int16_t d = x - bufI[idx]; bufI[idx] = x;
    for (uint8_t h = 0; h < 3; h++) {
      uint8_t j = (uint8_t)(KH[h] * idx) & (N - 1);
      ir[h] += (int32_t)d * cosT[j]; ii[h] += (int32_t)d * sinT[j];
    }
    if (++idx >= N) { idx = 0; cycles++; }
  }
  ch ^= 1;
}

// ---------------------------------------------------------------- features
struct Feat { float p, q, h3r, h3i; };
Feat cyc[8];
uint8_t cIdx = 0, cN = 0;
Feat prevSteady, lastEvent;
bool haveSteady = false, inTransient = false, haveEvent = false;

void measure(Feat &f) {
  noInterrupts();
  int32_t a = vr, b = vi, r[3] = { ir[0], ir[1], ir[2] }, j[3] = { ii[0], ii[1], ii[2] };
  interrupts();
  const float k = 2.0 / N / M_SQRT2 / 16384.0;
  float Vr = a * k * V_PER_COUNT, Vi = b * k * V_PER_COUNT;
  float vm = sqrt(Vr * Vr + Vi * Vi);
  float th = atan2(Vi, Vr);
  float I[3][2];
  for (uint8_t h = 0; h < 3; h++) {
    float x = r[h] * k * A_PER_COUNT, y = j[h] * k * A_PER_COUNT;
    float rot = -M_PI * KH[h] / N;                 // I sampled one tick later
    I[h][0] = x * cos(rot) - y * sin(rot);
    I[h][1] = x * sin(rot) + y * cos(rot);
  }
  // S = V conj(I1)
  f.p = Vr * I[0][0] + Vi * I[0][1];
  f.q = Vi * I[0][0] - Vr * I[0][1];
  // I3 referred to the voltage: rotate by -3 theta_V
  float c3 = cos(-3 * th), s3 = sin(-3 * th);
  f.h3r = I[1][0] * c3 - I[1][1] * s3;
  f.h3i = I[1][0] * s3 + I[1][1] * c3;
  (void)vm;
}

// ---------------------------------------------------------------- library
struct App { char name[11]; float p, q, h3r, h3i; };
const uint8_t N_BUILTIN = 7, N_LEARN = 6;
App lib[N_BUILTIN + N_LEARN] = {
  { "kettle",   1500,    0,  0.00,  0.00 },
  { "heater",   2000,    0,  0.00,  0.00 },
  { "ricecook",  700,    0,  0.00,  0.00 },
  { "fridge",    120,   95,  0.05,  0.00 },
  { "pump",      750,  560,  0.08,  0.00 },
  { "tv",         90,  -15,  0.30,  0.00 },
  { "laptop",     60,  -10,  0.22,  0.00 },
};
uint8_t nLib = N_BUILTIN;
bool isOn[N_BUILTIN + N_LEARN];
float pOn[N_BUILTIN + N_LEARN];
float baseP = 0;
const int EE_MAGIC = 0, EE_COUNT = 1, EE_LIB = 2;

float dist(const App &a, const Feat &d, float sign) {
  float sp = max(20.0f, 0.06f * fabs(a.p)), sq = max(20.0f, 0.10f * fabs(a.p));
  float sh = max(0.04f, 0.15f * sqrt(a.h3r * a.h3r + a.h3i * a.h3i));
  float e1 = (sign * d.p - a.p) / sp, e2 = (sign * d.q - a.q) / sq;
  float e3 = (sign * d.h3r - a.h3r) / sh, e4 = (sign * d.h3i - a.h3i) / sh;
  return sqrt(e1 * e1 + e2 * e2 + e3 * e3 + e4 * e4);
}

void classify(const Feat &d, float t) {
  float sign = d.p >= 0 ? 1 : -1;
  int8_t best = -1, second = -1;
  float db = 1e9, ds = 1e9;
  for (uint8_t k = 0; k < nLib; k++) {
    float x = dist(lib[k], d, sign);
    if (x < db) { ds = db; second = best; db = x; best = k; }
    else if (x < ds) { ds = x; second = k; }
  }
  Serial.print(F("EVENT,t=")); Serial.print(t, 1);
  Serial.print(F(",dP=")); Serial.print(d.p, 0);
  Serial.print(F(",dQ=")); Serial.print(d.q, 0);
  Serial.print(F(",dI3=")); Serial.print(d.h3r, 2); Serial.print('/'); Serial.print(d.h3i, 2);
  Serial.print(sign > 0 ? F(",ON ") : F(",OFF "));
  if (best >= 0 && db < 2.0 && ds < 2.0) {
    Serial.print(F("ambiguous ")); Serial.print(lib[best].name); Serial.print('|'); Serial.print(lib[second].name);
  } else if (best >= 0 && db < 2.0) {
    Serial.print(lib[best].name);
    if (sign > 0) { isOn[best] = true; pOn[best] = d.p; }
    else { if (!isOn[best]) Serial.print(F(" (was not on)")); isOn[best] = false; }
  } else Serial.print(F("unknown"));
  Serial.print(F(",d=")); Serial.println(best >= 0 ? db : 0, 2);
}

void learn(const char *name) {
  if (!haveEvent || nLib >= N_BUILTIN + N_LEARN) { Serial.println(F("LEARN,failed")); return; }
  App &a = lib[nLib];
  strncpy(a.name, name, 10); a.name[10] = 0;
  float s = lastEvent.p >= 0 ? 1 : -1;
  a.p = s * lastEvent.p; a.q = s * lastEvent.q; a.h3r = s * lastEvent.h3r; a.h3i = s * lastEvent.h3i;
  isOn[nLib] = lastEvent.p >= 0; pOn[nLib] = a.p;
  nLib++;
  EEPROM.update(EE_MAGIC, 0x31);
  EEPROM.update(EE_COUNT, nLib - N_BUILTIN);
  EEPROM.put(EE_LIB + (nLib - 1 - N_BUILTIN) * sizeof(App), a);
  Serial.print(F("LEARN,")); Serial.print(a.name); Serial.print(F(",P=")); Serial.println(a.p, 0);
}

void setup() {
  Serial.begin(115200);
  for (uint8_t n = 0; n < N; n++) {
    cosT[n] = (int16_t)(16384.0 * cos(2 * M_PI * n / N));
    sinT[n] = (int16_t)(-16384.0 * sin(2 * M_PI * n / N));
  }
  if (EEPROM.read(EE_MAGIC) == 0x31) {
    uint8_t n = min((uint8_t)EEPROM.read(EE_COUNT), N_LEARN);
    for (uint8_t k = 0; k < n; k++) EEPROM.get(EE_LIB + k * sizeof(App), lib[N_BUILTIN + k]);
    nLib = N_BUILTIN + n;
  }
  ADMUX = _BV(REFS0);
  ADCSRA = _BV(ADEN) | _BV(ADPS2) | _BV(ADPS1);
  ADCSRA |= _BV(ADSC);
  TCCR1A = 0; TCCR1B = _BV(WGM12) | _BV(CS10);
  OCR1A = 16000000 / 3200 - 1;
  TIMSK1 = _BV(OCIE1A);
  Serial.print(F("NILM baseline v0.9.0 (projects/31), library ")); Serial.println(nLib);
}

char cmd[16];
uint8_t cmdN = 0;
uint8_t lastCycles = 0;
uint32_t tRep = 0, nCyc = 0;

void loop() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      cmd[cmdN] = 0;
      if (cmdN > 1 && cmd[0] == 'L') learn(cmd + 1);
      cmdN = 0;
    } else if (cmdN < sizeof cmd - 1) cmd[cmdN++] = c;
  }

  if (cycles == lastCycles) return;
  lastCycles = cycles;
  if (++nCyc < 5) return;                         // DFT window filling
  float t = nCyc / 50.0;

  measure(cyc[cIdx]);
  cIdx = (cIdx + 1) & 7;
  if (cN < 8) { cN++; return; }

  float pmin = 1e9, pmax = -1e9;
  Feat m = { 0, 0, 0, 0 };
  for (uint8_t k = 0; k < 8; k++) {
    pmin = min(pmin, cyc[k].p); pmax = max(pmax, cyc[k].p);
    m.p += cyc[k].p / 8; m.q += cyc[k].q / 8; m.h3r += cyc[k].h3r / 8; m.h3i += cyc[k].h3i / 8;
  }
  bool steady = pmax - pmin < 8 + 0.01 * fabs(m.p);
  if (!steady) { inTransient = true; }
  else {
    if (!haveSteady) { prevSteady = m; haveSteady = true; baseP = m.p; }
    Feat d = { m.p - prevSteady.p, m.q - prevSteady.q, m.h3r - prevSteady.h3r, m.h3i - prevSteady.h3i };
    if (inTransient && (fabs(d.p) > EV_MIN || fabs(d.q) > EV_MIN)) {
      classify(d, t);
      lastEvent = d; haveEvent = true;
    }
    inTransient = false;
    prevSteady = m;                               // also follows slow drift
  }

  if (millis() - tRep >= 2000) {
    tRep = millis();
    float expl = baseP;
    Serial.print(F("NILM,P=")); Serial.print(m.p, 0);
    Serial.print(F(",Q=")); Serial.print(m.q, 0);
    Serial.print(F(",on="));
    bool any = false;
    for (uint8_t k = 0; k < nLib; k++) if (isOn[k]) { if (any) Serial.print('+'); Serial.print(lib[k].name); any = true; expl += pOn[k]; }
    if (!any) Serial.print('-');
    Serial.print(F(",unexplained=")); Serial.println(m.p - expl, 0);
  }
}
