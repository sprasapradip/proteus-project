/*
 * ============================================================================
 *  DC motor speed control: PID with relay auto-tuning      projects/18
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 1.0.0
 *
 *  Speed loop at 100 Hz for a brushed DC motor with a quadrature encoder.
 *
 *  Speed measurement (M/T method)
 *    INT0 on encoder A (D2), B on D4 gives the direction. The ISR stores the
 *    edge count and the time of the last edge. Speed = edges / (time between
 *    the last edge of this period and the last edge of the previous one),
 *    so resolution stays good at low speed, where counting edges in a 10 ms
 *    window gives only a handful.
 *  PID
 *    u = Kff*r + Kp*e + I - D,   D on the measurement, low-pass filtered
 *    (Td/N, N = 8), integral clamped by back-calculation (Tt = sqrt(Ti*Td))
 *    so a stall can't wind it up. Setpoint ramp limits acceleration, and
 *    the integral is held while the ramp runs (feedforward tracks it).
 *  Auto-tune, two parts, stored in EEPROM
 *    1. Open-loop step (1.2 s): first-order model K, tau. They give the
 *       feedforward Kff = 1/K (volts for a speed) and Ka = tau/K (extra
 *       volts to accelerate), so the PID only has to correct model errors.
 *    2. Relay feedback (Astrom-Hagglund): u = u0 +- d with hysteresis eps.
 *       The loop oscillates at its ultimate period Tu; with the amplitude a
 *          Ku = 4 d / (pi * sqrt(a^2 - eps^2))
 *       PID gains from Ku and Tu with the chosen rule.
 *  Power stage
 *    D9 PWM 20 kHz (Timer1) to the H-bridge enable, D7/D8 IN1/IN2.
 *    Works with L298N or BTS7960 (IBT-2).
 *  Serial 115200
 *    s<rpm>   setpoint, e.g. s1500 or s-800
 *    t        auto-tune at the current setpoint (default 1500 rpm)
 *    r<1..3>  tuning rule: 1 Ziegler-Nichols, 2 some overshoot, 3 no overshoot
 *    g        print gains          x   stop
 *    Telemetry every 50 ms: PID,t_ms,sp,rpm,u_pct,mode
 * ============================================================================
 */
#include <EEPROM.h>
#include <math.h>

const uint8_t PIN_ENC_A = 2, PIN_ENC_B = 4, PIN_PWM = 9, PIN_IN1 = 7, PIN_IN2 = 8;
const float PPR = 100.0;                   // encoder lines (A rising edges per rev)
const uint16_t PWM_TOP = 799;              // 16 MHz / 800 = 20 kHz
const float DT = 0.010;                    // control period, s
const float RPM_MAX = 3000, ACCEL = 6000;  // rpm and rpm/s ramp limit

// ---------------------------------------------------------------- encoder
volatile int32_t encCount = 0;
volatile uint32_t encLastUs = 0;
volatile int8_t encDir = 1;

void encIsr() {
  int8_t d = digitalRead(PIN_ENC_B) ? -1 : 1;   // B high on A rising = reverse
  encDir = d;
  encCount += d;
  encLastUs = micros();
}

// ---------------------------------------------------------------- state
struct Gains { float kp, ki, kd, kff, ka; uint8_t rule; uint16_t magic; };
Gains G = { 0.02, 0.2, 0.0, 0.033, 0.0, 2, 0 };
const uint16_t MAGIC = 0x5D19;

enum Mode : uint8_t { M_STOP, M_RUN, M_TUNE };
const char *const MODE_NAME[] = { "STOP", "RUN", "TUNE" };
Mode mode = M_STOP;
float sp = 0, spRamp = 0, rpm = 0, u = 0, integ = 0, dFilt = 0, rpmPrev = 0;
int32_t cntPrev = 0;
uint32_t usPrevEdge = 0, tCtl = 0, tTel = 0, tNoEdge = 0;

// auto-tune: 0 stopping, 1 open-loop step (model), 2 relay (Ku, Tu)
uint8_t tunePhase = 0;
int16_t stepLog[120];                      // speed every 10 ms during the step
uint8_t stepN = 0;
float tuneSp, tuneU0, tuneD = 30, tuneEps;
int8_t relayState = 1;
uint8_t tuneCycles = 0;
uint32_t tuneLastRise = 0, tuneStart = 0;
float tuneMax, tuneMin, sumTu, sumA;

// ---------------------------------------------------------------- motor
void drive(float pct) {                    // -100..100
  if (pct > 100) pct = 100;
  if (pct < -100) pct = -100;
  digitalWrite(PIN_IN1, pct >= 0);
  digitalWrite(PIN_IN2, pct < 0);
  OCR1A = (uint16_t)(fabs(pct) / 100.0 * PWM_TOP);
}

void measureSpeed() {
  noInterrupts();
  int32_t c = encCount;
  uint32_t te = encLastUs;
  interrupts();
  int32_t n = c - cntPrev;
  if (n != 0) {
    uint32_t span = te - usPrevEdge;      // time covered by these n edges
    if (span > 0 && usPrevEdge != 0) rpm = (n / PPR) / (span * 1e-6) * 60.0;
    else rpm = (n / PPR) / DT * 60.0;
    usPrevEdge = te;
    cntPrev = c;
    tNoEdge = 0;
  } else if (++tNoEdge > 10) {             // no edge for 100 ms: stopped
    rpm = 0;
    usPrevEdge = 0;
  } else {
    // no new edge yet: the speed is at most one edge since the last one
    uint32_t since = micros() - usPrevEdge;
    float bound = (1.0 / PPR) / (since * 1e-6) * 60.0;
    if (usPrevEdge && fabs(rpm) > bound) rpm = rpm > 0 ? bound : -bound;
  }
}

// ---------------------------------------------------------------- PID
// Bumpless start: whatever ran before (stop, tune), the derivative filter and
// the previous measurement must start from now, or the D term kicks.
void pidReset() {
  integ = 0;
  dFilt = 0;
  rpmPrev = rpm;
  spRamp = rpm;                            // ramp from where the motor is
}

void pidStep() {
  float step = ACCEL * DT;                 // ramp the setpoint
  float before = spRamp;
  if (sp > spRamp + step) spRamp += step;
  else if (sp < spRamp - step) spRamp -= step;
  else spRamp = sp;
  float slope = (spRamp - before) / DT;    // rpm/s, for the acceleration feedforward

  float e = spRamp - rpm;
  float td = G.ki > 0 ? G.kd / G.kp : 0;
  float alpha = td > 0 ? (td / 8.0) / (td / 8.0 + DT) : 0;
  dFilt = alpha * dFilt + (1 - alpha) * G.kd * (rpm - rpmPrev) / DT;
  rpmPrev = rpm;

  // 2-DOF: feedforward gives the voltage the motor needs at this speed and
  // acceleration, the PID only corrects what the model gets wrong
  float v = G.kff * spRamp + G.ka * slope + G.kp * e + integ - dFilt;
  float uSat = constrain(v, -100.0f, 100.0f);
  // back-calculation anti-windup: bleed the integrator by the saturation excess
  float ti = G.ki > 0 ? G.kp / G.ki : 1;
  float tt = td > 0 ? sqrt(ti * td) : ti;
  // While the setpoint ramps, the feedforward does the tracking; the integral
  // is held so the start-up lag (static friction, current rise) doesn't
  // pile up in it and come out as overshoot when the ramp ends.
  if (slope == 0) integ += G.ki * e * DT;
  integ += (uSat - v) * DT / tt;
  u = uSat;
  drive(u);
}

void printGains();

// ---------------------------------------------------------------- auto-tune
void startTune() {
  tuneSp = (fabs(sp) > 100) ? sp : 1500;
  sp = spRamp = tuneSp;
  tuneStart = millis();
  tunePhase = 0;
  mode = M_TUNE;
  Serial.print(F("TUNE,start,sp=")); Serial.println(tuneSp, 0);
}

// Phase 1 result: first-order model rpm = K u / (tau s + 1)
void identifyModel() {
  float fin = 0;
  for (uint8_t k = stepN - 20; k < stepN; k++) fin += stepLog[k];
  fin /= 20;
  uint8_t k63 = 0;
  while (k63 < stepN && fabs(stepLog[k63]) < 0.632 * fabs(fin)) k63++;
  float tau = (k63 + 0.5) * DT;
  float kgain = fin / tuneU0;              // rpm per % (signed)
  G.kff = 1.0 / kgain;
  G.ka = tau * G.kff;                      // % per rpm/s
  Serial.print(F("TUNE,model,K=")); Serial.print(kgain, 3);
  Serial.print(F(",tau=")); Serial.print(tau, 3);
  Serial.print(F(",Kff=")); Serial.print(G.kff, 5);
  Serial.print(F(",Ka=")); Serial.println(G.ka, 6);
}

void startRelay() {
  tuneU0 = constrain(G.kff * tuneSp, -90.0f, 90.0f);
  float mag = fabs(tuneU0);
  tuneD = min(30.0f, min(100.0f - mag, mag) * 0.9f);
  tuneEps = fabs(tuneSp) * 0.01;           // 1 % hysteresis against noise
  relayState = 1;
  tuneCycles = 0;
  tuneMax = -1e9; tuneMin = 1e9; sumTu = sumA = 0;
  tuneLastRise = 0;
  tunePhase = 2;
  Serial.print(F("TUNE,relay,u0=")); Serial.print(tuneU0, 1);
  Serial.print(F(",d=")); Serial.println(tuneD, 1);
}

void finishTune(float tu, float a) {
  float ku = 4.0 * tuneD / (M_PI * sqrt(max(a * a - tuneEps * tuneEps, 1.0f)));   // %/rpm
  float kp, ti, td;
  switch (G.rule) {
    case 1:  kp = 0.6 * ku;  ti = tu / 2; td = tu / 8; break;   // Ziegler-Nichols
    case 3:  kp = 0.2 * ku;  ti = tu / 2; td = tu / 3; break;   // no overshoot
    default: kp = 0.33 * ku; ti = tu / 2; td = tu / 3; break;   // some overshoot
  }
  G.kp = kp; G.ki = kp / ti; G.kd = kp * td;
  G.magic = MAGIC;
  EEPROM.put(0, G);
  pidReset();
  Serial.print(F("TUNE,done,Ku=")); Serial.print(ku, 5);
  Serial.print(F(",Tu=")); Serial.print(tu, 4);
  Serial.print(F(",a=")); Serial.println(a, 1);
  printGains();
  mode = M_RUN;
}

void tuneStep() {
  if (millis() - tuneStart > 25000) {
    Serial.println(F("TUNE,failed,timeout"));
    mode = M_STOP; drive(0); return;
  }
  if (tunePhase == 0) {                    // let the motor stop first
    drive(0); u = 0;
    if (fabs(rpm) < 20) {
      tuneU0 = tuneSp / RPM_MAX * 100.0;   // open-loop step of about half voltage
      stepN = 0;
      tunePhase = 1;
    }
    return;
  }
  if (tunePhase == 1) {
    u = tuneU0;
    drive(u);
    stepLog[stepN++] = (int16_t)rpm;
    if (stepN >= 120) { identifyModel(); startRelay(); }
    return;
  }
  float e = tuneSp - rpm;
  float sgn = tuneSp < 0 ? -1 : 1;
  if (relayState > 0 && e * sgn < -tuneEps) relayState = -1;
  else if (relayState < 0 && e * sgn > tuneEps) {
    relayState = 1;
    uint32_t now = millis();
    if (tuneLastRise) {
      float a = (tuneMax - tuneMin) / 2;
      if (tuneCycles >= 2) { sumTu += (now - tuneLastRise) / 1000.0; sumA += a; }
      tuneCycles++;
    }
    tuneLastRise = now;
    tuneMax = -1e9; tuneMin = 1e9;
    if (tuneCycles >= 6) { finishTune(sumTu / 4, sumA / 4); return; }
  }
  if (rpm > tuneMax) tuneMax = rpm;
  if (rpm < tuneMin) tuneMin = rpm;
  u = tuneU0 + sgn * relayState * tuneD;
  drive(u);
}

void printGains() {
  Serial.print(F("GAINS,Kp=")); Serial.print(G.kp, 5);
  Serial.print(F(",Ki=")); Serial.print(G.ki, 5);
  Serial.print(F(",Kd=")); Serial.print(G.kd, 6);
  Serial.print(F(",Kff=")); Serial.print(G.kff, 5);
  Serial.print(F(",Ka=")); Serial.print(G.ka, 6);
  Serial.print(F(",rule=")); Serial.println(G.rule);
}

// ---------------------------------------------------------------- serial
char cmd[16];
uint8_t cmdLen = 0;

void command(const char *c) {
  switch (c[0]) {
    case 's': sp = constrain(atof(c + 1), -RPM_MAX, RPM_MAX);
              if (mode == M_STOP) { mode = M_RUN; pidReset(); }
              break;
    case 't': startTune(); break;
    case 'r': G.rule = constrain(atoi(c + 1), 1, 3); EEPROM.put(0, G); printGains(); break;
    case 'g': printGains(); break;
    case 'x': mode = M_STOP; sp = spRamp = 0; u = 0; integ = 0; drive(0); break;
  }
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_ENC_A, INPUT_PULLUP);
  pinMode(PIN_ENC_B, INPUT_PULLUP);
  pinMode(PIN_IN1, OUTPUT);
  pinMode(PIN_IN2, OUTPUT);
  pinMode(PIN_PWM, OUTPUT);
  TCCR1A = _BV(COM1A1) | _BV(WGM11);       // fast PWM, TOP = ICR1
  TCCR1B = _BV(WGM13) | _BV(WGM12) | _BV(CS10);
  ICR1 = PWM_TOP;
  drive(0);
  attachInterrupt(digitalPinToInterrupt(PIN_ENC_A), encIsr, RISING);
  Gains saved;
  EEPROM.get(0, saved);
  if (saved.magic == MAGIC) G = saved;
  Serial.println(F("DC motor PID with relay auto-tune v1.0.0 (projects/18)"));
  printGains();
  tCtl = tTel = millis();
}

void loop() {
  uint32_t now = millis();
  if (now - tCtl >= 10) {
    tCtl += 10;
    measureSpeed();
    if (mode == M_RUN) pidStep();
    else if (mode == M_TUNE) tuneStep();
    else drive(0);
  }
  if (now - tTel >= 50) {
    tTel = now;
    Serial.print(F("PID,")); Serial.print(now);
    Serial.print(','); Serial.print(spRamp, 0);
    Serial.print(','); Serial.print(rpm, 1);
    Serial.print(','); Serial.print(u, 1);
    Serial.print(','); Serial.println(MODE_NAME[mode]);
  }
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (cmdLen) { cmd[cmdLen] = 0; command(cmd); cmdLen = 0; }
    } else if (cmdLen < sizeof cmd - 1) cmd[cmdLen++] = c;
  }
}
