/*
 * ============================================================================
 *  Battery state estimation: EKF SoC + bias, R0 and capacity  projects/34
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 0.9.0 (research baseline, continues projects/24)
 *
 *  Project 24's BMS counts coulombs and learns capacity from full cycles.
 *  Coulomb counting drifts with any current-sensor offset and never knows
 *  where it started. Here an extended Kalman filter corrects it from the
 *  cell voltage, through an equivalent-circuit model:
 *      V = OCV(SoC) + V1 + R0 I         (I > 0 charging)
 *      dV1/dt = -V1 / tau + I R1 / tau
 *  States: x = [SoC, V1, b], b = current-sensor offset (A), so the filter
 *  also learns the offset that makes coulomb counting drift. Only works
 *  where OCV has a slope: the README shows how LFP's flat curve and its
 *  hysteresis defeat it.
 *  Also
 *    R0 from current steps: dV/dI over |dI| > 10 A, averaged.
 *    Capacity: at the end of every 10 min rest (V1 has relaxed) the SoC is
 *      read straight from the OCV curve. Between two such rest points at
 *      least 40 % of SoC apart, C = Ah counted / dSoC. (Using the EKF's own
 *      SoC for this fails: with the wrong capacity in its model, the EKF's
 *      SoC lags the truth and the estimate comes out near the old value.)
 *  Chemistry: LFP (default) or NMC (-DCHEM_NMC), 100 Ah cell.
 *  Front end
 *    A0  cell voltage through a difference amplifier: (V - 2.5) x 2, so the
 *        2.5 - 5.0 V cell range fills the ADC (2.44 mV of cell per count);
 *        oversampled about 40 times per step
 *    A1  current, 20 mV/A on a 2.5 V bias (+-100 A)
 *  Time: one step per second of battery time. -DSIM_X=200 runs the battery
 *  200 times faster than real time (for the simulator test).
 *  Serial 115200: SOC line every 60 s of battery time.
 * ============================================================================
 */
#include <math.h>

#ifndef SIM_X
#define SIM_X 1
#endif
#ifndef CAP_AH
#define CAP_AH 100.0
#endif
const uint32_t STEP_US = 1000000UL / SIM_X;       // real time per battery second

#ifdef CHEM_NMC
const char CHEM[] = "NMC";
const float OCV_T[11] = { 3.00, 3.45, 3.55, 3.62, 3.68, 3.75, 3.84, 3.93, 4.02, 4.10, 4.20 };
const float R0_NOM = 0.0010, R1 = 0.0006, TAU = 60.0;
#else
const char CHEM[] = "LFP";
const float OCV_T[11] = { 2.90, 3.20, 3.255, 3.28, 3.29, 3.30, 3.305, 3.32, 3.33, 3.34, 3.45 };
const float R0_NOM = 0.0008, R1 = 0.0005, TAU = 60.0;
#endif

float ocv(float s, float *slope) {
  s = constrain(s, 0.0f, 1.0f);
  float p = s * 10;
  uint8_t k = (uint8_t)p;
  if (k >= 10) k = 9;
  float sl = (OCV_T[k + 1] - OCV_T[k]) * 10;      // V per unit SoC
  if (slope) *slope = sl;
  return OCV_T[k] + (p - k) * (OCV_T[k + 1] - OCV_T[k]);
}

// ---------------------------------------------------------------- EKF
float x[3] = { 0.5, 0, 0 };                        // SoC, V1, bias
float P[3][3] = { { 0.09, 0, 0 }, { 0, 1e-4, 0 }, { 0, 0, 1.0 } };
const float Q[3] = { 1e-10, 1e-7, 1e-7 };
const float R_MEAS = 4e-6;                         // (2 mV)^2
float capAh = CAP_AH, r0 = R0_NOM;
float coulomb = 0.5;                               // plain coulomb count, for comparison

void ekfStep(float iMeas, float vMeas, float dt) {
  float a = exp(-dt / TAU);
  float k1 = dt / (3600.0 * capAh);
  float ic = iMeas - x[2];
  // predict
  x[0] += ic * k1;
  x[1] = a * x[1] + R1 * (1 - a) * ic;
  // P = A P A' + Q, A = [[1,0,-k1],[0,a,-R1(1-a)],[0,0,1]]
  float A[3][3] = { { 1, 0, -k1 }, { 0, a, -R1 * (1 - a) }, { 0, 0, 1 } };
  float T[3][3], Pn[3][3];
  for (uint8_t i = 0; i < 3; i++)
    for (uint8_t j = 0; j < 3; j++) {
      float s = 0;
      for (uint8_t k = 0; k < 3; k++) s += A[i][k] * P[k][j];
      T[i][j] = s;
    }
  for (uint8_t i = 0; i < 3; i++)
    for (uint8_t j = 0; j < 3; j++) {
      float s = 0;
      for (uint8_t k = 0; k < 3; k++) s += T[i][k] * A[j][k];
      Pn[i][j] = s + (i == j ? Q[i] : 0);
    }
  // update with the terminal voltage
  float slope;
  float yhat = ocv(x[0], &slope) + x[1] + r0 * (iMeas - x[2]);
  float H[3] = { slope, 1, -r0 };
  float PH[3];
  for (uint8_t i = 0; i < 3; i++) PH[i] = Pn[i][0] * H[0] + Pn[i][1] * H[1] + Pn[i][2] * H[2];
  float S = H[0] * PH[0] + H[1] * PH[1] + H[2] * PH[2] + R_MEAS;
  float e = vMeas - yhat;
  for (uint8_t i = 0; i < 3; i++) x[i] += PH[i] / S * e;
  for (uint8_t i = 0; i < 3; i++)
    for (uint8_t j = 0; j < 3; j++) P[i][j] = Pn[i][j] - PH[i] * PH[j] / S;
  x[0] = constrain(x[0], 0.0f, 1.0f);
}

// ---------------------------------------------------------------- R0, capacity
float lastI = 0, lastV = 0;
uint8_t r0N = 0;
bool anchored = false;
float anchorSoc = 0, ahSince = 0;
uint16_t restS = 0;
float restSum = 0, iOffset = 0;                    // the sensor's reading at rest is its offset

float socFromOcv(float v) {                        // invert the table
  if (v <= OCV_T[0]) return 0;
  for (uint8_t k = 0; k < 10; k++)
    if (v <= OCV_T[k + 1]) return (k + (v - OCV_T[k]) / (OCV_T[k + 1] - OCV_T[k])) / 10.0;
  return 1;
}

void r0Step(float i, float v) {
  float di = i - lastI;
  if (fabs(di) > 10.0 && fabs(lastI - i) < 200) {
    float est = (v - lastV) / di;
    if (est > 0.0001 && est < 0.01) {
      r0 = r0N < 3 ? (r0 * r0N + est) / (r0N + 1) : 0.8 * r0 + 0.2 * est;
      if (r0N < 255) r0N++;
      Serial.print(F("R0,")); Serial.print(est * 1000, 3); Serial.print(F(" mohm step, estimate "));
      Serial.println(r0 * 1000, 3);
    }
  }
  lastI = i; lastV = v;
}

void capStep(float iRaw, float v, float dt) {
  // raw current: the EKF's bias state also soaks up capacity error, so it
  // can't be used to decide what "rest" is or to correct the Ah count
  ahSince += (iRaw - iOffset) * dt / 3600.0;
  if (fabs(iRaw) < 2.0) { if (restS < 65535) restS++; restSum += iRaw; } else { restS = 0; restSum = 0; }
  if (restS != 600) return;                        // exactly once per rest
  iOffset = restSum / 600;
  float sRest = socFromOcv(v);
  Serial.print(F("REST,ocv_soc=")); Serial.print(sRest * 100, 1);
  Serial.print(F(",offset_A=")); Serial.println(iOffset, 3);
  if (!anchored) { anchored = true; anchorSoc = sRest; ahSince = 0; return; }
  float ds = sRest - anchorSoc;
  if (fabs(ds) >= 0.4) {
    float c = ahSince / ds;
    Serial.print(F("CAP,dAh=")); Serial.print(ahSince, 1);
    Serial.print(F(",dSoC=")); Serial.print(ds * 100, 1);
    Serial.print(F(",capacity_Ah=")); Serial.println(c, 1);
    if (c > 0.5 * CAP_AH && c < 1.2 * CAP_AH) capAh = 0.5 * capAh + 0.5 * c;
    anchorSoc = sRest; ahSince = 0;
  }
}

// ---------------------------------------------------------------- main
uint32_t tStep, nSteps = 0;
int32_t accV = 0, accI = 0;
uint16_t nV = 0, nI = 0;                           // separate counts: a step can end between the two reads
uint8_t chSel = 0;

void setup() {
  Serial.begin(115200);
  // the belief at start: 80 % (a BMS that lost its state, or a new pack)
  x[0] = 0.80; coulomb = 0.80;
  Serial.print(F("Battery EKF v0.9.0 (projects/34), ")); Serial.print(CHEM);
  Serial.print(F(", ")); Serial.print(CAP_AH, 0); Serial.print(F(" Ah, SIM_X ")); Serial.println(SIM_X);
  tStep = micros();
}

void loop() {
  // oversample both channels until the step is due
  int v = analogRead(chSel ? A1 : A0);
  if (chSel) { accI += v; nI++; } else { accV += v; nV++; }
  chSel ^= 1;
  if (micros() - tStep < STEP_US) return;
  tStep += STEP_US;
  if (!nV || !nI) return;
  float vAdc = (float)accV / nV * (5.0 / 1024.0);
  float iAdc = (float)accI / nI * (5.0 / 1024.0);
  accV = accI = 0; nV = nI = 0;
  float vCell = vAdc / 2.0 + 2.5;
  float iMeas = (iAdc - 2.5) / 0.020;
  const float dt = 1.0;
  nSteps++;

  r0Step(iMeas, vCell);
  ekfStep(iMeas, vCell, dt);
  coulomb += iMeas * dt / (3600.0 * CAP_AH);
  capStep(iMeas, vCell, dt);

  if (nSteps % 60 == 0) {
    Serial.print(F("SOC,t_min=")); Serial.print(nSteps / 60);
    Serial.print(F(",V=")); Serial.print(vCell, 4);
    Serial.print(F(",I=")); Serial.print(iMeas, 2);
    Serial.print(F(",soc_ekf=")); Serial.print(x[0] * 100, 2);
    Serial.print(F(",sigma=")); Serial.print(sqrt(P[0][0]) * 100, 2);
    Serial.print(F(",soc_cc=")); Serial.print(coulomb * 100, 2);
    Serial.print(F(",bias=")); Serial.print(x[2], 3);
    Serial.print(F(",R0_mohm=")); Serial.print(r0 * 1000, 3);
    Serial.print(F(",cap=")); Serial.println(capAh, 1);
  }
}
