/*
 * ============================================================================
 *  Power quality analyzer (single phase)          projects/16
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 1.0.0
 *
 *  Measures, every second:
 *    Vrms, Irms, P, Q, S, true PF, displacement PF (cos phi1), frequency,
 *    THD of voltage and current (harmonics 2..15), individual harmonics,
 *    active and reactive energy.
 *  Detects and logs, with depth and duration:
 *    sag (< 90 % of nominal), swell (> 110 %), interruption (< 10 %).
 *
 *  Signal chain
 *    A0  voltage: 230/9 V PT -> divider -> 2.5 V bias. 325 V peak = 1.8 V peak
 *    A1  current: SCT-013-030 (30 A -> 1 V rms) -> 2.5 V bias
 *    D0/D1 serial 115200: CSV every second, 'h' = harmonic table, 'e' = events
 *
 *  Sampling (the part that makes the numbers right)
 *    - Timer1 interrupt at 128 x f: V and I are converted alternately, so each
 *      channel gets exactly 64 samples per mains cycle.
 *    - Every cycle the timer is retuned to the measured frequency, so the DFT
 *      always sees a whole number of cycles (no leakage at 49.5 or 50.5 Hz).
 *    - I is sampled half a sample period after V. For P the firmware uses the
 *      average of the V samples either side of each I sample, which removes
 *      the 2.8 degree skew a two-channel multiplexed ADC would otherwise add.
 *    - Sums for RMS and P are done in the interrupt, so nothing is missed
 *      while the main loop runs the 15-harmonic DFT on a captured cycle.
 * ============================================================================
 */
#include <math.h>

// ---------------------------------------------------------------- settings
#define SERIAL_BAUD 115200
const float V_NOMINAL = 230.0;            // for sag / swell thresholds
const float KV = (325.0 / 1.8) * (5.0 / 1024.0);   // volts per ADC count
const float KI = (30.0 / 1.0) * (5.0 / 1024.0);    // amps per ADC count
const uint8_t N = 64;                     // samples per cycle per channel
const uint8_t HMAX = 15;                  // highest harmonic reported
const float F_MIN = 45.0, F_MAX = 55.0;

// ---------------------------------------------------------------- ISR data
volatile int16_t offV = 512, offI = 512;  // DC bias, tracked per cycle
volatile uint8_t phase = 0;               // 0: V sample due, 1: I sample due
volatile uint8_t nIdx = 0;                // sample index within the cycle
volatile int16_t vPrev = 0, iHold = 0;
volatile int32_t aV2, aI2, aVI, aV, aI;   // running sums for this cycle
struct CycleSums { int32_t v2, i2, vi, v, i; };
volatile CycleSums ring[4];               // finished cycles, waiting for loop()
volatile uint8_t ringHead = 0, ringTail = 0, ringLost = 0;
volatile uint32_t sampleCount = 0;        // V samples since start
volatile float zcLast = -1, zcPeriod = 0; // positive zero crossings (in samples)

// capture of one whole cycle for the DFT: 1 = wanted, 2 = recording
volatile uint8_t captureReq = 0, captureDone = 0;
int16_t capV[N], capI[N];

ISR(TIMER1_COMPA_vect) {
  int16_t raw = ADC;                       // result of the conversion started last tick
  ADMUX = (ADMUX & 0xF0) | (phase ? 0 : 1);  // next channel
  ADCSRA |= _BV(ADSC);

  if (phase == 0) {                        // a V sample (and the I between)
    int16_t v = raw - offV;
    if (nIdx > 0 || sampleCount > 0) {
      int16_t vMid = (vPrev + v) / 2;      // V at the instant I was sampled
      aVI += (int32_t)vMid * iHold;
    }
    if (vPrev < 0 && v >= 0 && sampleCount > 0) {
      float t = sampleCount - 1 + (float)(-vPrev) / (float)(v - vPrev);
      if (zcLast >= 0) zcPeriod = t - zcLast;
      zcLast = t;
    }
    if (captureReq == 1 && nIdx == 0) captureReq = 2;   // start on a cycle boundary
    if (captureReq == 2) capV[nIdx] = v;
    aV2 += (int32_t)v * v;
    aV += v;
    vPrev = v;
    sampleCount++;
  } else {                                 // an I sample
    int16_t i = raw - offI;
    if (captureReq == 2) capI[nIdx] = i;
    aI2 += (int32_t)i * i;
    aI += i;
    iHold = i;
    if (++nIdx >= N) {
      nIdx = 0;
      uint8_t next = (ringHead + 1) & 3;
      if (next != ringTail) {
        volatile CycleSums &c = ring[ringHead];
        c.v2 = aV2; c.i2 = aI2; c.vi = aVI; c.v = aV; c.i = aI;
        ringHead = next;
      } else {
        ringLost++;                        // loop() fell 4 cycles behind
      }
      aV2 = aI2 = aVI = aV = aI = 0;
      if (captureReq == 2) { captureReq = 0; captureDone = 1; }
    }
  }
  phase ^= 1;
}

// ---------------------------------------------------------------- state
float fsetHz = 50.0;                       // frequency the timer is tuned to
float freqHz = 50.0;
float sumV2, sumI2, sumP;                  // over the 1 s report window
uint16_t cyclesInWindow;
float h2V[HMAX + 1], h2I[HMAX + 1];         // harmonic power, averaged
float hPhV1, hPhI1;                        // fundamental phase (last DFT)
uint16_t dftCount;
float sumQ1;                               // fundamental reactive power sum
double energyWh = 0, energyVarh = 0;
unsigned long lastReport = 0, startMs = 0;
bool wantHarmonics = false, wantEvents = false;   // printed with the next report
float sinT[N];

// events
enum { EV_NONE, EV_SAG, EV_SWELL, EV_INTR };
const char *const EV_NAME[] = { "-", "SAG", "SWELL", "INTERRUPTION" };
uint8_t evType = EV_NONE;
float evExtreme = 0;
uint16_t evCycles = 0;
unsigned long evStartMs = 0;
struct Event { uint8_t type; float pct; uint16_t ms; unsigned long at; };
Event evLog[8];
uint8_t evCount = 0;

void tuneSampling(float f) {
  if (f < F_MIN) f = F_MIN;
  if (f > F_MAX) f = F_MAX;
  uint16_t top = (uint16_t)(F_CPU / (2.0 * N * f) + 0.5) - 1;
  noInterrupts();
  OCR1A = top;
  interrupts();
  fsetHz = F_CPU / (2.0 * N * (top + 1.0));
}

void startSampling() {
  ADMUX = _BV(REFS0);                      // AVcc reference, channel 0
  ADCSRA = _BV(ADEN) | _BV(ADPS2) | _BV(ADPS1);  // /64 -> 250 kHz, 52 us
  ADCSRA |= _BV(ADSC);
  TCCR1A = 0;
  TCCR1B = _BV(WGM12) | _BV(CS10);         // CTC, no prescale
  tuneSampling(50.0);
  TIMSK1 = _BV(OCIE1A);
}

// Logs sags, swells and interruptions using the RMS of each cycle.
void checkEvent(float vrmsCycle) {
  float pct = 100.0 * vrmsCycle / V_NOMINAL;
  uint8_t now = pct < 10 ? EV_INTR : pct < 90 ? EV_SAG : pct > 110 ? EV_SWELL : EV_NONE;
  if (evType == EV_NONE && now != EV_NONE) {
    evType = now; evExtreme = pct; evCycles = 1; evStartMs = millis();
  } else if (evType != EV_NONE) {
    if (now == EV_NONE) {
      uint16_t ms = (uint16_t)(evCycles * 1000.0 / freqHz + 0.5);
      Event e = { evType, evExtreme, ms, evStartMs - startMs };
      evLog[evCount % 8] = e;
      evCount++;
      Serial.print(F("EVENT,")); Serial.print(EV_NAME[e.type]);
      Serial.print(F(",depth_pct=")); Serial.print(e.pct, 1);
      Serial.print(F(",duration_ms=")); Serial.print(e.ms);
      Serial.print(F(",at_ms=")); Serial.println(e.at);
      evType = EV_NONE;
    } else {
      if (now == EV_INTR) evType = EV_INTR;            // a sag that deepens
      if (evType == EV_SWELL ? pct > evExtreme : pct < evExtreme) evExtreme = pct;
      evCycles++;
    }
  }
}

// 15-harmonic DFT of one captured cycle, one harmonic per call so that
// loop() keeps up with the cycle sums (a whole DFT takes about 60 ms).
uint8_t dftH = 0;                          // 0 = idle, else next harmonic
float tV[HMAX + 1], tI[HMAX + 1], tQ1;     // this DFT, added to the window when complete
void dftStep() {
  uint8_t h = dftH;
  float vr = 0, vi = 0, ir = 0, ii = 0;
  uint8_t k = 0;
  for (uint8_t n = 0; n < N; n++) {
    float c = sinT[(k + N / 4) & (N - 1)], s = sinT[k];
    vr += capV[n] * c; vi -= capV[n] * s;
    ir += capI[n] * c; ii -= capI[n] * s;
    k = (k + h) & (N - 1);
  }
  float rot = -M_PI * h / N;               // I was sampled half a sample later
  float irr = ir * cos(rot) - ii * sin(rot), iir = ir * sin(rot) + ii * cos(rot);
  float vm2 = (vr * vr + vi * vi) * 2.0 / ((float)N * N);   // rms^2, counts^2
  float im2 = (irr * irr + iir * iir) * 2.0 / ((float)N * N);
  tV[h] = vm2;
  tI[h] = im2;
  if (h == 1) {
    hPhV1 = atan2(vi, vr);
    hPhI1 = atan2(iir, irr);
    tQ1 = sqrt(vm2) * sqrt(im2) * sin(hPhV1 - hPhI1);
  }
  if (++dftH > HMAX) {                     // done: add to the window, free the buffer
    for (uint8_t k = 1; k <= HMAX; k++) { h2V[k] += tV[k]; h2I[k] += tI[k]; }
    sumQ1 += tQ1;
    dftH = 0;
    dftCount++;
    captureDone = 0;
  }
}

void report() {
  if (!cyclesInWindow) return;
  float vrms = sqrt(sumV2 / (cyclesInWindow * (float)N)) * KV;
  float irms = sqrt(sumI2 / (cyclesInWindow * (float)N)) * KI;
  float p = sumP / (cyclesInWindow * (float)N) * KV * KI;
  float s = vrms * irms;
  float pf = s > 1 ? p / s : 0;
  float thdV = 0, thdI = 0, dpf = 0, q1 = 0;
  if (dftCount) {
    float hv = 0, hi = 0;
    for (uint8_t h = 2; h <= HMAX; h++) { hv += h2V[h]; hi += h2I[h]; }
    thdV = h2V[1] > 0 ? 100.0 * sqrt(hv / h2V[1]) : 0;
    thdI = h2I[1] > 1 ? 100.0 * sqrt(hi / h2I[1]) : 0;
    dpf = cos(hPhV1 - hPhI1);
    q1 = sumQ1 / dftCount * KV * KI;
  }
  float q = (q1 >= 0 ? 1 : -1) * sqrt(max(s * s - p * p, 0.0f));
  float dt = (millis() - lastReport) / 3600000.0;
  energyWh += p * dt;
  energyVarh += q1 * dt;

  Serial.print(F("PQ,t=")); Serial.print((millis() - startMs) / 1000.0, 1);
  Serial.print(F(",V=")); Serial.print(vrms, 2);
  Serial.print(F(",I=")); Serial.print(irms, 3);
  Serial.print(F(",P=")); Serial.print(p, 1);
  Serial.print(F(",Q=")); Serial.print(q, 1);
  Serial.print(F(",Q1=")); Serial.print(q1, 1);
  Serial.print(F(",S=")); Serial.print(s, 1);
  Serial.print(F(",PF=")); Serial.print(pf, 3);
  Serial.print(F(",DPF=")); Serial.print(dpf, 3);
  Serial.print(F(",f=")); Serial.print(freqHz, 3);
  Serial.print(F(",THDV=")); Serial.print(thdV, 2);
  Serial.print(F(",THDI=")); Serial.print(thdI, 2);
  Serial.print(F(",Wh=")); Serial.print(energyWh, 4);
  Serial.print(F(",varh=")); Serial.print(energyVarh, 4);
  Serial.print(F(",lost=")); Serial.println(ringLost);

  lastReport = millis();
}

void printHarmonics() {
  if (!dftCount) return;
  float v1 = sqrt(h2V[1] / dftCount), i1 = sqrt(h2I[1] / dftCount);
  Serial.println(F("HARMONICS,h,V_pct,I_pct"));
  for (uint8_t h = 1; h <= HMAX; h++) {
    Serial.print(F("H,")); Serial.print(h); Serial.print(',');
    Serial.print(100.0 * sqrt(h2V[h] / dftCount) / v1, 2); Serial.print(',');
    Serial.println(i1 > 0.5 ? 100.0 * sqrt(h2I[h] / dftCount) / i1 : 0, 2);
  }
}

void printEvents() {
  Serial.print(F("EVENTS,count=")); Serial.println(evCount);
  uint8_t n = evCount < 8 ? evCount : 8;
  for (uint8_t k = 0; k < n; k++) {
    Event &e = evLog[(evCount - n + k) % 8];
    Serial.print(F("E,")); Serial.print(EV_NAME[e.type]); Serial.print(',');
    Serial.print(e.pct, 1); Serial.print(','); Serial.print(e.ms); Serial.print(',');
    Serial.println(e.at);
  }
}

void clearWindow() {
  sumV2 = sumI2 = sumP = sumQ1 = 0;
  cyclesInWindow = 0;
  dftCount = 0;
  for (uint8_t h = 0; h <= HMAX; h++) h2V[h] = h2I[h] = 0;
}

void setup() {
  Serial.begin(SERIAL_BAUD);
  for (uint8_t n = 0; n < N; n++) sinT[n] = sin(2 * M_PI * n / N);
  Serial.println(F("Power quality analyzer v1.0.0 (projects/16)"));
  Serial.println(F("columns: V I P Q Q1 S PF DPF f THDV THDI Wh varh; 'h' harmonics, 'e' events"));
  startSampling();
  startMs = lastReport = millis();
  clearWindow();
}

void processCycle(const CycleSums &c) {
  // DC bias follows the mean of the cycle (slowly, so a sag can't move it)
  float mv = c.v / (float)N, mi = c.i / (float)N;
  offV += (int16_t)(mv / 4);
  offI += (int16_t)(mi / 4);
  float v2c = c.v2 - c.v * mv, i2c = c.i2 - c.i * mi;   // what's left of DC
  sumV2 += v2c; sumI2 += i2c; sumP += c.vi - c.v * mi;
  cyclesInWindow++;
  checkEvent(sqrt(v2c / N) * KV);
}

void loop() {
  while (ringTail != ringHead) {
    CycleSums c;
    noInterrupts();
    c.v2 = ring[ringTail].v2; c.i2 = ring[ringTail].i2; c.vi = ring[ringTail].vi;
    c.v = ring[ringTail].v; c.i = ring[ringTail].i;
    ringTail = (ringTail + 1) & 3;
    float period = zcPeriod;
    interrupts();
    processCycle(c);
    if (period > N * 0.8 && period < N * 1.25) {
      float f = fsetHz * N / period;
      freqHz = 0.8 * freqHz + 0.2 * f;
      if (fabs(freqHz - fsetHz) > 0.01) tuneSampling(freqHz);
    }
  }
  if (captureDone) {
    if (!dftH) dftH = 1;
    dftStep();
  } else if (!captureReq) {
    captureReq = 1;
  }

  if (millis() - lastReport >= 1000) {
    report();
    if (wantHarmonics) { printHarmonics(); wantHarmonics = false; }
    if (wantEvents) { printEvents(); wantEvents = false; }
    clearWindow();
  }
  while (Serial.available()) {
    char c = Serial.read();
    if (c == 'h') wantHarmonics = true;
    if (c == 'e') wantEvents = true;
  }
}
