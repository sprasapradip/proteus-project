/*
 * ============================================================================
 *  Synchro-check relay and auto-synchroniser (ANSI 25)     projects/25
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 1.0.0
 *
 *  Paralleling a generator (a micro hydro set, a diesel) with the grid:
 *  the breaker may close only when voltage, frequency and phase match,
 *  otherwise the machine is jerked into step with a torque that can shear
 *  a coupling.
 *
 *  Measurement
 *    D2 (INT0) bus zero crossings, D3 (INT1) generator zero crossings,
 *    each time-stamped with Timer1 at 0.5 us. Every bus cycle:
 *      f_bus, f_gen   from the last 8 periods (zero-crossing jitter averages out)
 *      slip  s = f_gen - f_bus                (+ = generator faster)
 *      angle d = 360 (t_gen - t_bus) / T_bus  (deg, generator ahead > 0)
 *    A0 / A1 bus / generator voltage (precision rectifier, 230 V = 2.30 V)
 *  Closing window (synchro-check)
 *    |dV| <= 5 %,  0 < s <= 0.20 Hz (generator slightly faster, so it takes
 *    load instead of motoring), |d| <= 20 deg
 *  Breaker-time compensation (the part that makes it a synchroniser)
 *    The breaker takes T_CB = 80 ms from the close command to the main
 *    contacts touching. With slip s the angle moves 360 s T_CB degrees in
 *    that time, so the command is issued T_CB before the predicted zero
 *    crossing of d, timed to the microsecond:
 *      t_zero = -d / (360 s)      issue at t_zero - T_CB
 *  Auto mode: governor RAISE/LOWER pulses (D4/D5) steer the slip to
 *    +0.10 Hz, AVR RAISE/LOWER pulses (D6/D7) bring dV inside 2 %.
 *    Pulse length proportional to the error, every 1 s.
 *  Dead bus: bus < 10 % and generator healthy -> close at once (option).
 *  Outputs: D8 breaker CLOSE (500 ms pulse), D9 "in window" LED,
 *    D10 mode input (low = check only, no regulation), D13 heartbeat.
 *  Serial 115200: SYNC line every 200 ms, CLOSE event with the angle.
 * ============================================================================
 */
#include <math.h>

const uint8_t PIN_RAISE_F = 4, PIN_LOWER_F = 5, PIN_RAISE_V = 6, PIN_LOWER_V = 7;
const uint8_t PIN_CLOSE = 8, PIN_WIN = 9, PIN_MODE = 10, PIN_LED = 13;
const float DV_MAX = 0.05, SLIP_MAX = 0.20, SLIP_TARGET = 0.10, ANGLE_MAX = 20.0;
const float T_CB = 0.080;                          // breaker closing time, s
const bool DEAD_BUS_CLOSE = true;
const float K_V = 100.0 * 5.0 / 1023.0;            // 230 V = 2.30 V

// ---------------------------------------------------------------- capture
volatile uint16_t ovf = 0;
const uint8_t NP = 8;                              // periods averaged (160 ms)
struct Edges { volatile uint32_t last, per[NP]; volatile uint8_t n, head; volatile uint32_t ms; };
Edges busE = { 0, { 0 }, 0, 0, 0 }, genE = { 0, { 0 }, 0, 0, 0 };
volatile uint8_t newBus = 0;

ISR(TIMER1_OVF_vect) { ovf++; }

static inline uint32_t stamp() {
  uint16_t lo = TCNT1, hi = ovf;
  if ((TIFR1 & _BV(TOV1)) && lo < 0x8000) hi++;
  return ((uint32_t)hi << 16) | lo;
}
static void record(Edges &e, uint32_t t) {
  uint32_t p = t - e.last;
  e.last = t;
  if (p > 36000UL && p < 46000UL) {               // 43.5 .. 55.5 Hz in 0.5 us ticks
    e.per[e.head] = p; e.head = (e.head + 1) & (NP - 1);
    if (e.n < NP) e.n++;
  }
  e.ms = millis();
}
void busIsr() { record(busE, stamp()); newBus = 1; }
void genIsr() { record(genE, stamp()); }

float freqOf(Edges &e) {
  uint32_t s = 0;
  noInterrupts();
  for (uint8_t k = 0; k < NP; k++) s += e.per[k];
  interrupts();
  return NP * 2000000.0 / s;
}

// ---------------------------------------------------------------- state
float fBus = 50, fGen = 50, slip = 0, angle = 0, vBus = 0, vGen = 0, dV = 0;
bool inWindow = false, closed = false, autoMode = true;
bool closePending = false;
uint32_t closeAtUs = 0, closePulseEnd = 0, tReg = 0, tRep = 0, tStart = 0;
float angleAtCmd = 0, slipAtCmd = 0;
uint32_t pulseEnd[4] = { 0, 0, 0, 0 };
const uint8_t PULSE_PIN[4] = { PIN_RAISE_F, PIN_LOWER_F, PIN_RAISE_V, PIN_LOWER_V };

void pulse(uint8_t k, uint16_t ms) {
  digitalWrite(PULSE_PIN[k], HIGH);
  pulseEnd[k] = millis() + ms;
}

void closeBreaker(const __FlashStringHelper *why) {
  digitalWrite(PIN_CLOSE, HIGH);
  closePulseEnd = millis() + 500;
  closed = true;
  closePending = false;
  Serial.print(F("CLOSE,by=")); Serial.print(why);
  Serial.print(F(",angle_at_command=")); Serial.print(angleAtCmd, 1);
  Serial.print(F(",slip=")); Serial.print(slipAtCmd, 3);
  Serial.print(F(",predicted_at_contact=")); Serial.print(angleAtCmd + 360.0 * slipAtCmd * T_CB, 1);
  Serial.print(F(",t=")); Serial.println((millis() - tStart) / 1000.0, 3);
}

void evaluate() {
  noInterrupts();
  uint32_t tb = busE.last, tg = genE.last;
  uint8_t nb = busE.n, ng = genE.n;
  interrupts();
  if (nb < NP || ng < NP) return;
  fBus = freqOf(busE);
  fGen = freqOf(genE);
  slip = fGen - fBus;
  float tBus = 2000000.0 / fBus;                   // ticks per bus period
  // the latest generator edge relative to this bus edge: if it came earlier
  // the generator is ahead, so the angle is minus the time difference
  int32_t dt = (int32_t)(tg - tb);
  angle = -360.0 * dt / tBus;
  while (angle > 180) angle -= 360;
  while (angle <= -180) angle += 360;

  dV = vBus > 1 ? (vGen - vBus) / vBus : 0;
  inWindow = fabs(dV) <= DV_MAX && slip > 0 && slip <= SLIP_MAX && fabs(angle) <= ANGLE_MAX;
  digitalWrite(PIN_WIN, inWindow);

  // schedule the close command T_CB ahead of the zero crossing of the angle
  if (!closed && !closePending && fabs(dV) <= DV_MAX && slip > 0.005 && slip <= SLIP_MAX && angle < 0) {
    float tZero = -angle / (360.0 * slip);          // s until d = 0
    float tIssue = tZero - T_CB;
    if (tIssue >= 0 && tIssue < 0.025) {            // falls within this cycle
      closePending = true;
      closeAtUs = micros() + (uint32_t)(tIssue * 1e6);
      angleAtCmd = angle + 360.0 * slip * tIssue;
      slipAtCmd = slip;
    }
  }
}

void regulate() {
  if (!autoMode || closed || vGen < 50) return;
  float ds = SLIP_TARGET - slip;                   // + = need more speed
  if (fabs(ds) > 0.03) pulse(ds > 0 ? 0 : 1, (uint16_t)constrain(fabs(ds) * 1000, 50, 600));
  if (fabs(dV) > 0.02) pulse(dV < 0 ? 2 : 3, (uint16_t)constrain(fabs(dV) * 4000, 50, 600));
}

void setup() {
  Serial.begin(115200);
  for (uint8_t k = 0; k < 4; k++) pinMode(PULSE_PIN[k], OUTPUT);
  pinMode(PIN_CLOSE, OUTPUT); pinMode(PIN_WIN, OUTPUT); pinMode(PIN_LED, OUTPUT);
  pinMode(PIN_MODE, INPUT_PULLUP);
  TCCR1A = 0; TCCR1B = _BV(CS11); TIMSK1 = _BV(TOIE1);   // 0.5 us ticks
  attachInterrupt(digitalPinToInterrupt(2), busIsr, RISING);
  attachInterrupt(digitalPinToInterrupt(3), genIsr, RISING);
  Serial.println(F("Synchro-check relay / auto-synchroniser 25 v1.0.0 (projects/25)"));
  tStart = tReg = tRep = millis();
}

void loop() {
  uint32_t now = millis();
  autoMode = digitalRead(PIN_MODE);
  vBus = analogRead(A0) * K_V;
  vGen = analogRead(A1) * K_V;

  if (newBus) { newBus = 0; evaluate(); }
  if (closePending && (int32_t)(micros() - closeAtUs) >= 0) {
    if (inWindow || fabs(angle) <= ANGLE_MAX + 10) closeBreaker(F("sync"));
    else closePending = false;
  }
  // dead bus: no bus voltage and no bus zero crossings, generator healthy
  noInterrupts(); uint32_t lastBus = busE.ms; interrupts();
  bool busDead = vBus < 23 && (int32_t)(now - lastBus) > 100;
  if (DEAD_BUS_CLOSE && !closed && busDead && vGen > 0.9 * 230 && genE.n >= NP) {
    angleAtCmd = 0; slipAtCmd = 0;
    closeBreaker(F("dead-bus"));
  }

  for (uint8_t k = 0; k < 4; k++) if (pulseEnd[k] && (int32_t)(now - pulseEnd[k]) >= 0) { digitalWrite(PULSE_PIN[k], LOW); pulseEnd[k] = 0; }
  if (closePulseEnd && (int32_t)(now - closePulseEnd) >= 0) { digitalWrite(PIN_CLOSE, LOW); closePulseEnd = 0; }
  if (now - tReg >= 1000) { tReg = now; regulate(); }
  if (now - tRep >= 200) {
    tRep = now;
    Serial.print(F("SYNC,fbus=")); Serial.print(fBus, 3);
    Serial.print(F(",fgen=")); Serial.print(fGen, 3);
    Serial.print(F(",slip=")); Serial.print(slip, 3);
    Serial.print(F(",angle=")); Serial.print(angle, 1);
    Serial.print(F(",Vbus=")); Serial.print(vBus, 0);
    Serial.print(F(",Vgen=")); Serial.print(vGen, 0);
    Serial.print(F(",win=")); Serial.print(inWindow);
    Serial.print(F(",mode=")); Serial.print(autoMode ? F("AUTO") : F("CHECK"));
    Serial.print(F(",closed=")); Serial.println(closed);
  }
  digitalWrite(PIN_LED, (now / 500) & 1);
}
