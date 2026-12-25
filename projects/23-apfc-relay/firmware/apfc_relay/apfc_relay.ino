/*
 * ============================================================================
 *  Automatic power factor correction relay (APFC)        projects/23
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 1.0.0
 *
 *  Switches a 6-step capacitor bank on a 400 V, 3-phase LT panel to hold the
 *  power factor near 0.98 lagging. Industries in Nepal pay NEA a penalty
 *  below 0.8 lagging (and the extra current costs copper losses anyway).
 *
 *  Measurement (balanced load assumed, one phase measured)
 *    A0  phase voltage L1-N, 230 V: 325 V peak = 1.8 V peak on a 2.5 V bias
 *    A1  L1 current, CT 200/5 A, burden 0.2 V/A secondary, 2.5 V bias
 *    32 samples per cycle per channel, sliding DFTs: V 1st, 3rd, 5th, 7th
 *    and I 1st. I is converted one tick (312.5 us) after V, so its phasor is
 *    rotated back by pi/32 (5.6 deg); without that a 0.98 PF reads 0.975.
 *    P = 3 V I cos(phi), Q = 3 V I sin(phi) (fundamental, IEEE 1459)
 *  Steps (kvar at 400 V): 5, 10, 10, 20, 20, 20 = 85 kvar, outputs D2..D7
 *  Control, at most every switching interval (10 s), and only on a fresh
 *  1 s average taken after the last operation; nothing for 30 s at power-on
 *    Q_t = P tan(acos 0.98)           target reactive power
 *    add    if Q - Q_t > 0.65 x smallest step: the largest free step not
 *           bigger than Q - Q_t (or, if all are bigger, the smallest one,
 *           provided the result isn't leading by more than half a step);
 *           between equal steps the one that has rested longest
 *    remove if Q < -0.5 x smallest step (leading): the largest connected step
 *           not bigger than Q_t - Q (or the smallest connected one); between
 *           equal steps the one that has been on longest (circular switching)
 *    a step that has just been switched off is locked for 60 s, so its
 *    capacitors discharge below 10 % (IEC 60831-1) before it can reclose
 *  Protection
 *    V > 1.10 x 230 V for 1 s: all steps off (capacitor over-voltage),
 *      back below 1.06 x
 *    THD-V (3rd+5th+7th) > 8 % for 5 s: all steps off, locked 5 minutes:
 *      capacitors and line inductance resonate with harmonics
 *    P < 1 kW for 30 s (no load): all steps off, they would only lead
 *  Outputs D2..D7 step contactors, D8 alarm, D9 leading LED, D13 heartbeat.
 *  Serial 115200: APFC line every second, 'o' = operation counts.
 * ============================================================================
 */
#include <math.h>

#ifndef TIME_SCALE_PERCENT
#define TIME_SCALE_PERCENT 100
#endif
static uint32_t scaled(uint32_t ms) { return ms * TIME_SCALE_PERCENT / 100; }

const uint8_t N = 32;
const float V_PER_COUNT = (325.0 / 1.8) * (5.0 / 1024.0);
const float CT_RATIO = 40.0;                       // 200/5
const float A_PER_COUNT = (5.0 / 1024.0) / 0.2 * CT_RATIO;   // primary amps
const float V_NOM = 230.0, PF_TARGET = 0.98;
const uint8_t NSTEP = 6;
const float STEP_KVAR[NSTEP] = { 5, 10, 10, 20, 20, 20 };
const uint8_t STEP_PIN[NSTEP] = { 2, 3, 4, 5, 6, 7 };
const uint8_t PIN_ALARM = 8, PIN_LEAD = 9, PIN_LED = 13;
const uint32_t SWITCH_MS = 10000, DISCHARGE_MS = 60000, THD_LOCK_MS = 300000, NOLOAD_MS = 30000;

// ---------------------------------------------------------------- sampling
int16_t cosT[N], sinT[N];
volatile int16_t bufV[N], bufI[N];
volatile int32_t reV1, imV1, reV3, imV3, reV5, imV5, reV7, imV7, reI1, imI1;
volatile int16_t offV = 512, offI = 512;
volatile uint8_t idx = 0, ch = 0;
volatile int32_t sumV, sumI;
volatile uint16_t sumN;

static inline void slide(volatile int32_t &re, volatile int32_t &im, int16_t d, uint8_t k) {
  re += (int32_t)d * cosT[k];
  im += (int32_t)d * sinT[k];
}

ISR(TIMER1_COMPA_vect) {
  int16_t raw = ADC;
  ADMUX = (ADMUX & 0xF0) | (ch ? 0 : 1);
  ADCSRA |= _BV(ADSC);
  if (ch == 0) {
    int16_t x = raw - offV, d = x - bufV[idx];
    bufV[idx] = x;
    slide(reV1, imV1, d, idx);
    slide(reV3, imV3, d, (idx * 3) & (N - 1));
    slide(reV5, imV5, d, (idx * 5) & (N - 1));
    slide(reV7, imV7, d, (idx * 7) & (N - 1));
    sumV += raw;
  } else {
    int16_t x = raw - offI, d = x - bufI[idx];
    bufI[idx] = x;
    slide(reI1, imI1, d, idx);
    sumI += raw;
    sumN++;
    if (++idx >= N) idx = 0;
  }
  ch ^= 1;
}

float magOf(int32_t re, int32_t im) {
  float r = re / 16384.0, i = im / 16384.0;
  return sqrt(r * r + i * i) * 2.0 / N / M_SQRT2;
}

// ---------------------------------------------------------------- state
float vrms, irms, pkw, qkvar, pf, thdv;
bool on[NSTEP];
uint32_t offAt[NSTEP], onAt[NSTEP];
uint16_t ops[NSTEP];
uint32_t tMeas = 0, tReport = 0, tSwitch = 0, ovSince = 0, thdSince = 0, thdLockUntil = 0, noLoadSince = 0;
bool alarmOV = false, alarmTHD = false;
float aP = 0, aQ = 0;                              // 1 s averages for control
uint8_t nAvg = 0;
float avgP = 0, avgQ = 0;
bool avgFresh = false;                             // a full 1 s average since the last switching
uint32_t startUntil = 0;                           // power-on settling

void measure() {
  noInterrupts();
  int32_t rv = reV1, iv = imV1, ri = reI1, ii = imI1;
  int32_t r3 = reV3, i3 = imV3, r5 = reV5, i5 = imV5, r7 = reV7, i7 = imV7;
  int32_t sv = sumV, si = sumI; uint16_t sn = sumN;
  sumV = sumI = 0; sumN = 0;
  interrupts();
  // the bias follows the average reading, a count at a time
  static int32_t accV = 0, accI = 0; static uint16_t accN = 0;
  accV += sv; accI += si; accN += sn;
  if (accN >= 1600) {
    int16_t mv = accV / accN, mi = accI / accN;
    if (abs(mv - offV) <= 4) offV += (mv > offV) - (mv < offV);
    if (abs(mi - offI) <= 4) offI += (mi > offI) - (mi < offI);
    accV = accI = 0; accN = 0;
  }
  float v1 = magOf(rv, iv), i1 = magOf(ri, ii);
  vrms = v1 * V_PER_COUNT;
  irms = i1 * A_PER_COUNT;
  float phV = atan2(iv, rv);
  float phI = atan2(ii, ri) - M_PI / N;            // I was sampled half a period later
  float phi = phV - phI;                           // + = current lags = inductive
  while (phi > M_PI) phi -= 2 * M_PI;
  while (phi < -M_PI) phi += 2 * M_PI;
  float s = 3.0 * vrms * irms / 1000.0;            // kVA
  pkw = s * cos(phi);
  qkvar = s * sin(phi);
  pf = s > 0.1 ? cos(phi) : 1.0;
  float h = sqrt(sq(magOf(r3, i3)) + sq(magOf(r5, i5)) + sq(magOf(r7, i7)));
  thdv = v1 > 1 ? 100.0 * h / v1 : 0;
}

void setStep(uint8_t k, bool state) {
  on[k] = state;
  digitalWrite(STEP_PIN[k], state);
  ops[k]++;
  if (!state) offAt[k] = millis(); else onAt[k] = millis();
  aP = aQ = 0; nAvg = 0; avgFresh = false;          // decide again only on new data
  Serial.print(state ? F("STEP,on,") : F("STEP,off,")); Serial.print(k + 1);
  Serial.print(F(",kvar=")); Serial.print(STEP_KVAR[k], 0);
  Serial.print(F(",P=")); Serial.print(avgP, 1);
  Serial.print(F(",Q=")); Serial.print(avgQ, 1);
  Serial.print(F(",PF=")); Serial.println(pf, 3);
}

void allOff(const char *why) {
  bool any = false;
  for (uint8_t k = 0; k < NSTEP; k++) if (on[k]) { setStep(k, false); any = true; }
  if (any) { Serial.print(F("ALLOFF,")); Serial.println(why); }
}

// circular (FIFO) switching between equal steps: switch in the one that has
// rested longest (never used counts as longest), switch out the one that has
// been on longest. Every capacitor gets the same duty and the same rest.
bool restedLonger(uint8_t a, uint8_t b) {
  if (ops[a] == 0 || ops[b] == 0) return ops[a] == 0 && ops[b] != 0;
  return (int32_t)(offAt[a] - offAt[b]) < 0;
}

bool available(uint8_t k, uint32_t now) {
  return !on[k] && (ops[k] == 0 || now - offAt[k] >= scaled(DISCHARGE_MS));
}

void control(uint32_t now) {
  float qMin = STEP_KVAR[0];
  float qt = avgP * tan(acos(PF_TARGET));
  float need = avgQ - qt;
  if (need > 0.65 * qMin) {
    int8_t best = -1;
    for (uint8_t k = 0; k < NSTEP; k++) {
      if (!available(k, now) || STEP_KVAR[k] > need) continue;
      if (best < 0 || STEP_KVAR[k] > STEP_KVAR[best] ||
          (STEP_KVAR[k] == STEP_KVAR[best] && restedLonger(k, best))) best = k;
    }
    if (best < 0) {                                // all free steps bigger: smallest one
      for (uint8_t k = 0; k < NSTEP; k++)
        if (available(k, now) && (best < 0 || STEP_KVAR[k] < STEP_KVAR[best] ||
            (STEP_KVAR[k] == STEP_KVAR[best] && restedLonger(k, best)))) best = k;
      // accept it unless the result would be leading by more than half the
      // smallest step (the same limit that makes a step come out again)
      if (best >= 0 && avgQ - STEP_KVAR[best] < -0.5 * qMin) best = -1;
    }
    if (best >= 0) { setStep(best, true); tSwitch = now; }
  } else if (avgQ < -0.5 * qMin) {
    float excess = qt - avgQ;
    int8_t best = -1;
    for (uint8_t k = 0; k < NSTEP; k++) {
      if (!on[k] || STEP_KVAR[k] > excess) continue;
      if (best < 0 || STEP_KVAR[k] > STEP_KVAR[best] ||
          (STEP_KVAR[k] == STEP_KVAR[best] && (int32_t)(onAt[k] - onAt[best]) < 0)) best = k;
    }
    if (best < 0)
      for (uint8_t k = 0; k < NSTEP; k++)
        if (on[k] && (best < 0 || STEP_KVAR[k] < STEP_KVAR[best] ||
            (STEP_KVAR[k] == STEP_KVAR[best] && (int32_t)(onAt[k] - onAt[best]) < 0))) best = k;
    if (best >= 0) { setStep(best, false); tSwitch = now; }
  }
}

void setup() {
  Serial.begin(115200);
  for (uint8_t n = 0; n < N; n++) {
    cosT[n] = (int16_t)(16384.0 * cos(2 * M_PI * n / N));
    sinT[n] = (int16_t)(-16384.0 * sin(2 * M_PI * n / N));
  }
  for (uint8_t k = 0; k < NSTEP; k++) { pinMode(STEP_PIN[k], OUTPUT); on[k] = false; }
  pinMode(PIN_ALARM, OUTPUT); pinMode(PIN_LEAD, OUTPUT); pinMode(PIN_LED, OUTPUT);
  ADMUX = _BV(REFS0);
  ADCSRA = _BV(ADEN) | _BV(ADPS2) | _BV(ADPS1);
  ADCSRA |= _BV(ADSC);
  TCCR1A = 0;
  TCCR1B = _BV(WGM12) | _BV(CS10);
  OCR1A = 16000000 / 3200 - 1;
  TIMSK1 = _BV(OCIE1A);
  Serial.println(F("APFC relay v1.0.0 (projects/23), target PF 0.98, steps 5/10/10/20/20/20 kvar"));
  tMeas = tReport = tSwitch = millis();
  startUntil = tMeas + scaled(3 * SWITCH_MS);
}

void loop() {
  uint32_t now = millis();
  if (now - tMeas >= 100) {
    tMeas = now;
    measure();
    aP += pkw; aQ += qkvar;
    if (++nAvg >= 10) { avgP = aP / nAvg; avgQ = aQ / nAvg; aP = aQ = 0; nAvg = 0; avgFresh = true; }

    // protections
    if (vrms > 1.10 * V_NOM) {
      if (!ovSince) ovSince = now;
      if (now - ovSince >= 1000 && !alarmOV) { alarmOV = true; allOff("over-voltage"); }
    } else { ovSince = 0; if (alarmOV && vrms < 1.06 * V_NOM) alarmOV = false; }
    if (thdv > 8.0) {
      if (!thdSince) thdSince = now;
      if (now - thdSince >= 5000 && !alarmTHD) {
        alarmTHD = true;
        thdLockUntil = now + scaled(THD_LOCK_MS);
        allOff("THD-V");
      }
    } else thdSince = 0;
    if (alarmTHD && (int32_t)(now - thdLockUntil) >= 0 && thdv < 6.0) alarmTHD = false;
    if (avgP < 1.0) {
      if (!noLoadSince) noLoadSince = now;
      if (now - noLoadSince >= scaled(NOLOAD_MS)) allOff("no load");
    } else noLoadSince = 0;

    bool blocked = alarmOV || alarmTHD || avgP < 1.0 || (int32_t)(now - startUntil) < 0;
    if (!blocked && avgFresh && now - tSwitch >= scaled(SWITCH_MS)) control(now);
    digitalWrite(PIN_ALARM, alarmOV || alarmTHD);
    digitalWrite(PIN_LEAD, qkvar < 0);
  }
  if (now - tReport >= 1000) {
    tReport = now;
    float kvarOn = 0;
    for (uint8_t k = 0; k < NSTEP; k++) if (on[k]) kvarOn += STEP_KVAR[k];
    Serial.print(F("APFC,V=")); Serial.print(vrms, 1);
    Serial.print(F(",I=")); Serial.print(irms, 1);
    Serial.print(F(",P=")); Serial.print(pkw, 2);
    Serial.print(F(",Q=")); Serial.print(qkvar, 2);
    Serial.print(F(",PF=")); Serial.print(pf, 3);
    Serial.print(qkvar >= 0 ? F("lag") : F("lead"));
    Serial.print(F(",THDV=")); Serial.print(thdv, 1);
    Serial.print(F(",kvar_on=")); Serial.print(kvarOn, 0);
    Serial.print(F(",steps="));
    for (uint8_t k = 0; k < NSTEP; k++) Serial.print(on[k]);
    Serial.print(F(",alarm=")); Serial.println(alarmOV ? F("OV") : alarmTHD ? F("THD") : F("-"));
  }
  digitalWrite(PIN_LED, (now / 500) & 1);
  while (Serial.available()) {
    if (Serial.read() == 'o') {
      Serial.print(F("OPS"));
      for (uint8_t k = 0; k < NSTEP; k++) { Serial.print(','); Serial.print(ops[k]); }
      Serial.println();
    }
  }
}
