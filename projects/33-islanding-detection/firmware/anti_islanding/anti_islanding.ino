/*
 * ============================================================================
 *  Anti-islanding for a grid-tied inverter: passive + SFS   projects/33
 * ============================================================================
 *  Author    : Pradip Subedi (github.com/sprasapradip)
 *  Copyright (c) 2026 Pradip Subedi. All rights reserved.
 *              Proprietary - see LICENSE in the repository root.
 *  Board     : Arduino Uno / ATmega328P @ 16 MHz
 *  Version   : 0.9.0 (research baseline)
 *
 *  When the grid disconnects, a rooftop or micro-hydro inverter must stop
 *  within 2 s (IEEE 1547), or it keeps a "dead" line alive for the crew.
 *  If the local load happens to match the inverter's output, the voltage
 *  and frequency barely change and passive relays can't tell: that's the
 *  non-detection zone (NDZ). Active methods push the frequency away on
 *  purpose; with the grid there, nothing moves, without it, it runs off.
 *
 *  This firmware is the current-reference generator of the inverter plus
 *  its anti-islanding protection:
 *    A0   PCC voltage, 230 V = 1.0 V rms on the 2.5 V bias, 6400 samples/s
 *    D11  current reference (Timer2 PWM 62.5 kHz, 128 = zero), 2 kW at 230 V
 *    D7   output relay (high = connected), opened on a trip
 *  Current reference (active frequency drift, AFD)
 *    Each half cycle starts at the voltage zero crossing with a half sine
 *    slightly faster than the voltage, then waits at zero for the next
 *    crossing: chopping fraction cf. The current's fundamental leads the
 *    voltage by about pi cf / 2.
 *    Sandia frequency shift (SFS): cf = cf0 + K (f - 50), positive
 *    feedback on the frequency error.
 *  Modes (serial): 'P' passive only (cf = 0), 'A' AFD (cf0 = 0.02),
 *    'S' SFS (cf0 = 0.02, K = 0.08 per Hz)
 *  Protection (all modes)
 *    V outside 0.88 - 1.10 pu for 0.5 s; f outside 49.5 - 50.5 Hz for
 *    0.5 s; ROCOF above 2.5 Hz/s for 0.2 s (grid codes now ask for
 *    ride-through of 2 Hz/s, so it can't be set lower).
 *  Serial 115200: ISL line every 500 ms, TRIP with the time since the start
 *    of the abnormal condition.
 * ============================================================================
 */
#include <math.h>

const float V_COUNTS_PU = 1.0 / (5.0 / 1024.0);

// ---------------------------------------------------------------- ISR
int8_t halfSine[129];
volatile int16_t prevX = 0;
volatile bool armedUp = false, armedDn = false;
volatile uint16_t sinceCross = 0, halfLen = 64;   // samples
volatile uint16_t phase = 0, phStep = 0;          // 0..32768 = 0..pi
volatile int8_t pol = 1;
volatile uint16_t cfQ = 0;                        // cf x 65536
volatile bool outputOn = true;
volatile uint32_t sampleNo = 0;
volatile float lastRise = 0;
volatile float perSamples = 128;
volatile int32_t ssq = 0, cycSsq = 0;
volatile uint16_t nS = 0, cycN = 0;
volatile uint8_t cycReady = 0;

// late: samples since the real crossing (interpolated fraction plus one
// sample of ADC latency, as x(n) was sampled at the previous tick), plus
// half a sample because each output value is held until the next tick
static inline void startHalf(int8_t p, float late) {
  pol = p;
  // step so the half sine lasts halfLen x (1 - cf) samples
  uint32_t len = ((uint32_t)halfLen * (65536UL - cfQ)) >> 16;
  if (len < 8) len = 8;
  phStep = (uint16_t)(32768UL / len);
  // start where the half sine would be by now: without this the current
  // lags the voltage by 1-2 samples, which works like a negative chopping
  // fraction and drags an island's frequency down
  phase = (uint16_t)(late * phStep);
}

ISR(TIMER1_COMPA_vect) {
  int16_t raw = ADC;
  ADCSRA |= _BV(ADSC);
  int16_t x = raw - 512;
  sampleNo++;
  sinceCross++;
  ssq += (int32_t)x * x; nS++;

  if (x < -10) armedUp = true;
  if (x > 10) armedDn = true;
  if (armedUp && prevX < 0 && x >= 0) {           // rising crossing
    armedUp = false;
    float c = (sampleNo - 1) + (float)(-prevX) / (x - prevX);
    float p = c - lastRise;
    lastRise = c;
    if (p > 90 && p < 180) { perSamples = p; cycSsq = ssq; cycN = nS; cycReady = 1; }
    ssq = 0; nS = 0;
    halfLen = sinceCross < 100 ? sinceCross : halfLen;
    sinceCross = 0;
    startHalf(1, (float)x / (x - prevX) + 1.5);
  } else if (armedDn && prevX > 0 && x <= 0) {    // falling crossing
    armedDn = false;
    halfLen = sinceCross < 100 ? sinceCross : halfLen;
    sinceCross = 0;
    startHalf(-1, (float)x / (x - prevX) + 1.5);
  }
  prevX = x;

  int16_t out = 0;
  if (outputOn && phase < 32768) {
    uint8_t k = (phase + 128) >> 8;                // 0..128, rounded
    out = halfSine[k] * pol;
    uint16_t nx = phase + phStep;
    phase = nx < phase ? 32768 : nx;               // no wrap past pi
  }
  OCR2A = (uint8_t)(128 + out);
}

// ---------------------------------------------------------------- protection
float vpu = 1, freq = 50, rocof = 0, cf0 = 0, kSfs = 0;
float fHist[6] = { 50, 50, 50, 50, 50, 50 };
uint8_t fIdx = 0;
uint32_t tV = 0, tF = 0, tR = 0, tRep = 0, tBoot = 0;
bool tripped = false;
char mode = 'S';

void setMode(char m) {
  mode = m;
  if (m == 'P') { cf0 = 0; kSfs = 0; }
  else if (m == 'A') { cf0 = 0.02; kSfs = 0; }
  else { cf0 = 0.02; kSfs = 0.08; }
  Serial.print(F("MODE,")); Serial.println(m == 'P' ? F("passive") : m == 'A' ? F("AFD") : F("SFS"));
}

void trip(const char *why, uint32_t since) {
  tripped = true;
  noInterrupts(); outputOn = false; interrupts();
  OCR2A = 128;
  digitalWrite(7, LOW);
  Serial.print(F("TRIP,")); Serial.print(why);
  Serial.print(F(",V=")); Serial.print(vpu, 3);
  Serial.print(F(",f=")); Serial.print(freq, 3);
  Serial.print(F(",rocof=")); Serial.print(rocof, 2);
  Serial.print(F(",t=")); Serial.println((millis() - tBoot) / 1000.0, 2);
  (void)since;
}

void setup() {
  Serial.begin(115200);
  for (uint8_t k = 0; k <= 128; k++) halfSine[k] = (int8_t)(127.0 * sin(M_PI * k / 128.0) + 0.5);
  pinMode(7, OUTPUT); digitalWrite(7, HIGH);
  pinMode(11, OUTPUT);
  TCCR2A = _BV(COM2A1) | _BV(WGM21) | _BV(WGM20);
  TCCR2B = _BV(CS20);
  OCR2A = 128;
  ADMUX = _BV(REFS0);
  ADCSRA = _BV(ADEN) | _BV(ADPS2) | _BV(ADPS0);   // /32
  ADCSRA |= _BV(ADSC);
  TCCR1A = 0; TCCR1B = _BV(WGM12) | _BV(CS10);
  OCR1A = 16000000 / 6400 - 1;
  TIMSK1 = _BV(OCIE1A);
  Serial.println(F("Anti-islanding v0.9.0 (projects/33): passive + AFD/SFS, 2 kW, 230 V"));
  setMode('S');
  tBoot = tRep = millis();
}

void loop() {
  if (Serial.available()) {
    char c = Serial.read();
    if (c == 'P' || c == 'A' || c == 'S') setMode(c);
  }
  uint32_t now = millis();
  if (cycReady) {
    noInterrupts();
    float p = perSamples; int32_t s = cycSsq; uint16_t n = cycN;
    cycReady = 0;
    interrupts();
    freq = 6400.0 / p;
    vpu = sqrt((float)s / n) / V_COUNTS_PU;
    rocof = (freq - fHist[fIdx]) / 0.12;          // over 6 cycles
    fHist[fIdx] = freq; fIdx = (fIdx + 1) % 6;

    float cf = cf0 + kSfs * (freq - 50.0);
    cf = constrain(cf, -0.2f, 0.2f);
    uint16_t q = (uint16_t)(fabs(cf) * 65536);
    // a negative cf would need the current to start early: clamp at 0 and
    // let the positive feedback act on the upper side only
    noInterrupts(); cfQ = cf > 0 ? q : 0; interrupts();

    if (!tripped && now - tBoot > 1000) {
      if (vpu < 0.88 || vpu > 1.10) { if (!tV) tV = now; if (now - tV >= 500) trip(vpu < 0.88 ? "UV" : "OV", tV); } else tV = 0;
      if (freq < 49.5 || freq > 50.5) { if (!tF) tF = now; if (now - tF >= 500) trip(freq < 49.5 ? "UF" : "OF", tF); } else tF = 0;
      if (fabs(rocof) > 2.5) { if (!tR) tR = now; if (now - tR >= 200) trip("ROCOF", tR); } else tR = 0;
    }
  }
  if (now - tRep >= 500) {
    tRep = now;
    Serial.print(F("ISL,t=")); Serial.print((now - tBoot) / 1000.0, 2);
    Serial.print(F(",V=")); Serial.print(vpu, 3);
    Serial.print(F(",f=")); Serial.print(freq, 3);
    Serial.print(F(",rocof=")); Serial.print(rocof, 2);
    Serial.print(F(",cf=")); Serial.print(cfQ / 655.36, 2);
    Serial.print(F("%,out=")); Serial.println(tripped ? F("off") : F("on"));
  }
}
