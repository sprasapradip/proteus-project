/*
 * ============================================================================
 *  Battery management system, 4S LiFePO4 (12.8 V)       projects/24
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 1.0.0
 *
 *  Measurement
 *    A0..A3  cell taps 1..4 through dividers 1:1, 1:2, 1:3, 1:4 (so every
 *            tap is under 5 V); cell k = tap k - tap k-1.
 *            Read every 100 ms with the bleeders off; each reading is 64
 *            conversions summed and decimated
 *            (oversampling: + 3 bits when the input has about 1 LSB of
 *            noise, which a real ADC does).
 *    A4      pack current, 0.5 mOhm shunt + INA240A1 (gain 20): 10 mV/A
 *            around a 2.5 V reference, + = charging. Read every 10 ms.
 *    A5      cell NTC 10k B3950 with 10k to 5 V
 *  Protection (each with its own delay and release level)
 *    cell over-voltage  > 3.65 V  2 s   charge FET off,   back < 3.40 V
 *    cell under-voltage < 2.50 V  2 s   discharge off,    back > 2.90 V
 *    discharge over-current > 100 A 1 s, short circuit > 200 A within 20 ms
 *    (firmware back-up: a real pack also needs a hardware comparator that
 *    switches the FETs off in microseconds)
 *    charge over-current > 50 A 1 s     (both latch for 30 s)
 *    temperature: charge 0..45 C, discharge -20..60 C
 *  Balancing (passive, top)
 *    while charging or resting, highest cell > 3.40 V and spread > 15 mV:
 *    bleed every cell more than 10 mV above the lowest (33 ohm, about
 *    100 mA). Measured with the bleeders off (they pull the tap voltage).
 *  State of charge
 *    Coulomb counting, 99.5 % charge efficiency.
 *    Full: highest cell >= 3.55 V and the charge has tapered below 0.05 C
 *    or the over-voltage protection has ended it -> 100 %, and
 *    the charge counted since the last empty becomes the learned capacity
 *    (SoH = learned / nominal). Empty: lowest cell < 2.80 V -> 0 %.
 *    LiFePO4's OCV curve is flat between about 20 and 90 %, so the OCV is
 *    only trusted at the ends, after 30 min of rest.
 *  Current zero is calibrated at reset, while both FETs are still off.
 *  Outputs  D2 charge FET, D3 discharge FET (back to back, common source),
 *           D4..D7 balance cell 1..4, D8 alarm buzzer, D13 status
 *  Serial 115200: BMS line every second, FAULT / CLEAR / FULL / EMPTY lines
 * ============================================================================
 */
#include <math.h>

#ifndef CAP_AH
#define CAP_AH 100.0
#endif
// 100 = real time. The protection delays (not the short-circuit response)
// can be shortened for a time-compressed test or demo battery.
#ifndef TIME_SCALE_PERCENT
#define TIME_SCALE_PERCENT 100
#endif
static uint32_t scaled(uint32_t ms) { return ms * TIME_SCALE_PERCENT / 100; }

const uint8_t PIN_CHG = 2, PIN_DSG = 3, PIN_ALARM = 8, PIN_LED = 13;
const uint8_t PIN_BAL[4] = { 4, 5, 6, 7 };
const float DIV[4] = { 1.0, 2.0, 3.0, 4.0 };       // tap divider ratios
const float CAL[4] = { 1.0, 1.0, 1.0, 1.0 };       // per-channel calibration
const float V_OV = 3.65, V_OV_REL = 3.40, V_UV = 2.50, V_UV_REL = 2.90;
const float I_OCD = 100, I_SCD = 200, I_OCC = 50;
const float V_BAL_START = 3.40, BAL_SPREAD = 0.015, BAL_ABOVE = 0.010;
// "no current": 1 % of C, but never below what the sensor can resolve
const float I_REST = (0.01 * CAP_AH > 0.3) ? 0.01 * CAP_AH : 0.3;
float iZero = 2.5;                                 // sensor output at 0 A, calibrated at boot

// ---------------------------------------------------------------- state
float cell[4], packV, current, tempC;
float soc = 50.0, capLearned = CAP_AH, ahSinceEmpty = 0;
bool chgOn = true, dsgOn = true, bal[4];
bool fOV = false, fUV = false, fOCD = false, fSCD = false, fOCC = false, fOTC = false, fOTD = false;
uint32_t ovSince, uvSince, ocdSince, occSince, latchUntil, restSince, tCtl, tRep, tStart;
bool sawEmpty = false;

// 64 conversions summed and decimated: 16x-scaled reading (0..16368 for
// 0..5 V), about 12-bit effective resolution when the input has ~1 LSB noise
float readOS(uint8_t ch, uint8_t n = 64) {
  uint32_t s = 0;
  for (uint8_t k = 0; k < n; k++) s += analogRead(ch);
  return (float)s / n / 1023.0 * 5.0;
}

// fast: every 10 ms, current only (the short-circuit check needs it)
void measureCurrent() {
  current = (readOS(4, 8) - iZero) / 0.010;
}

// slow: every 100 ms, cells and temperature, oversampled
void measureCells() {
  // bleeders pull the taps: switch them off while measuring
  for (uint8_t k = 0; k < 4; k++) digitalWrite(PIN_BAL[k], LOW);
  delayMicroseconds(500);
  float tap[4];
  for (uint8_t k = 0; k < 4; k++) tap[k] = readOS(k) * DIV[k] * CAL[k];
  for (uint8_t k = 0; k < 4; k++) cell[k] = tap[k] - (k ? tap[k - 1] : 0);
  packV = tap[3];
  float r = readOS(5, 16);
  if (r > 0.02 && r < 4.98) {
    float rntc = 10000.0 * r / (5.0 - r);
    tempC = 1.0 / (1.0 / 298.15 + log(rntc / 10000.0) / 3950.0) - 273.15;
  }
  for (uint8_t k = 0; k < 4; k++) digitalWrite(PIN_BAL[k], bal[k]);
}

void event(const __FlashStringHelper *what, const __FlashStringHelper *name, float v) {
  Serial.print(what); Serial.print(','); Serial.print(name);
  Serial.print(F(",value=")); Serial.print(v, 3);
  Serial.print(F(",t=")); Serial.println((millis() - tStart) / 1000.0, 2);
}

void protect(uint32_t now) {
  float vmax = cell[0], vmin = cell[0];
  for (uint8_t k = 1; k < 4; k++) { vmax = max(vmax, cell[k]); vmin = min(vmin, cell[k]); }

  if (!fOV && vmax > V_OV) { if (!ovSince) ovSince = now; if (now - ovSince >= scaled(2000)) { fOV = true; event(F("FAULT"), F("cell over-voltage"), vmax); } }
  else if (!fOV) ovSince = 0;
  if (fOV && vmax < V_OV_REL) { fOV = false; ovSince = 0; event(F("CLEAR"), F("cell over-voltage"), vmax); }

  if (!fUV && vmin < V_UV) { if (!uvSince) uvSince = now; if (now - uvSince >= scaled(2000)) { fUV = true; event(F("FAULT"), F("cell under-voltage"), vmin); } }
  else if (!fUV) uvSince = 0;
  if (fUV && (vmin > V_UV_REL || current > 0.5)) { fUV = false; uvSince = 0; event(F("CLEAR"), F("cell under-voltage"), vmin); }

  if (current < -I_SCD && !fSCD) { fSCD = true; latchUntil = now + scaled(30000); event(F("FAULT"), F("short circuit"), current); }
  if (current < -I_OCD) { if (!ocdSince) ocdSince = now; if (now - ocdSince >= scaled(1000) && !fOCD) { fOCD = true; latchUntil = now + scaled(30000); event(F("FAULT"), F("discharge over-current"), current); } }
  else ocdSince = 0;
  if (current > I_OCC) { if (!occSince) occSince = now; if (now - occSince >= scaled(1000) && !fOCC) { fOCC = true; latchUntil = now + scaled(30000); event(F("FAULT"), F("charge over-current"), current); } }
  else occSince = 0;
  if ((fSCD || fOCD || fOCC) && (int32_t)(now - latchUntil) >= 0) {
    fSCD = fOCD = fOCC = false; ocdSince = occSince = 0;
    event(F("CLEAR"), F("over-current latch"), current);
  }

  bool otc = tempC < 0 || tempC > 45, otd = tempC < -20 || tempC > 60;
  if (otc != fOTC) { fOTC = otc; event(otc ? F("FAULT") : F("CLEAR"), F("charge temperature"), tempC); }
  if (otd != fOTD) { fOTD = otd; event(otd ? F("FAULT") : F("CLEAR"), F("discharge temperature"), tempC); }

  chgOn = !(fOV || fOCC || fSCD || fOCD || fOTC);
  dsgOn = !(fUV || fOCD || fSCD || fOTD);
  digitalWrite(PIN_CHG, chgOn);
  digitalWrite(PIN_DSG, dsgOn);
  digitalWrite(PIN_ALARM, !chgOn || !dsgOn);

  // balancing (decided on the measurement taken with bleeders off)
  bool charging = current > I_REST;
  bool resting = fabs(current) <= I_REST;
  bool allow = (charging || resting) && vmax > V_BAL_START && vmax - vmin > BAL_SPREAD && tempC < 45;
  for (uint8_t k = 0; k < 4; k++) bal[k] = allow && cell[k] > vmin + BAL_ABOVE;
}

void stateOfCharge(float dt, uint32_t now) {
  float dAh = fabs(current) < 0.05 ? 0 : current * dt / 3600.0;   // sensor noise floor
  if (dAh > 0) dAh *= 0.995;
  soc += dAh / capLearned * 100.0;
  ahSinceEmpty += dAh;
  if (soc > 100) soc = 100;
  if (soc < 0) soc = 0;
  float vmax = max(max(cell[0], cell[1]), max(cell[2], cell[3]));
  float vmin = min(min(cell[0], cell[1]), min(cell[2], cell[3]));
  static bool fullFlag = false, emptyFlag = false;
  // full: the charge tapered below 0.05 C at the top, or the over-voltage
  // protection has just ended the charge
  bool tapered = vmax >= 3.55 && current > 0 && current < 0.05 * CAP_AH;
  if ((tapered || (fOV && vmax >= 3.55)) && !fullFlag) {
    fullFlag = true;
    if (sawEmpty && ahSinceEmpty > 0.5 * CAP_AH) capLearned = ahSinceEmpty;
    soc = 100;
    Serial.print(F("FULL,learned_Ah=")); Serial.print(capLearned, 3);
    Serial.print(F(",SoH=")); Serial.println(100.0 * capLearned / CAP_AH, 1);
  }
  if (vmax < 3.45) fullFlag = false;
  if (vmin < 2.80 && current < 0 && !emptyFlag) {
    emptyFlag = true; sawEmpty = true; ahSinceEmpty = 0; soc = 0;
    Serial.println(F("EMPTY"));
  }
  if (vmin > 3.0) emptyFlag = false;
  // rest: trust the OCV only where the LFP curve is not flat
  if (fabs(current) <= I_REST) {
    if (!restSince) restSince = now;
    if (now - restSince >= scaled(1800000UL)) {
      if (vmin < 3.10) soc = min(soc, 10.0f);
      if (vmax > 3.40) soc = max(soc, 95.0f);
    }
  } else restSince = 0;
}

void report() {
  Serial.print(F("BMS,t=")); Serial.print((millis() - tStart) / 1000.0, 1);
  for (uint8_t k = 0; k < 4; k++) { Serial.print(F(",c")); Serial.print(k + 1); Serial.print('='); Serial.print(cell[k], 3); }
  Serial.print(F(",V=")); Serial.print(packV, 2);
  Serial.print(F(",I=")); Serial.print(current, 2);
  Serial.print(F(",T=")); Serial.print(tempC, 1);
  Serial.print(F(",SoC=")); Serial.print(soc, 1);
  Serial.print(F(",chg=")); Serial.print(chgOn);
  Serial.print(F(",dsg=")); Serial.print(dsgOn);
  Serial.print(F(",bal=")); for (uint8_t k = 0; k < 4; k++) Serial.print(bal[k]);
  Serial.println();
}

void setup() {
  Serial.begin(115200);
  for (uint8_t k = 0; k < 4; k++) pinMode(PIN_BAL[k], OUTPUT);
  pinMode(PIN_CHG, OUTPUT); pinMode(PIN_DSG, OUTPUT); pinMode(PIN_ALARM, OUTPUT); pinMode(PIN_LED, OUTPUT);
  ADCSRA = (ADCSRA & ~0x07) | 0x05;                 // ADC clock 16 MHz/32 = 500 kHz, 26 us
  Serial.println(F("4S LiFePO4 BMS v1.0.0 (projects/24)"));
  // Zero-current calibration: at reset both FETs are off, so no current can
  // flow. The sensor and ADC offset (half an LSB alone is 0.24 A here) would
  // otherwise make the coulomb counter drift and the rest test never pass.
  iZero = readOS(4, 64);
  if (fabs(iZero - 2.5) > 0.1) iZero = 2.5;        // implausible: keep the nominal
  Serial.print(F("current zero=")); Serial.print(iZero, 4); Serial.println(F(" V"));
  tStart = tCtl = tRep = millis();
  measureCells();
  measureCurrent();
}

void loop() {
  uint32_t now = millis();
  static uint8_t slow = 0;
  if (now - tCtl >= 10) {                          // 100 Hz: short-circuit needs speed
    float dt = (now - tCtl) / 1000.0;
    tCtl = now;
    measureCurrent();
    if (++slow >= 10) { slow = 0; measureCells(); }
    protect(now);
    stateOfCharge(dt, now);
  }
  if (now - tRep >= 1000) { tRep = now; report(); }
  digitalWrite(PIN_LED, (now / (chgOn && dsgOn ? 1000 : 150)) & 1);
}
