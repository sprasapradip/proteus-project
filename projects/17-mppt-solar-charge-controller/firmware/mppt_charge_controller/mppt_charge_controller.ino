/*
 * ============================================================================
 *  MPPT solar charge controller (synchronous buck)      projects/17
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 1.0.0
 *
 *  PV string (up to 75 V) -> synchronous buck -> 12 V lead-acid battery.
 *
 *  Tracking
 *    - Perturb & observe with an adaptive step (default), or incremental
 *      conductance ('a' toggles). Both run every 50 ms on averaged readings.
 *    - Global scan: duty swept from 20 % to 95 % to find the true maximum
 *      when power drops suddenly (shading, a cloud edge) and every 10 minutes,
 *      so a partly shaded string with two peaks is not stuck on the small one.
 *  Charging (lead-acid, 3 stage)
 *    BULK        MPPT, all the power the panel gives
 *    ABSORPTION  battery held at 14.4 V (temperature compensated,
 *                -5 mV/C/cell) until the current falls to 2 % of C or 2 h
 *    FLOAT       13.6 V (compensated), back to BULK below 12.6 V
 *  Protection
 *    night / no PV (Vpv < Vbat + 0.5 V) -> converter off
 *    battery over-voltage 15.5 V, over-temperature 50 C, charge current limit
 *  Power stage
 *    D9  OC1A high-side gate (IR2104 IN), phase-correct PWM 25 kHz
 *    D10 OC1B low-side gate, inverted with dead time (synchronous rectifier,
 *        switched off below 0.5 A so current can't flow back from the battery)
 *    D8  driver enable (IR2104 SD)
 *  Sensing
 *    A0 PV volts (100k/6k8), A1 PV amps (ACS712-20A), A2 battery volts
 *    (100k/22k), A3 battery amps (ACS712-20A), A4 battery NTC (10k B3950)
 *  Serial 115200: one CSV line per second, 'a' algorithm, 's' scan now
 * ============================================================================
 */
#include <math.h>

#ifndef TIME_SCALE_PERCENT
#define TIME_SCALE_PERCENT 100     // 100 = real time; smaller = faster timers
#endif
#ifndef BATTERY_AH
#define BATTERY_AH 100.0
#endif

// ---------------------------------------------------------------- hardware
const uint8_t PIN_HS = 9, PIN_LS = 10, PIN_EN = 8, PIN_LED = 13;
const uint8_t A_VPV = 0, A_IPV = 1, A_VBAT = 2, A_IBAT = 3, A_NTC = 4;
const float K_VPV = 5.0 * (106.8 / 6.8) / 1023.0;
const float K_VBAT = 5.0 * (122.0 / 22.0) / 1023.0;
const float K_ACS = 5.0 / 1023.0 / 0.100;   // ACS712-20A: 100 mV/A
const uint16_t TOP = 320;                   // 16 MHz / (2*320) = 25 kHz
const uint8_t DEAD = 4;                     // counts, 2 x 62.5 ns each side
const uint16_t D_MIN = TOP * 20 / 100, D_MAX = TOP * 95 / 100;

// ---------------------------------------------------------------- settings
const float V_ABS = 14.4, V_FLOAT = 13.6, V_REBULK = 12.6, V_BAT_MAX = 15.5;
const float TEMP_COMP = -0.005 * 6;         // V per C for a 12 V battery
const float I_CHARGE_MAX = 20.0, T_MAX = 50.0;
const float I_TAIL = 0.02 * BATTERY_AH;
const uint32_t ABS_MAX_MS = 2UL * 3600UL * 1000UL;
const uint32_t SCAN_PERIOD_MS = 600000UL;
const uint16_t MPPT_PERIOD_MS = 50;

static uint32_t scaled(uint32_t ms) { return ms * TIME_SCALE_PERCENT / 100; }

// ---------------------------------------------------------------- state
enum Mode : uint8_t { M_NIGHT, M_BULK, M_ABS, M_FLOAT, M_SCAN, M_FAULT };
const char *const MODE_NAME[] = { "NIGHT", "BULK", "ABSORPTION", "FLOAT", "SCAN", "FAULT" };
Mode mode = M_NIGHT, resumeMode = M_BULK;
bool incCond = false;
uint16_t duty = D_MIN;
float vpv, ipv, vbat, ibat, tbat = 25;
float pPrev = 0, vPrev = 0, iPrev = 0;
int8_t dir = 1;
unsigned long tMppt, tReport, tMode, tScanLast, tWake, tStart;
float pBestRecent = 0;
// scan
uint16_t scanD, scanBestD;
float scanBestP;
char faultMsg[24] = "";
float energyWh = 0;

// ---------------------------------------------------------------- power stage
void pwmInit() {
  digitalWrite(PIN_EN, LOW);
  pinMode(PIN_EN, OUTPUT);
  pinMode(PIN_HS, OUTPUT);
  pinMode(PIN_LS, OUTPUT);
  TCCR1A = _BV(WGM11);                                 // phase correct, TOP = ICR1
  TCCR1B = _BV(WGM13) | _BV(CS10);
  ICR1 = TOP;
  OCR1A = 0;
  OCR1B = TOP;
}

void setSync(bool on) {                                // low-side switch on/off
  if (on) TCCR1A |= _BV(COM1B1) | _BV(COM1B0);         // inverting
  else { TCCR1A &= ~(_BV(COM1B1) | _BV(COM1B0)); digitalWrite(PIN_LS, LOW); }
}

void converterOn() {
  TCCR1A |= _BV(COM1A1);
  digitalWrite(PIN_EN, HIGH);
}

void converterOff() {
  digitalWrite(PIN_EN, LOW);
  TCCR1A &= ~(_BV(COM1A1) | _BV(COM1B1) | _BV(COM1B0));
  digitalWrite(PIN_HS, LOW);
  digitalWrite(PIN_LS, LOW);
}

void setDuty(int32_t d) {
  if (d < D_MIN) d = D_MIN;
  if (d > D_MAX) d = D_MAX;
  duty = d;
  noInterrupts();
  OCR1A = duty;
  OCR1B = duty + DEAD < TOP ? duty + DEAD : TOP;
  interrupts();
}

// ---------------------------------------------------------------- sensing
float avgRead(uint8_t ch) {
  uint16_t s = 0;
  for (uint8_t k = 0; k < 8; k++) s += analogRead(ch);
  return s / 8.0;
}

void measure() {
  vpv = avgRead(A_VPV) * K_VPV;
  ipv = (avgRead(A_IPV) - 511.5) * K_ACS;
  vbat = avgRead(A_VBAT) * K_VBAT;
  ibat = (avgRead(A_IBAT) - 511.5) * K_ACS;
  float r = avgRead(A_NTC);                            // NTC to GND, 10k to 5 V
  if (r > 5 && r < 1018) {
    float rntc = 10000.0 * r / (1023.0 - r);
    tbat = 1.0 / (1.0 / 298.15 + log(rntc / 10000.0) / 3950.0) - 273.15;
  }
  if (ipv < 0) ipv = 0;
}

float vTarget(float v25) { return v25 + TEMP_COMP * (tbat - 25.0); }

// ---------------------------------------------------------------- tracking
void mpptStep() {
  float p = vpv * ipv;
  if (ipv < 0.05) {                                    // open circuit: no information,
    setDuty(duty + 2);                                 // walk down from Voc to the knee
    dir = 1;
  } else if (!incCond) {                               // perturb & observe
    float dp = p - pPrev;
    if (dp < 0) dir = -dir;
    float rel = fabs(dp) / max(p, 1.0f);
    int16_t step = 1 + (int16_t)(min(rel / 0.05f, 1.0f) * 5);   // 1..6 counts
    setDuty(duty + dir * step);
  } else {                                             // incremental conductance
    float dv = vpv - vPrev, di = ipv - iPrev;
    if (fabs(dv) < 0.05) {
      // The last step didn't move the operating point (first step, or the
      // load line is flat): probe again in the same direction.
      setDuty(duty + dir);
    } else {
      // dP/dV = I + V dI/dV; normalised by I it is zero at the MPP:
      //   n = 1 + (V/I) (dI/dV)   n > 0: left of the MPP, n < 0: right of it
      float n = 1.0 + (vpv / ipv) * (di / dv);
      int16_t step = 1 + (int16_t)min(fabs(n) * 5.0f, 5.0f);
      if (fabs(n) < 0.05) { dir = -dir; step = 1; }    // at the MPP: 1-count dither
      else dir = n > 0 ? -1 : 1;                       // raise V = lower duty
      setDuty(duty + dir * step);
    }
  }
  pPrev = p; vPrev = vpv; iPrev = ipv;
}

void startScan(const char *why) {
  resumeMode = (mode == M_SCAN) ? resumeMode : mode;
  mode = M_SCAN;
  scanD = D_MIN;
  scanBestP = -1;
  setDuty(scanD);
  Serial.print(F("SCAN,start,")); Serial.println(why);
  tScanLast = millis();
}

void scanStep() {
  float p = vpv * ipv;
  if (p > scanBestP) { scanBestP = p; scanBestD = scanD; }
  scanD += TOP / 50;                                   // 2 % steps
  if (scanD > D_MAX) {
    setDuty(scanBestD);
    mode = resumeMode;
    pPrev = 0;
    pBestRecent = scanBestP;
    Serial.print(F("SCAN,done,best_W=")); Serial.print(scanBestP, 1);
    Serial.print(F(",D=")); Serial.println(scanBestD * 100.0 / TOP, 1);
  } else {
    setDuty(scanD);
  }
}

// Voltage-limited charging: lower the duty (move towards Voc) to hold vbat.
void cvStep(float target) {
  float err = target - vbat;
  int16_t step = (int16_t)constrain(err * 40.0, -4.0, 2.0);
  if (step == 0) step = err > 0 ? 1 : -1;
  setDuty(duty + step);
}

void enterMode(Mode m) {
  if (m == mode) return;
  Serial.print(F("MODE,")); Serial.print(MODE_NAME[mode]);
  Serial.print(F("->")); Serial.println(MODE_NAME[m]);
  mode = m;
  tMode = millis();
}

void fault(const char *why) {
  converterOff();
  strncpy(faultMsg, why, sizeof faultMsg - 1);
  enterMode(M_FAULT);
  Serial.print(F("FAULT,")); Serial.println(why);
}

void report() {
  float ppv = vpv * ipv;
  energyWh += ppv * (millis() - tReport) / 3600000.0;
  Serial.print(F("MPPT,t=")); Serial.print((millis() - tStart) / 1000.0, 1);
  Serial.print(F(",Vpv=")); Serial.print(vpv, 2);
  Serial.print(F(",Ipv=")); Serial.print(ipv, 2);
  Serial.print(F(",Ppv=")); Serial.print(ppv, 1);
  Serial.print(F(",Vbat=")); Serial.print(vbat, 2);
  Serial.print(F(",Ibat=")); Serial.print(ibat, 2);
  Serial.print(F(",T=")); Serial.print(tbat, 1);
  Serial.print(F(",D=")); Serial.print(duty * 100.0 / TOP, 1);
  Serial.print(F(",mode=")); Serial.print(MODE_NAME[mode]);
  Serial.print(F(",algo=")); Serial.print(incCond ? F("INC") : F("PO"));
  Serial.print(F(",Wh=")); Serial.println(energyWh, 2);
  tReport = millis();
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_LED, OUTPUT);
  pwmInit();
  converterOff();
  Serial.println(F("MPPT solar charge controller v1.0.0 (projects/17)"));
  tStart = tMppt = tReport = tMode = millis();
}

void loop() {
  unsigned long now = millis();
  if (now - tMppt >= MPPT_PERIOD_MS) {
    tMppt = now;
    measure();

    if (mode != M_FAULT) {
      if (vbat > V_BAT_MAX) fault("battery over-voltage");
      else if (tbat > T_MAX) fault("battery over-temp");
    }

    switch (mode) {
      case M_NIGHT:
        if (vpv > vbat + 1.0) {
          if (!tWake) tWake = now;
          if (now - tWake >= scaled(5000)) {
            setDuty(vbat / vpv * TOP + 4);             // start near Voc, D = Vbat/Vpv
            converterOn();
            setSync(false);
            enterMode(vbat < V_FLOAT ? M_BULK : M_FLOAT);
            tScanLast = now;
            startScan("wake");
          }
        } else tWake = 0;
        break;

      case M_SCAN:
        scanStep();
        break;

      case M_BULK:
      case M_ABS:
      case M_FLOAT: {
        if (vpv < vbat + 0.5) { converterOff(); enterMode(M_NIGHT); tWake = 0; break; }
        setSync(ibat > 0.5);                           // diode mode at light load
        float vLimit = mode == M_FLOAT ? vTarget(V_FLOAT) : vTarget(V_ABS);
        if (ibat > I_CHARGE_MAX) setDuty(duty - 2);   // current limit
        else if (mode == M_BULK) {
          if (vbat >= vLimit) enterMode(M_ABS);
          else {
            mpptStep();
            float p = vpv * ipv;
            if (p > pBestRecent) pBestRecent = p;
            if (p < 0.7 * pBestRecent && pBestRecent > 5) startScan("power drop");
            else if (now - tScanLast >= scaled(SCAN_PERIOD_MS)) startScan("periodic");
            pBestRecent *= 0.999;                      // forget slowly
          }
        } else {
          // Voltage loop near the set point; if the panel can't hold it there
          // (cloud, evening) track the maximum power instead.
          bool atLimit = vbat >= vLimit - 0.05;
          if (atLimit) cvStep(vLimit);
          else mpptStep();
          if (mode == M_ABS && ((atLimit && ibat < I_TAIL) || now - tMode >= scaled(ABS_MAX_MS)))
            enterMode(M_FLOAT);
          if (mode == M_FLOAT && vbat < V_REBULK) enterMode(M_BULK);
        }
        break;
      }
      case M_FAULT:
        break;
    }
  }
  if (now - tReport >= 1000) report();
  digitalWrite(PIN_LED, mode == M_FAULT ? (now / 200) & 1 : mode != M_NIGHT);
  while (Serial.available()) {
    char c = Serial.read();
    if (c == 'a') { incCond = !incCond; Serial.println(incCond ? F("ALGO,INC") : F("ALGO,PO")); }
    if (c == 's' && mode == M_BULK) startScan("manual");
  }
}
