/*
 * ============================================================================
 *  Generator automatic voltage regulator (AVR) with limiters    projects/30
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 1.0.0
 *
 *  Static excitation controller for a small synchronous generator (a
 *  diesel set or a hydro unit, 50 Hz). The field is fed by a one-quadrant
 *  IGBT chopper from an 80 V DC supply (a PMG or the station battery);
 *  field resistance 10 ohm, so the ceiling current is 8 A. Rated field
 *  current: 2.0 A at no load, about 4.3 A at full load, 0.8 pf.
 *
 *  Sensing
 *    A0  terminal voltage from a PT, rated = 1.0 V rms on the 2.5 V bias
 *        (offset measured at boot, with the machine stopped)
 *    A1  field current, shunt amplifier 0.5 V/A
 *    Both sampled in turn at 6400/s (3200 each). Voltage: true rms over each
 *    actual cycle, between interpolated rising zero crossings, which also
 *    gives the frequency.
 *  Control (two loops)
 *    Outer: PI on voltage error -> field current reference (every cycle)
 *    Inner: PI on field current -> chopper duty, 1 kHz, gains from the
 *      field time constant (pole-zero cancellation, 50 ms closed loop)
 *  Limiters and protection
 *    Soft start: the set point ramps 0 -> 1 pu over 4 s after RUN (D4).
 *    V/Hz: below 48 Hz the set point falls in proportion to frequency, so
 *      the generator and any transformer don't over-flux and the engine can
 *      recover; field off below 20 Hz.
 *    OEL (over-excitation limiter): field heating per IEEE C50.13,
 *      sum of ((If/If_cont)^2 - 1) dt; at 33.7 (209 % for 10 s, 146 % for
 *      30 s, 125 % for 60 s, 113 % for 120 s) the field current is held at
 *      If_cont = 4.7 A until the field has cooled.
 *    Loss of sensing: V < 0.2 pu while the field current is above 1.2 x
 *      its no-load value for 0.5 s -> field off and alarm (otherwise the
 *      AVR drives the field to ceiling on a blown PT fuse).
 *    Overvoltage: V > 1.2 pu for 1 s -> field breaker trip (D7, latched).
 *  Pins: D3 chopper gate (Timer2 PWM 7.8 kHz), D4 RUN, D7 field breaker
 *    trip, D8 limiter active, D2 reset. Serial 115200, AVR line every 500 ms.
 * ============================================================================
 */
#include <math.h>

const float V_COUNTS_PU = 1.0 / (5.0 / 1024.0);     // 1 pu = 1.0 V rms = 204.8 counts
const float A_PER_COUNT = (5.0 / 1024.0) / 0.5;     // field amps per count
const float IF_NL = 2.0, IF_CONT = 4.7, IF_MAX = 8.0;
const float OEL_K = 33.7;
const float KP_V = 6.0, KI_V = 30.0;                // A per pu, A per pu s
const float KP_I = 2.5, KI_I = 2.5;                 // duty per A, duty per A s (Tdo 1 s, 8 A/duty)
const uint8_t PIN_PWM = 3, PIN_RUN = 4, PIN_BRK = 7, PIN_LIM = 8, PIN_RESET = 2;

// ---------------------------------------------------------------- sampling
volatile int16_t vOff = 512;
volatile uint8_t ch = 0;
volatile int32_t ssq = 0;
volatile uint16_t nS = 0, sinceX = 0;
volatile int16_t prevV = 0;
volatile bool armed = false;
volatile float lastCross = 0;                       // fractional sample index
volatile uint32_t sampleNo = 0;
volatile int32_t cyc_ssq = 0;
volatile uint16_t cyc_n = 0;
volatile float cyc_period = 64;
volatile uint8_t cycReady = 0;
volatile int32_t ifAcc = 0;
volatile uint8_t ifN = 0;
volatile int32_t blk_ssq = 0;                       // fallback when there are no crossings
volatile uint16_t blk_n = 0;
volatile int32_t rawAcc = 0;
volatile uint16_t rawN = 0;

ISR(TIMER1_COMPA_vect) {
  int16_t raw = ADC;
  uint8_t c = ch;
  ch ^= 1;
  ADMUX = (ADMUX & 0xF0) | ch;
  ADCSRA |= _BV(ADSC);
  if (c == 1) { ifAcc += raw; ifN++; return; }

  rawAcc += raw; rawN++;
  int16_t x = raw - vOff;
  sampleNo++;
  ssq += (int32_t)x * x; nS++;
  blk_ssq += (int32_t)x * x; blk_n++;
  if (x < -12) armed = true;                        // hysteresis: about 6 % of rated
  if (armed && prevV < 0 && x >= 0) {
    float cross = (sampleNo - 1) + (float)(-prevV) / (x - prevV);
    float per = cross - lastCross;
    lastCross = cross;
    armed = false;
    if (per > 40 && per < 170) {                    // 19..80 Hz
      cyc_ssq = ssq; cyc_n = nS; cyc_period = per; cycReady = 1;
    }
    ssq = 0; nS = 0; sinceX = 0;
  }
  prevV = x;
  if (++sinceX > 400) { sinceX = 400; ssq = 0; nS = 0; }
}

// ---------------------------------------------------------------- state
float vpu = 0, freq = 0, ifA = 0, ifRef = 0, duty = 0;
float vInt = 0, iInt = 0, vSet = 0, heat = 0;
bool running = false, tripped = false, oel = false, vhz = false, lostSense = false, haveFreq = false;
uint32_t tRun = 0, tLos = 0, tOv = 0, tCycle = 0, tInner = 0, tRep = 0, tBoot = 0;
char why[24] = "";

void fieldOff(const char *reason, bool breaker) {
  tripped = true;
  strncpy(why, reason, sizeof why - 1);
  duty = 0; OCR2B = 0;
  if (breaker) digitalWrite(PIN_BRK, HIGH);
  Serial.print(F("TRIP,")); Serial.print(reason);
  Serial.print(F(",V=")); Serial.print(vpu, 3);
  Serial.print(F(",If=")); Serial.println(ifA, 2);
}

void voltageLoop(float dt) {
  // set point: soft start, then V/Hz
  float target = running ? min(1.0f, (millis() - tRun) / 4000.0f) : 0;
  vhz = false;
  if (haveFreq && freq < 48.0) { target = min(target, freq / 48.0f); vhz = true; }
  if (haveFreq && freq < 20.0) target = 0;
  vSet = target;

  float e = vSet - vpu;
  vInt += KI_V * e * dt;
  float lim = oel ? IF_CONT : IF_MAX;
  vInt = constrain(vInt, 0.0f, lim);
  ifRef = constrain(KP_V * e + vInt, 0.0f, lim);
  if (!running) { vInt = 0; ifRef = 0; }
}

void currentLoop(float dt) {
  if (tripped) { duty = 0; OCR2B = 0; return; }
  float e = ifRef - ifA;
  iInt += KI_I * e * dt;
  iInt = constrain(iInt, 0.0f, 1.0f);
  duty = constrain(KP_I * e + iInt, 0.0f, 1.0f);
  OCR2B = (uint8_t)(duty * 255 + 0.5);
}

void protections(float dt, uint32_t now) {
  // OEL: field heating against the IEEE C50.13 short-time capability
  float x = ifA / IF_CONT;
  heat += (x * x - 1) * dt;
  if (heat < 0) heat = 0;
  if (!oel && heat >= OEL_K) { oel = true; Serial.print(F("OEL,limiting If to ")); Serial.println(IF_CONT, 1); }
  if (oel && heat <= 0.5 * OEL_K && ifRef < 0.95 * IF_CONT) { oel = false; Serial.println(F("OEL,released")); }

  bool settled = running && now - tRun > 5000;
  if (settled && vpu < 0.2 && ifA > 1.2 * IF_NL) {
    if (!tLos) tLos = now;
    if (now - tLos >= 500 && !tripped) { lostSense = true; fieldOff("loss of sensing", false); }
  } else tLos = 0;

  if (vpu > 1.2) {
    if (!tOv) tOv = now;
    if (now - tOv >= 1000 && !tripped) fieldOff("overvoltage", true);
  } else tOv = 0;
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_PWM, OUTPUT); pinMode(PIN_BRK, OUTPUT); pinMode(PIN_LIM, OUTPUT);
  pinMode(PIN_RUN, INPUT); pinMode(PIN_RESET, INPUT_PULLUP);
  TCCR2A = _BV(COM2B1) | _BV(WGM21) | _BV(WGM20);    // fast PWM on D3
  TCCR2B = _BV(CS21);                                // 7.8 kHz
  OCR2B = 0;
  ADMUX = _BV(REFS0);
  ADCSRA = _BV(ADEN) | _BV(ADPS2) | _BV(ADPS0);      // /32
  ADCSRA |= _BV(ADSC);
  TCCR1A = 0; TCCR1B = _BV(WGM12) | _BV(CS10);
  OCR1A = 16000000 / 6400 - 1;
  TIMSK1 = _BV(OCIE1A);
  // offset of the voltage channel, machine stopped
  delay(200);
  noInterrupts(); rawAcc = 0; rawN = 0; interrupts();
  delay(200);
  noInterrupts(); vOff = (rawAcc + rawN / 2) / rawN; interrupts();
  Serial.println(F("Generator AVR v1.0.0 (projects/30): soft start, V/Hz, OEL, loss of sensing, OV"));
  Serial.print(F("offset ")); Serial.println(vOff);
  tBoot = tCycle = tInner = tRep = millis();
}

void loop() {
  uint32_t now = millis();

  bool run = digitalRead(PIN_RUN);
  if (run && !running && !tripped) { running = true; tRun = now; Serial.println(F("RUN,soft start")); }
  if (!run && running) { running = false; Serial.println(F("STOP")); }

  // a full cycle measured: voltage loop
  if (cycReady) {
    noInterrupts();
    int32_t s = cyc_ssq; uint16_t n = cyc_n; float p = cyc_period;
    cycReady = 0;
    interrupts();
    vpu = sqrt((float)s / n) / V_COUNTS_PU;
    freq = 3200.0 / p;
    haveFreq = true;
    float dt = (now - tCycle) / 1000.0;
    tCycle = now;
    voltageLoop(min(dt, 0.05f));
    noInterrupts(); blk_ssq = 0; blk_n = 0; interrupts();
  } else if (now - tCycle > 100) {                  // no crossings: low or lost voltage
    noInterrupts();
    int32_t s = blk_ssq; uint16_t n = blk_n;
    blk_ssq = 0; blk_n = 0;
    interrupts();
    vpu = n ? sqrt((float)s / n) / V_COUNTS_PU : 0;
    haveFreq = false;
    tCycle = now;
    voltageLoop(0.1);
  }

  if (now - tInner >= 1) {
    float dt = (now - tInner) / 1000.0;
    tInner = now;
    noInterrupts();
    int32_t a = ifAcc; uint8_t n = ifN;
    ifAcc = 0; ifN = 0;
    interrupts();
    if (n) ifA = (float)a / n * A_PER_COUNT;
    currentLoop(dt);
    protections(dt, now);
  }

  digitalWrite(PIN_LIM, oel || vhz);
  if (tripped && !digitalRead(PIN_RESET)) {
    tripped = false; lostSense = false; heat = 0; oel = false;
    vInt = iInt = 0;
    digitalWrite(PIN_BRK, LOW);
    running = false;
    Serial.println(F("RESET"));
  }
  if (now - tRep >= 500) {
    tRep = now;
    Serial.print(F("AVR,t=")); Serial.print((now - tBoot) / 1000.0, 1);
    Serial.print(F(",V=")); Serial.print(vpu, 3);
    Serial.print(F(",Vset=")); Serial.print(vSet, 3);
    Serial.print(F(",f=")); Serial.print(haveFreq ? freq : 0, 2);
    Serial.print(F(",If=")); Serial.print(ifA, 2);
    Serial.print(F(",Ifref=")); Serial.print(ifRef, 2);
    Serial.print(F(",duty=")); Serial.print(duty * 100, 0);
    Serial.print(F(",heat=")); Serial.print(heat, 1);
    Serial.print(F(",lim=")); Serial.print(oel ? F("OEL") : vhz ? F("VHZ") : F("-"));
    Serial.print(F(",trip=")); Serial.println(tripped ? why : "-");
  }
}
