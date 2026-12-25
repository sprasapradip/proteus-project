/*
 * ============================================================================
 *  Three-phase SPWM inverter with V/f control          projects/19
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 1.0.0
 *
 *  Gate signals for a 3-phase, 2-level inverter running an induction motor
 *  with V/f. Each leg is driven by an IR2104 (or IR2184) half-bridge driver:
 *  one PWM input per leg, the driver makes the complementary pair with its
 *  built-in dead time (520 ns) and shoot-through lock-out, and its SD pin
 *  switches both MOSFETs/IGBTs off at once.
 *
 *  PWM
 *    All three 8-bit timers in fast PWM, prescaler 8, started together
 *    (GTCCR), one carrier for all legs: 7.81 kHz, 0.5 us per count.
 *      leg U  D6  (OC0A)      leg V  D9 (OC1A)      leg W  D11 (OC2A)
 *      D8     SD of all three drivers (high = enabled)
 *    Duty is limited to 4..251 counts, so no pulse is shorter than 2 us,
 *    four times the driver dead time (narrower pulses never switch fully).
 *    m = 1 is scaled to that range (128 +- 123), so even with third-harmonic
 *    injection at m = 1.155 the waveform reaches the limit without clipping.
 *  Sine
 *    DDS: a 32-bit phase accumulator advanced once per carrier period in the
 *    Timer1 overflow interrupt, 256-entry sine table, phases 120 deg apart.
 *    Optional third-harmonic injection (1/6 of the 3rd, the same on all three
 *    legs so it cancels line to line) lifts the line voltage by 15.5 % with
 *    the same DC bus (send 't').
 *  V/f
 *    m = (boost + (1 - boost) * f / 50 Hz) * mMax, boost 5 %, mMax 1.0, or
 *    1.155 with injection. Above 50 Hz: constant voltage (field weakening).
 *    Accel 10 Hz/s, decel 10 Hz/s. Direction change ramps through zero.
 *  Protection
 *    D7 FAULT input (desaturation / over-current comparator, active low):
 *      pin-change interrupt drops SD and stops the PWM within microseconds,
 *      latched. Wire it to the drivers' SD too for a pure hardware trip.
 *    DC bus (A1): decel pauses while Vdc > 1.15 x nominal (regenerated
 *      energy), trip above 1.25 x, under-voltage trip below 0.7 x.
 *    DC-link current (A2): trip above 15 A.
 *    Reset: button on A3, accepted only when RUN is off and FAULT is clear.
 *  Inputs
 *    A0 speed pot (0..60 Hz), D2 RUN (low = run), D4 DIR (low = reverse)
 *    D12 fault LED, D13 run LED. Serial 115200 status every 200 ms.
 * ============================================================================
 */
#include <avr/pgmspace.h>

const uint8_t PIN_RUN = 2, PIN_DIR = 4, PIN_FAULT = 7, PIN_SD = 8, PIN_RESET = A3;
const uint8_t LED_FAULT = 12, LED_RUN = 13;
const uint8_t A_SPEED = 0, A_VDC = 1, A_IDC = 2;
const float F_CARRIER = 16000000.0 / 8 / 256;      // 7812.5 Hz
const uint8_t D_MIN = 4, D_MAX = 251;              // 2 us minimum pulse
const float F_BASE = 50.0, F_MAX = 60.0, BOOST = 0.05;
const float ACCEL_HZS = 10.0, DECEL_HZS = 10.0;    // Hz/s
const float VDC_NOM = 311.0, K_VDC = 100.0 * 5.0 / 1023.0;   // 100:1 divider
const float K_IDC = 5.0 / 1023.0 / 0.2;            // 0.2 V/A shunt amplifier
const float I_TRIP = 15.0;

const int8_t SINE[256] PROGMEM = {   // round(127 sin(2 pi i / 256))
     0,    3,    6,    9,   12,   16,   19,   22,   25,   28,   31,   34,   37,   40,   43,   46,
    49,   51,   54,   57,   60,   63,   65,   68,   71,   73,   76,   78,   81,   83,   85,   88,
    90,   92,   94,   96,   98,  100,  102,  104,  106,  107,  109,  111,  112,  113,  115,  116,
   117,  118,  120,  121,  122,  122,  123,  124,  125,  125,  126,  126,  126,  127,  127,  127,
   127,  127,  127,  127,  126,  126,  126,  125,  125,  124,  123,  122,  122,  121,  120,  118,
   117,  116,  115,  113,  112,  111,  109,  107,  106,  104,  102,  100,   98,   96,   94,   92,
    90,   88,   85,   83,   81,   78,   76,   73,   71,   68,   65,   63,   60,   57,   54,   51,
    49,   46,   43,   40,   37,   34,   31,   28,   25,   22,   19,   16,   12,    9,    6,    3,
     0,   -3,   -6,   -9,  -12,  -16,  -19,  -22,  -25,  -28,  -31,  -34,  -37,  -40,  -43,  -46,
   -49,  -51,  -54,  -57,  -60,  -63,  -65,  -68,  -71,  -73,  -76,  -78,  -81,  -83,  -85,  -88,
   -90,  -92,  -94,  -96,  -98, -100, -102, -104, -106, -107, -109, -111, -112, -113, -115, -116,
  -117, -118, -120, -121, -122, -122, -123, -124, -125, -125, -126, -126, -126, -127, -127, -127,
  -127, -127, -127, -127, -126, -126, -126, -125, -125, -124, -123, -122, -122, -121, -120, -118,
  -117, -116, -115, -113, -112, -111, -109, -107, -106, -104, -102, -100,  -98,  -96,  -94,  -92,
   -90,  -88,  -85,  -83,  -81,  -78,  -76,  -73,  -71,  -68,  -65,  -63,  -60,  -57,  -54,  -51,
   -49,  -46,  -43,  -40,  -37,  -34,  -31,  -28,  -25,  -22,  -19,  -16,  -12,   -9,   -6,   -3,
};

// ---------------------------------------------------------------- ISR state
volatile uint32_t phaseAcc = 0, phaseInc = 0;
volatile uint16_t mQ8 = 0;            // modulation index x 256 (256 = 1.0)
volatile uint8_t thi = 0;             // third-harmonic injection on/off
volatile uint8_t reverse = 0;
volatile uint8_t tripped = 0;
volatile uint32_t ticks = 0;          // carrier periods since start

static inline uint8_t duty(int16_t s) {
  int16_t d = 128 + s;
  if (d < D_MIN) d = D_MIN;
  if (d > D_MAX) d = D_MAX;
  return (uint8_t)d;
}

void gatesOff() {                     // both switches of every leg off, at once
  PORTB &= ~_BV(0);                   // D8 SD low
  TCCR0A &= 0x0F; TCCR1A &= 0x0F; TCCR2A &= 0x0F;
  PORTD &= ~_BV(6);
  PORTB &= ~(_BV(1) | _BV(3));
}

void gatesOn() {
  TCCR0A |= _BV(COM0A1);
  TCCR1A |= _BV(COM1A1);
  TCCR2A |= _BV(COM2A1);
  PORTB |= _BV(0);                    // SD high: drivers enabled
}

// D7 (PCINT23): the fault comparator turns the drivers off within microseconds.
ISR(PCINT2_vect) {
  if (!(PIND & _BV(PIN_FAULT))) { gatesOff(); tripped = 1; }
}

ISR(TIMER1_OVF_vect) {
  ticks++;
  phaseAcc += phaseInc;
  uint8_t th = phaseAcc >> 24;
  uint8_t tv = th - (reverse ? -85 : 85);       // V lags U by 120 deg (85.33/256)
  uint8_t tw = th - (reverse ? 85 : -85);       // W lags V by 120 deg
  int16_t su = (int8_t)pgm_read_byte(&SINE[th]);
  int16_t sv = (int8_t)pgm_read_byte(&SINE[tv]);
  int16_t sw = (int8_t)pgm_read_byte(&SINE[tw]);
  if (thi) {                                    // + 1/6 of the 3rd harmonic
    int16_t s3 = (int8_t)pgm_read_byte(&SINE[(uint8_t)(th * 3)]) / 6;
    su += s3; sv += s3; sw += s3;               // common mode: cancels line to line
  }
  int16_t m = mQ8;
  OCR0A = duty((su * m) >> 8);
  OCR1A = duty((sv * m) >> 8);                  // OCR1AH stays 0 in 8-bit mode
  OCR2A = duty((sw * m) >> 8);
}

uint32_t msNow() {                              // Timer0 is busy with PWM
  noInterrupts();
  uint32_t t = ticks;
  interrupts();
  return (uint32_t)(t * 1000.0 / F_CARRIER);
}

void pwmInit() {
  digitalWrite(PIN_SD, LOW);
  pinMode(PIN_SD, OUTPUT);
  pinMode(6, OUTPUT); pinMode(9, OUTPUT); pinMode(11, OUTPUT);
  TIMSK0 = 0;                                   // no Arduino millis on Timer0
  GTCCR = _BV(TSM) | _BV(PSRASY) | _BV(PSRSYNC); // hold all prescalers
  TCCR0A = _BV(WGM01) | _BV(WGM00); TCCR0B = _BV(CS01);              // fast 8-bit, /8
  TCCR1A = _BV(WGM10);              TCCR1B = _BV(WGM12) | _BV(CS11); // fast 8-bit, /8
  TCCR2A = _BV(WGM21) | _BV(WGM20); TCCR2B = _BV(CS21);              // fast 8-bit, /8
  TCNT0 = 0; TCNT1 = 0; TCNT2 = 0;
  OCR0A = OCR1A = OCR2A = 128;
  gatesOff();
  TIMSK1 = _BV(TOIE1);
  PCICR |= _BV(PCIE2);                          // fault input on pin change
  PCMSK2 |= _BV(PCINT23);
  GTCCR = 0;                                    // start all three together
}

// ---------------------------------------------------------------- control
enum State : uint8_t { ST_STOP, ST_RUN, ST_TRIP };
const char *const STATE_NAME[] = { "STOP", "RUN", "TRIP" };
State state = ST_STOP;
float fOut = 0, fRef = 0;        // signed: negative = reverse
float vdc = VDC_NOM, idc = 0;
uint32_t tLast = 0, tReport = 0;
bool decelHold = false;

void setOutput(float f) {
  float a = fabs(f);
  // with injection the same law reaches 1.155 at base speed: rated motor
  // voltage from a 15.5 % smaller DC bus
  float mMax = thi ? 1.155 : 1.0;
  float m = (a <= F_BASE ? BOOST + (1 - BOOST) * a / F_BASE : 1.0) * mMax;
  if (a < 0.05) m = 0;
  // m = 1 means the full swing the duty limits allow: 128 +- 123 counts
  m *= (float)(D_MAX - 128) / 127.0;
  uint32_t inc = (uint32_t)(a / F_CARRIER * 4294967296.0);
  noInterrupts();
  phaseInc = inc;
  mQ8 = (uint16_t)(m * 256 + 0.5);
  reverse = f < 0;
  interrupts();
}

void trip(const char *why) {
  noInterrupts();
  gatesOff();
  tripped = 1;
  interrupts();
  if (state != ST_TRIP) { Serial.print(F("TRIP,")); Serial.println(why); }
  state = ST_TRIP;
  fOut = 0;
  setOutput(0);
}

void report() {
  Serial.print(F("VF,t=")); Serial.print(msNow() / 1000.0, 2);
  Serial.print(F(",fref=")); Serial.print(fRef, 2);
  Serial.print(F(",f=")); Serial.print(fOut, 2);
  Serial.print(F(",m=")); Serial.print(mQ8 / 256.0, 3);
  Serial.print(F(",Vdc=")); Serial.print(vdc, 0);
  Serial.print(F(",I=")); Serial.print(idc, 2);
  Serial.print(F(",thi=")); Serial.print(thi);
  Serial.print(F(",hold=")); Serial.print(decelHold);
  Serial.print(F(",state=")); Serial.println(STATE_NAME[state]);
}

void setup() {
  Serial.begin(115200);
  pinMode(PIN_RUN, INPUT_PULLUP);
  pinMode(PIN_DIR, INPUT_PULLUP);
  pinMode(PIN_FAULT, INPUT_PULLUP);
  pinMode(PIN_RESET, INPUT_PULLUP);
  pinMode(LED_FAULT, OUTPUT);
  pinMode(LED_RUN, OUTPUT);
  Serial.println(F("3-phase SPWM V/f inverter v1.0.0 (projects/19)"));
  Serial.flush();
  pwmInit();
}

void loop() {
  uint32_t now = msNow();
  if (now - tLast >= 10) {
    float dt = (now - tLast) / 1000.0;
    tLast = now;
    vdc = analogRead(A_VDC) * K_VDC;
    idc = analogRead(A_IDC) * K_IDC;
    if (tripped && state != ST_TRIP) trip("gate fault input");
    if (state != ST_TRIP) {
      if (idc > I_TRIP) trip("over-current");
      else if (vdc > 1.25 * VDC_NOM) trip("DC bus over-voltage");
      else if (vdc < 0.70 * VDC_NOM) trip("DC bus under-voltage");
    }

    bool run = !digitalRead(PIN_RUN);
    float sp = analogRead(A_SPEED) / 1023.0 * F_MAX;
    fRef = run ? (digitalRead(PIN_DIR) ? sp : -sp) : 0;

    if (state == ST_STOP && run) {
      state = ST_RUN;
      noInterrupts(); gatesOn(); interrupts();
    }
    if (state == ST_RUN) {
      // ramp towards fRef, through zero for a reversal
      float target = fRef;
      if (fOut != 0 && ((fOut > 0) != (target > 0)) && fabs(target) > 0.01) target = 0;
      bool decel = fabs(target) < fabs(fOut);
      decelHold = decel && vdc > 1.15 * VDC_NOM;     // regenerating: wait
      if (!decelHold) {
        float step = (decel ? DECEL_HZS : ACCEL_HZS) * dt;
        if (target > fOut + step) fOut += step;
        else if (target < fOut - step) fOut -= step;
        else fOut = target;
      }
      setOutput(fOut);
      if (!run && fabs(fOut) < 0.05) {
        state = ST_STOP;
        noInterrupts(); gatesOff(); interrupts();
        fOut = 0;
        setOutput(0);
      }
    }
    if (state == ST_TRIP && !digitalRead(PIN_RESET) && digitalRead(PIN_FAULT) && !run) {
      noInterrupts(); tripped = 0; interrupts();
      state = ST_STOP;
      Serial.println(F("RESET"));
    }
    digitalWrite(LED_RUN, state == ST_RUN);
    digitalWrite(LED_FAULT, state == ST_TRIP);
  }
  if (now - tReport >= 200) { tReport = now; report(); }
  while (Serial.available()) {
    if (Serial.read() == 't') {
      thi ^= 1;
      Serial.print(F("THI,")); Serial.println(thi);
    }
  }
}
