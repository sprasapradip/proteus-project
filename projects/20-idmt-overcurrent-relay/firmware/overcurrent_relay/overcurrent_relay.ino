/*
 * ============================================================================
 *  Numerical overcurrent relay, IDMT + instantaneous + earth fault
 *  (ANSI 51 / 50 / 51N)                                   projects/20
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 1.0.0
 *
 *  Measurement
 *    A0 phase CT, A1 residual (earth) CT, each through an interposing CT and
 *    burden: 1 A secondary = 50 mV rms, around a 2.5 V bias (34 A rms max,
 *    so a 25 x fault on a 1 A pick-up still doesn't clip).
 *    32 samples per 50 Hz cycle per channel (Timer1, 3200 conversions/s).
 *    A recursive (sliding) full-cycle DFT gives the fundamental phasor after
 *    every sample. It is exact in integers, so it never drifts, and like a
 *    real numerical relay it rejects harmonics and most of a DC offset.
 *  Elements
 *    51   phase IDMT, IEC 60255-151 or IEEE C37.112 curves
 *    50   phase high-set, instantaneous (one cycle of measurement)
 *    51N  earth-fault IDMT (or definite time)
 *    The IDMT timer integrates 1/t(M) every 5 ms, so it follows a current
 *    that changes during the fault (dynamic behaviour of IEC 60255-151).
 *    Pick-up at 1.0 x Is, drop-off at 0.95 x Is, instantaneous reset.
 *  Curves  t = TMS * k / (M^a - 1)          (IEC)
 *          t = TD  * (A / (M^p - 1) + B)    (IEEE)
 *    SI 0.14/0.02  VI 13.5/1  EI 80/2  LTI 120/1
 *    MI 0.0515/0.02/0.114   IVI 19.61/2/0.491   IEI 28.2/2/0.1217
 *  Outputs
 *    D7 trip relay (latched), D8 pick-up LED, D9 trip LED,
 *    D10 phase flag, D11 earth flag. D2 reset button.
 *  Event record: last 4 trips in EEPROM (element, current, time).
 *  Serial 115200, settings (phase / earth):
 *    c<n> / C<n>  curve 0 SI 1 VI 2 EI 3 LTI 4 MI 5 IVI 6 IEI 7 DT
 *    t<x> / T<x>  TMS (IEC/IEEE) or delay in s (DT)
 *    p<A> / P<A>  pick-up, primary amps      h<A>  high-set, primary amps
 *    s  settings   e  event record   r  reset
 * ============================================================================
 */
#include <EEPROM.h>
#include <math.h>

const float CT_RATIO = 100.0;                 // 100/1 A
const float A_PER_COUNT = (5.0 / 1024.0) / 0.050;   // secondary amps per count
const uint8_t N = 32;                         // samples per cycle
const uint8_t PIN_TRIP = 7, LED_PU = 8, LED_TRIP = 9, LED_PH = 10, LED_E = 11, PIN_RESET = 2;

// ---------------------------------------------------------------- curves
struct Curve { const char *name; float a, k, b; uint8_t ieee; };
const Curve CURVES[] = {
  { "IEC-SI", 0.02, 0.14, 0, 0 }, { "IEC-VI", 1.0, 13.5, 0, 0 },
  { "IEC-EI", 2.0, 80.0, 0, 0 },  { "IEC-LTI", 1.0, 120.0, 0, 0 },
  { "IEEE-MI", 0.02, 0.0515, 0.114, 1 }, { "IEEE-VI", 2.0, 19.61, 0.491, 1 },
  { "IEEE-EI", 2.0, 28.2, 0.1217, 1 }, { "DT", 0, 0, 0, 2 },
};

struct Settings {
  uint8_t curveP, curveE;
  float tmsP, tmsE, pickP, pickE, highP;
  uint16_t magic;
};
Settings S = { 0, 7, 0.1, 0.5, 100.0, 20.0, 1500.0, 0 };   // SI TMS 0.1, Is 100 A, 50 at 15 x, 51N DT 0.5 s 20 A
const uint16_t MAGIC = 0x5E20;

// ---------------------------------------------------------------- sampling
int16_t cosT[N], sinT[N];                     // Q14
volatile int16_t bufP[N], bufE[N];
volatile int32_t reP, imP, reE, imE;          // sliding DFT accumulators
volatile int16_t offP = 512, offE = 512;
volatile uint8_t idx = 0, ch = 0;
volatile int32_t dcP, dcE;                    // for the bias tracker
volatile uint16_t dcN;

ISR(TIMER1_COMPA_vect) {
  int16_t raw = ADC;
  ADMUX = (ADMUX & 0xF0) | (ch ? 0 : 1);
  ADCSRA |= _BV(ADSC);
  if (ch == 0) {                              // phase sample
    int16_t x = raw - offP;
    int16_t old = bufP[idx];
    bufP[idx] = x;
    reP += (int32_t)(x - old) * cosT[idx];
    imP += (int32_t)(x - old) * sinT[idx];
    dcP += raw;
  } else {                                    // earth sample, then next index
    int16_t x = raw - offE;
    int16_t old = bufE[idx];
    bufE[idx] = x;
    reE += (int32_t)(x - old) * cosT[idx];
    imE += (int32_t)(x - old) * sinT[idx];
    dcE += raw;
    dcN++;
    if (++idx >= N) idx = 0;
  }
  ch ^= 1;
}

// fundamental rms in secondary amps from a DFT accumulator pair
float rmsOf(int32_t re, int32_t im) {
  float r = re / 16384.0, i = im / 16384.0;
  return sqrt(r * r + i * i) * 2.0 / N / M_SQRT2 * A_PER_COUNT;
}

// ---------------------------------------------------------------- elements
struct Element { float acc; bool picked; uint32_t tPick; };
Element eP = { 0, false, 0 }, eE = { 0, false, 0 };
bool tripped = false;
uint32_t tLast = 0, tReport = 0;
float iP = 0, iE = 0;                         // primary amps

float operateTime(uint8_t c, float tms, float m) {   // seconds at a constant M
  const Curve &cv = CURVES[c];
  if (cv.ieee == 2) return tms;                       // definite time
  float d = pow(m, cv.a) - 1.0;
  if (d <= 0) return 1e9;
  return cv.ieee ? tms * (cv.k / d + cv.b) : tms * cv.k / d;
}

struct Event { uint8_t element; float amps, mult, secs; uint32_t at; };

const int EV_BASE = 100, EV_COUNT = 1000;     // 4 records from address 100

void logEvent(uint8_t element, float amps, float mult, float secs) {
  uint8_t n = EEPROM.read(EV_COUNT);
  Event ev = { element, amps, mult, secs, millis() };
  EEPROM.put(EV_BASE + (n % 4) * sizeof(Event), ev);
  EEPROM.write(EV_COUNT, n + 1);
}

const char *const ELEMENT_NAME[] = { "51", "50", "51N" };

void trip(uint8_t element, float amps, float pick, uint32_t tPick) {
  if (tripped) return;
  tripped = true;
  digitalWrite(PIN_TRIP, HIGH);
  digitalWrite(LED_TRIP, HIGH);
  digitalWrite(element == 2 ? LED_E : LED_PH, HIGH);
  float secs = (millis() - tPick) / 1000.0;
  Serial.print(F("TRIP,element=")); Serial.print(ELEMENT_NAME[element]);
  Serial.print(F(",I=")); Serial.print(amps, 1);
  Serial.print(F(",M=")); Serial.print(amps / pick, 2);
  Serial.print(F(",t=")); Serial.println(secs, 3);
  logEvent(element, amps, amps / pick, secs);
}

void runElement(Element &e, uint8_t curve, float tms, float pick, float amps, float dt, uint8_t id) {
  float m = amps / pick;
  if (!e.picked && m >= 1.0) { e.picked = true; e.tPick = millis(); }
  if (e.picked && m < 0.95) { e.picked = false; e.acc = 0; }   // instantaneous reset
  if (!e.picked || tripped) return;
  e.acc += dt / operateTime(curve, tms, m);
  if (e.acc >= 1.0) trip(id, amps, pick, e.tPick);
}

// ---------------------------------------------------------------- settings
void printSettings() {
  Serial.print(F("SET,51=")); Serial.print(CURVES[S.curveP].name);
  Serial.print(F(",TMS=")); Serial.print(S.tmsP, 3);
  Serial.print(F(",Is=")); Serial.print(S.pickP, 1);
  Serial.print(F(",50=")); Serial.print(S.highP, 0);
  Serial.print(F(",51N=")); Serial.print(CURVES[S.curveE].name);
  Serial.print(F(",TMS=")); Serial.print(S.tmsE, 3);
  Serial.print(F(",Ie=")); Serial.println(S.pickE, 1);
}

void printEvents() {
  uint8_t n = EEPROM.read(EV_COUNT);
  Serial.print(F("EVENTS,count=")); Serial.println(n);
  for (uint8_t k = 0; k < 4 && k < n; k++) {      // newest first
    Event ev;
    EEPROM.get(EV_BASE + ((n - 1 - k) % 4) * sizeof(Event), ev);
    Serial.print(F("EV,")); Serial.print(ELEMENT_NAME[ev.element % 3]);
    Serial.print(','); Serial.print(ev.amps, 1);
    Serial.print(','); Serial.print(ev.mult, 2);
    Serial.print(','); Serial.println(ev.secs, 3);
  }
}

void resetRelay() {
  tripped = false;
  eP.acc = eE.acc = 0;
  eP.picked = eE.picked = false;
  digitalWrite(PIN_TRIP, LOW);
  digitalWrite(LED_TRIP, LOW);
  digitalWrite(LED_PH, LOW);
  digitalWrite(LED_E, LOW);
  Serial.println(F("RESET"));
}

char cmd[16];
uint8_t cmdLen = 0;
void command(char *c) {
  float v = atof(c + 1);
  switch (c[0]) {
    case 'c': S.curveP = constrain((int)v, 0, 7); break;
    case 'C': S.curveE = constrain((int)v, 0, 7); break;
    case 't': if (v > 0) S.tmsP = v; break;
    case 'T': if (v > 0) S.tmsE = v; break;
    case 'p': if (v > 0) S.pickP = v; break;
    case 'P': if (v > 0) S.pickE = v; break;
    case 'h': if (v > 0) S.highP = v; break;
    case 'e': printEvents(); return;
    case 'r': resetRelay(); return;
    case 's': printSettings(); return;
    default: return;
  }
  S.magic = MAGIC;
  EEPROM.put(0, S);
  printSettings();
}

void setup() {
  Serial.begin(115200);
  for (uint8_t n = 0; n < N; n++) {
    cosT[n] = (int16_t)(16384.0 * cos(2 * M_PI * n / N));
    sinT[n] = (int16_t)(-16384.0 * sin(2 * M_PI * n / N));
  }
  pinMode(PIN_TRIP, OUTPUT); pinMode(LED_PU, OUTPUT); pinMode(LED_TRIP, OUTPUT);
  pinMode(LED_PH, OUTPUT); pinMode(LED_E, OUTPUT);
  pinMode(PIN_RESET, INPUT_PULLUP);
  Settings saved;
  EEPROM.get(0, saved);
  if (saved.magic == MAGIC) S = saved;
  if (EEPROM.read(EV_COUNT + 1) != 0x5A) { EEPROM.write(EV_COUNT, 0); EEPROM.write(EV_COUNT + 1, 0x5A); }

  ADMUX = _BV(REFS0);
  ADCSRA = _BV(ADEN) | _BV(ADPS2) | _BV(ADPS1);   // /64, 52 us per conversion
  ADCSRA |= _BV(ADSC);
  TCCR1A = 0;
  TCCR1B = _BV(WGM12) | _BV(CS10);
  OCR1A = 16000000 / 3200 - 1;                    // 3200 conversions/s
  TIMSK1 = _BV(OCIE1A);
  Serial.println(F("Numerical overcurrent relay 50/51/51N v1.0.0 (projects/20)"));
  printSettings();
  tLast = tReport = millis();
}

void loop() {
  uint32_t now = millis();
  if (now - tLast >= 5) {                         // a quarter cycle
    float dt = (now - tLast) / 1000.0;
    tLast = now;
    noInterrupts();
    int32_t rp = reP, ip = imP, re = reE, ie = imE, sp = dcP, se = dcE;
    uint16_t sn = dcN;
    dcP = dcE = 0; dcN = 0;
    interrupts();
    iP = rmsOf(rp, ip) * CT_RATIO;
    iE = rmsOf(re, ie) * CT_RATIO;
    // the bias follows the average reading slowly (it can't follow a fault)
    static int32_t sumP = 0, sumE = 0;
    static uint16_t nSum = 0;
    sumP += sp; sumE += se; nSum += sn;
    if (nSum >= 3200) {                            // about once a second
      int16_t mp = sumP / nSum, me = sumE / nSum;
      if (abs(mp - offP) <= 3) offP += (mp > offP) - (mp < offP);
      if (abs(me - offE) <= 3) offE += (me > offE) - (me < offE);
      sumP = sumE = 0; nSum = 0;
    }

    if (!tripped && iP >= S.highP) trip(1, iP, S.pickP, now);
    runElement(eP, S.curveP, S.tmsP, S.pickP, iP, dt, 0);
    runElement(eE, S.curveE, S.tmsE, S.pickE, iE, dt, 2);
    digitalWrite(LED_PU, eP.picked || eE.picked);
    if (tripped && !digitalRead(PIN_RESET)) resetRelay();
  }
  if (now - tReport >= 1000) {
    tReport = now;
    Serial.print(F("I,phase=")); Serial.print(iP, 1);
    Serial.print(F(",earth=")); Serial.print(iE, 1);
    Serial.print(F(",pickup=")); Serial.print(eP.picked || eE.picked);
    Serial.print(F(",trip=")); Serial.println(tripped);
  }
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') { if (cmdLen) { cmd[cmdLen] = 0; command(cmd); cmdLen = 0; } }
    else if (cmdLen < sizeof cmd - 1) cmd[cmdLen++] = c;
  }
}
