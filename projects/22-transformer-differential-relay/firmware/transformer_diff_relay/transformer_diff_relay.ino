/*
 * ============================================================================
 *  Transformer differential relay (ANSI 87T)          projects/22
 *  biased dual slope, 2nd harmonic restraint, 5th harmonic block, high-set
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 1.0.0
 *
 *  One phase of a differential scheme for an 11 / 0.4 kV, 500 kVA
 *  distribution transformer (the three phases are three copies).
 *    A0  HV CT 50/1 A,   A1  LV CT 1000/1 A, each into its own burden on a
 *        2.5 V bias, sized so rated current is about 85 mV rms on both sides:
 *        HV 160 mV/A, LV 120 mV/A. That leaves room for 20 pu before the ADC
 *        clips and gives about 25 counts per unit (a 10-bit ADC can't cover
 *        a 1 pu load AND a 20 pu fault with much more resolution than that).
 *    CT polarity: both measure current INTO the transformer, so load or a
 *    through fault gives I_HV + I_LV = 0 (in per unit).
 *  Ratio matching in software (no interposing auxiliary CT taps):
 *    rated HV = 500 kVA / (sqrt3 11 kV) = 26.24 A -> 0.5249 A secondary
 *    rated LV = 500 kVA / (sqrt3 0.4 kV) = 721.7 A -> 0.7217 A secondary
 *    each channel is divided by its rated secondary current: per unit.
 *  Measurement
 *    32 samples per cycle per channel. Sliding DFTs (exact, integer):
 *      fundamental of HV and of LV    -> phasors I1, I2
 *      differential sample (I1 + I2 in pu, LV interpolated to the HV
 *      sampling instant): fundamental, 2nd and 5th harmonic
 *  Characteristic (per unit)
 *    Id = |I1 + I2|            Ib = (|I1| + |I2|) / 2
 *    operate when Id > Is1 (0.2) and Id > k1 Ib (25 %) for Ib <= 2,
 *    above that Id > 0.5 + k2 (Ib - 2) (k2 = 60 %)
 *    blocked while Id2 / Id1 > 15 % (magnetising inrush)
 *    blocked while Id5 / Id1 > 35 % (overexcitation)
 *    unrestrained: Id > 8 pu trips regardless (CT saturation can create
 *    2nd harmonic in a real internal fault)
 *    a trip needs two evaluations in a row (5 ms apart)
 *  Outputs: D7 trip (latched), D9 87T trip LED, D10 inrush block LED,
 *    D11 5th harmonic block LED, D12 high-set LED, D2 reset button.
 *  Serial 115200: DIFF line every 500 ms, TRIP / BLOCK lines.
 * ============================================================================
 */
#include <math.h>

const uint8_t N = 32;
const float A_PER_COUNT_HV = (5.0 / 1024.0) / 0.160;   // secondary A per count
const float A_PER_COUNT_LV = (5.0 / 1024.0) / 0.120;
const float IN_HV = 500000.0 / (1.7320508 * 11000.0) / 50.0;    // 0.5249 A
const float IN_LV = 500000.0 / (1.7320508 * 400.0) / 1000.0;    // 0.7217 A
const float IS1 = 0.2, K1 = 0.25, K2 = 0.60, IB_KNEE = 2.0;
const float H2_BLOCK = 0.15, H5_BLOCK = 0.35, I_HIGHSET = 8.0;
const uint8_t PIN_TRIP = 7, LED_87 = 9, LED_H2 = 10, LED_H5 = 11, LED_HS = 12, PIN_RESET = 2;

// ---------------------------------------------------------------- sampling
int16_t cosT[N], sinT[N];
// per-unit scaling of each channel: (counts * K) >> 5 = pu x 128
int16_t kHV, kLV;
const float DSCALE = 128.0;
volatile int16_t bufH[N], bufL[N], bufD[N];
volatile int32_t reH, imH, reL, imL;               // fundamentals (counts)
volatile int32_t reD1, imD1, reD2, imD2, reD5, imD5;   // differential (pu x 128)
volatile int16_t offH = 512, offL = 512;
volatile uint8_t idx = 0, ch = 0;
volatile int16_t xh = 0, xlPrev = 0;
volatile uint8_t havePrev = 0;

static inline void slide(volatile int32_t &re, volatile int32_t &im, int16_t d, uint8_t k) {
  re += (int32_t)d * cosT[k];
  im += (int32_t)d * sinT[k];
}

ISR(TIMER1_COMPA_vect) {
  int16_t raw = ADC;
  ADMUX = (ADMUX & 0xF0) | (ch ? 0 : 1);
  ADCSRA |= _BV(ADSC);
  if (ch == 0) {
    xh = raw - offH;
    int16_t d = xh - bufH[idx];
    bufH[idx] = xh;
    slide(reH, imH, d, idx);
  } else {
    int16_t xl = raw - offL;
    int16_t d = xl - bufL[idx];
    bufL[idx] = xl;
    slide(reL, imL, d, idx);
    // Differential sample at the HV sampling instant. The newest HV sample
    // (xh) was taken one tick before this LV sample and one tick after the
    // previous LV sample, so LV at that instant is the average of the two.
    // Without this the 312.5 us between the conversions (5.6 deg) shows up as
    // false differential on every through current.
    if (havePrev) {
      int16_t lvAtHv = (xlPrev + xl) / 2;
      int16_t xd = (int16_t)(((int32_t)xh * kHV + (int32_t)lvAtHv * kLV) >> 5);
      int16_t dd = xd - bufD[idx];
      bufD[idx] = xd;
      slide(reD1, imD1, dd, idx);
      slide(reD2, imD2, dd, (idx * 2) & (N - 1));
      slide(reD5, imD5, dd, (idx * 5) & (N - 1));
    }
    xlPrev = xl;
    havePrev = 1;
    if (++idx >= N) idx = 0;
  }
  ch ^= 1;
}

float mag(int32_t re, int32_t im) {               // DFT pair -> rms of the input units
  float r = re / 16384.0, i = im / 16384.0;
  return sqrt(r * r + i * i) * 2.0 / N / M_SQRT2;
}

// ---------------------------------------------------------------- relay
float id1, id2, id5, ib, i1pu, i2pu;
bool tripped = false, blk2 = false, blk5 = false;
uint8_t confirm = 0;
uint32_t tEval = 0, tReport = 0, tStart = 0;

float threshold(float b) {
  float t = b <= IB_KNEE ? K1 * b : K1 * IB_KNEE + K2 * (b - IB_KNEE);
  return t > IS1 ? t : IS1;
}

void trip(const char *why) {
  tripped = true;
  digitalWrite(PIN_TRIP, HIGH);
  digitalWrite(why[0] == 'H' ? LED_HS : LED_87, HIGH);
  Serial.print(F("TRIP,by=")); Serial.print(why);
  Serial.print(F(",Id=")); Serial.print(id1, 3);
  Serial.print(F(",Ib=")); Serial.print(ib, 3);
  Serial.print(F(",h2=")); Serial.print(id1 > 0.01 ? 100 * id2 / id1 : 0, 1);
  Serial.print(F(",t=")); Serial.println((millis() - tStart) / 1000.0, 3);
}

void evaluate() {
  noInterrupts();
  int32_t rh = reH, ih = imH, rl = reL, il = imL;
  int32_t r1 = reD1, j1 = imD1, r2 = reD2, j2 = imD2, r5 = reD5, j5 = imD5;
  interrupts();
  i1pu = mag(rh, ih) * A_PER_COUNT_HV / IN_HV;
  i2pu = mag(rl, il) * A_PER_COUNT_LV / IN_LV;
  ib = (i1pu + i2pu) / 2;
  id1 = mag(r1, j1) / DSCALE;
  id2 = mag(r2, j2) / DSCALE;
  id5 = mag(r5, j5) / DSCALE;

  bool b2 = id1 > IS1 && id2 > H2_BLOCK * id1;
  bool b5 = id1 > IS1 && id5 > H5_BLOCK * id1;
  if (b2 && !blk2) { Serial.print(F("BLOCK,inrush,h2=")); Serial.println(100 * id2 / id1, 1); }
  if (b5 && !blk5) { Serial.print(F("BLOCK,overexcitation,h5=")); Serial.println(100 * id5 / id1, 1); }
  blk2 = b2; blk5 = b5;
  digitalWrite(LED_H2, blk2);
  digitalWrite(LED_H5, blk5);

  if (tripped) return;
  if (id1 > I_HIGHSET) { trip("HIGHSET"); return; }
  bool op = id1 > threshold(ib) && !blk2 && !blk5;
  confirm = op ? confirm + 1 : 0;
  if (confirm >= 2) trip("87T");
}

void setup() {
  Serial.begin(115200);
  for (uint8_t n = 0; n < N; n++) {
    cosT[n] = (int16_t)(16384.0 * cos(2 * M_PI * n / N));
    sinT[n] = (int16_t)(-16384.0 * sin(2 * M_PI * n / N));
  }
  kHV = (int16_t)(A_PER_COUNT_HV / IN_HV * 32 * DSCALE + 0.5);
  kLV = (int16_t)(A_PER_COUNT_LV / IN_LV * 32 * DSCALE + 0.5);
  pinMode(PIN_TRIP, OUTPUT); pinMode(LED_87, OUTPUT); pinMode(LED_H2, OUTPUT);
  pinMode(LED_H5, OUTPUT); pinMode(LED_HS, OUTPUT); pinMode(PIN_RESET, INPUT_PULLUP);
  ADMUX = _BV(REFS0);
  ADCSRA = _BV(ADEN) | _BV(ADPS2) | _BV(ADPS1);
  ADCSRA |= _BV(ADSC);
  TCCR1A = 0;
  TCCR1B = _BV(WGM12) | _BV(CS10);
  OCR1A = 16000000 / 3200 - 1;
  TIMSK1 = _BV(OCIE1A);
  Serial.println(F("Transformer differential relay 87T v1.0.0 (projects/22)"));
  Serial.print(F("rated secondary: HV ")); Serial.print(IN_HV, 4);
  Serial.print(F(" A, LV ")); Serial.print(IN_LV, 4); Serial.println(F(" A"));
  tStart = tEval = tReport = millis();
}

void loop() {
  uint32_t now = millis();
  if (now - tEval >= 5) { tEval = now; evaluate(); }
  if (tripped && !digitalRead(PIN_RESET)) {
    tripped = false; confirm = 0;
    digitalWrite(PIN_TRIP, LOW); digitalWrite(LED_87, LOW); digitalWrite(LED_HS, LOW);
    Serial.println(F("RESET"));
  }
  if (now - tReport >= 500) {
    tReport = now;
    Serial.print(F("DIFF,I1=")); Serial.print(i1pu, 3);
    Serial.print(F(",I2=")); Serial.print(i2pu, 3);
    Serial.print(F(",Id=")); Serial.print(id1, 3);
    Serial.print(F(",Ib=")); Serial.print(ib, 3);
    Serial.print(F(",thr=")); Serial.print(threshold(ib), 3);
    Serial.print(F(",h2=")); Serial.print(id1 > 0.05 ? 100 * id2 / id1 : 0, 1);
    Serial.print(F(",h5=")); Serial.print(id1 > 0.05 ? 100 * id5 / id1 : 0, 1);
    Serial.print(F(",trip=")); Serial.println(tripped);
  }
}
