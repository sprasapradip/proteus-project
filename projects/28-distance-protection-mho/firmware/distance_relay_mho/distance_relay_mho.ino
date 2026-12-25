/*
 * ============================================================================
 *  Distance protection relay, mho, 3 zones (ANSI 21)     projects/28
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 1.0.0
 *
 *  One measuring loop of a distance relay on a 132 kV line, 50 km,
 *  0.4 ohm/km at 75 deg: Z_line = 20 ohm primary. CT 600/1, PT 132 kV/110 V:
 *  secondary impedance = primary x (600/1) / (132000/110) = 0.5 x primary,
 *  so Z_line = 10 ohm at 75 deg secondary. (A full relay has six loops:
 *  three phase-earth with zero-sequence compensation, three phase-phase.)
 *
 *  Measurement
 *    A0 voltage: 63.5 V secondary (110/sqrt3) = 1.0 V rms at the ADC
 *    A1 current: 20 A secondary = 1.2 V rms at the ADC (60 mV per amp)
 *    32 samples per cycle per channel, sliding DFT phasors, I rotated back
 *    by pi/32 for its later sampling instant. Z = V / I every 5 ms.
 *  Zones (reach along the line angle, mho through the origin)
 *    Z1  80 %  instantaneous      Z2 120 %  300 ms      Z3 200 %  1 s
 *  Comparator (the textbook phase-comparator form of a mho)
 *    operate when  Re[ (I Zr - V) . conj(Vpol) ] > 0
 *    Vpol = memory voltage: the healthy voltage phasor from before the
 *    fault, held for 500 ms. With V itself as Vpol this is the circle through
 *    the origin; with memory the circle expands backwards for forward faults
 *    (a close-in fault with V = 0 still trips Z1) while a reverse fault stays
 *    out. Without memory a bolted fault at the relay has no voltage to
 *    measure and no direction.
 *  Fault detector: |I| > 2 A secondary (2 x load). Zones are judged from
 *  one cycle after it picks up (no transient overreach on a filling DFT).
 *  Load blinder: |Z| above the minimum load impedance (0.9 Vn / I_max =
 *    28.6 ohm) and within +-30 deg of the resistive axis is load, not a
 *    fault. Set it tighter and resistive faults get blocked too: the test
 *    has a 5 ohm fault that a 45 deg / 5 ohm blinder hid.
 *  Outputs: D7 trip (latched), D8/D9/D10 zone 1/2/3 flags, D2 reset.
 *  Serial 115200: Z line every 200 ms, TRIP with zone, impedance, time.
 * ============================================================================
 */
#include <math.h>

const uint8_t N = 32;
const float V_PER_COUNT = (63.5 / 1.0) * (5.0 / 1024.0);   // secondary volts
const float A_PER_COUNT = (1.0 / 0.060) * (5.0 / 1024.0);  // secondary amps
const float ZL_MAG = 10.0, ZL_ANG = 75.0 * M_PI / 180.0;
const float REACH[3] = { 0.8, 1.2, 2.0 };
const uint16_t DELAY_MS[3] = { 0, 300, 1000 };
const float I_FAULT = 2.0;
const float Z_LOAD_MIN = 0.9 * 63.5 / 2.0;        // 0.9 Vn at the 2 A maximum load: 28.6 ohm
const uint8_t PIN_TRIP = 7, PIN_RESET = 2;
const uint8_t ZONE_PIN[3] = { 8, 9, 10 };

int16_t cosT[N], sinT[N];
volatile int16_t bufV[N], bufI[N];
volatile int32_t reV, imV, reI, imI;
volatile uint8_t idx = 0, ch = 0;
const int16_t OFF = 512;

ISR(TIMER1_COMPA_vect) {
  int16_t raw = ADC;
  ADMUX = (ADMUX & 0xF0) | (ch ? 0 : 1);
  ADCSRA |= _BV(ADSC);
  int16_t x = raw - OFF;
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
static Cx csub(Cx a, Cx b) { return { a.r - b.r, a.i - b.i }; }
static float cabs(Cx a) { return sqrt(a.r * a.r + a.i * a.i); }

// ---------------------------------------------------------------- state
Cx V, I, Z, Vmem;
Cx vHist[20];                     // V every 5 ms, last 100 ms
uint8_t hIdx = 0, hN = 0;
bool fault = false, tripped = false;
uint32_t faultSince = 0, zoneSince[3] = { 0, 0, 0 }, tEval = 0, tRep = 0, tStart = 0;

void measure() {
  noInterrupts();
  int32_t rv = reV, iv = imV, ri = reI, ii = imI;
  interrupts();
  float k = 2.0 / N / M_SQRT2 / 16384.0;
  V = { rv * k * V_PER_COUNT, iv * k * V_PER_COUNT };
  Cx i0 = { ri * k * A_PER_COUNT, ii * k * A_PER_COUNT };
  float rot = -M_PI / N;                          // I sampled one tick later
  I = { i0.r * cos(rot) - i0.i * sin(rot), i0.r * sin(rot) + i0.i * cos(rot) };
  float d = I.r * I.r + I.i * I.i;
  Z = d > 1e-6 ? Cx{ (V.r * I.r + V.i * I.i) / d, (V.i * I.r - V.r * I.i) / d } : Cx{ 999, 0 };
}

bool inZone(uint8_t z) {
  Cx zr = { REACH[z] * ZL_MAG * cos(ZL_ANG), REACH[z] * ZL_MAG * sin(ZL_ANG) };
  Cx op = csub(cmul(I, zr), V);                   // I Zr - V
  Cx pol = Vmem;                                  // memory polarisation
  return op.r * pol.r + op.i * pol.i > 0;         // Re[op . conj(pol)] > 0
}

void trip(uint8_t z) {
  tripped = true;
  digitalWrite(PIN_TRIP, HIGH);
  digitalWrite(ZONE_PIN[z], HIGH);
  float zm = cabs(Z), za = atan2(Z.i, Z.r) * 180 / M_PI;
  Serial.print(F("TRIP,zone=")); Serial.print(z + 1);
  Serial.print(F(",Z=")); Serial.print(zm, 2);
  Serial.print(F(",ang=")); Serial.print(za, 1);
  Serial.print(F(",m=")); Serial.print(zm * cos((za * M_PI / 180) - ZL_ANG) / ZL_MAG * 100, 0);
  Serial.print(F("%,after_ms=")); Serial.println(millis() - faultSince);
}

void evaluate(uint32_t now) {
  measure();
  float im = cabs(I);
  bool f = im > I_FAULT;
  if (f && !fault) {
    fault = true; faultSince = now;
    // memory: the voltage from 50 ms ago, before the fault arrived
    Vmem = hN >= 10 ? vHist[(hIdx + 20 - 10) % 20] : V;
  }
  if (!f && fault && now - faultSince > 100) { fault = false; for (uint8_t z = 0; z < 3; z++) zoneSince[z] = 0; }
  if (!fault) {                                    // healthy: keep the history
    vHist[hIdx] = V; hIdx = (hIdx + 1) % 20; if (hN < 20) hN++;
    Vmem = V;
  }
  if (!fault || tripped) return;
  // the DFT window holds a mix of load and fault samples for one cycle: the
  // apparent impedance swings through other zones on its way (transient
  // overreach), so zones are judged only once the window is full of fault
  if (now - faultSince < 20) return;
  if (now - faultSince > 500 && cabs(V) > 0.2 * 63.5) Vmem = V;   // memory expires

  // load blinder: the region heavy load can reach (|Z| above the minimum
  // load impedance, within +-30 deg of the resistive axis) is never a fault
  float za = atan2(Z.i, Z.r);
  bool load = fabs(za) < 30 * M_PI / 180 && cabs(Z) > Z_LOAD_MIN;
  for (uint8_t z = 0; z < 3; z++) {
    if (inZone(z) && !load) {
      if (!zoneSince[z]) zoneSince[z] = now;
      if (now - zoneSince[z] >= DELAY_MS[z]) { trip(z); return; }
    } else zoneSince[z] = 0;
  }
}

void setup() {
  Serial.begin(115200);
  for (uint8_t n = 0; n < N; n++) {
    cosT[n] = (int16_t)(16384.0 * cos(2 * M_PI * n / N));
    sinT[n] = (int16_t)(-16384.0 * sin(2 * M_PI * n / N));
  }
  pinMode(PIN_TRIP, OUTPUT); pinMode(PIN_RESET, INPUT_PULLUP);
  for (uint8_t z = 0; z < 3; z++) pinMode(ZONE_PIN[z], OUTPUT);
  ADMUX = _BV(REFS0);
  ADCSRA = _BV(ADEN) | _BV(ADPS2) | _BV(ADPS1);
  ADCSRA |= _BV(ADSC);
  TCCR1A = 0; TCCR1B = _BV(WGM12) | _BV(CS10);
  OCR1A = 16000000 / 3200 - 1;
  TIMSK1 = _BV(OCIE1A);
  Serial.println(F("Distance relay 21, mho 3 zones, memory polarised v1.0.0 (projects/28)"));
  Serial.println(F("line 10.0 ohm at 75 deg secondary: Z1 80 % inst, Z2 120 % 300 ms, Z3 200 % 1 s"));
  tStart = tEval = tRep = millis();
}

void loop() {
  uint32_t now = millis();
  if (now - tEval >= 5) { tEval = now; if (now - tStart > 100) evaluate(now); }
  if (tripped && !digitalRead(PIN_RESET)) {
    tripped = false; fault = false;
    digitalWrite(PIN_TRIP, LOW);
    for (uint8_t z = 0; z < 3; z++) { digitalWrite(ZONE_PIN[z], LOW); zoneSince[z] = 0; }
    Serial.println(F("RESET"));
  }
  if (now - tRep >= 200) {
    tRep = now;
    Serial.print(F("Z,V=")); Serial.print(cabs(V), 2);
    Serial.print(F(",I=")); Serial.print(cabs(I), 3);
    Serial.print(F(",Z=")); Serial.print(cabs(Z), 2);
    Serial.print(F(",ang=")); Serial.print(atan2(Z.i, Z.r) * 180 / M_PI, 1);
    Serial.print(F(",fault=")); Serial.print(fault);
    Serial.print(F(",trip=")); Serial.println(tripped);
  }
}
