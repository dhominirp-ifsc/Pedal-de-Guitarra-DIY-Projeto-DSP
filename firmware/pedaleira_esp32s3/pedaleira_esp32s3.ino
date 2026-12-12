#include <Arduino.h>
#include <math.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Preferences.h>
#include "driver/i2s_std.h"

// ==========================================
// CONFIGURAÇÃO DO WI-FI DO PEDAL
// ==========================================
const char* WIFI_SSID = "Pedal-ESP32";
const char* WIFI_PASS = "12345678";

// ==========================================
// PINOS I2S (ESP32-S3)
// ==========================================
// ADC -> I2S_NUM_0 (RX)
#define ADC_BCK_PIN   GPIO_NUM_7
#define ADC_DIN_PIN   GPIO_NUM_15  // ADC OUT
#define ADC_LRC_PIN   GPIO_NUM_16
#define ADC_SCK_PIN   GPIO_NUM_17  // MCLK

// DAC -> I2S_NUM_1 (TX)
#define DAC_BCK_PIN   GPIO_NUM_3
#define DAC_DOUT_PIN  GPIO_NUM_46  // DAC DIN
#define DAC_LRC_PIN   GPIO_NUM_9

#define SAMPLE_RATE       48000.0f
#define FRAMES_PER_BUFFER 64
int32_t audioBuffer[FRAMES_PER_BUFFER * 2];

i2s_chan_handle_t rx_handle = NULL;
i2s_chan_handle_t tx_handle = NULL;
WebServer server(80);
Preferences prefs;

// ==========================================
// PARÂMETROS DA PEDALEIRA EM TEMPO REAL
// ==========================================
volatile bool  P_BYPASS = false;
volatile float P_VOL    = 3.5f;   // 0.0 (Mute DAC) a 10.0

// 0. Anti-Ruído (Noise Gate Sidechain + Hum 60Hz + De-Hiss LPF)
volatile bool  P_NGON = true;
volatile float P_NGT  = 0.35f;    // 0.00 a 1.00 (Limiar do Gate)
volatile bool  P_HUM  = true;     // Liga filtro 60Hz + 120Hz + HPF 75Hz
volatile float P_LPF  = 7000.0f;  // 2500 a 16000 Hz (Corte de chiado agudo)

// 1. Drive (0 = Overdrive | 1 = Distortion | 2 = Fuzz)
volatile bool  P_DON  = false;
volatile int   P_DMD  = 0;
volatile float P_DRV  = 0.55f;
volatile float P_DTN  = 0.55f;

// 2. Modulação (0 = Chorus | 1 = Flanger)
volatile bool  P_MON  = false;
volatile int   P_MMD  = 0;
volatile float P_MRT  = 1.2f;
volatile float P_MDP  = 0.70f;

// 3. Delay (Eco)
volatile bool  P_EON  = false;
volatile float P_ETM  = 340.0f;
volatile float P_EFB  = 0.45f;
volatile float P_EMX  = 0.45f;

// 4. Reverb (Mola / Hall)
volatile bool  P_RON  = true;
volatile float P_RMX  = 0.55f;
volatile float P_RDC  = 0.86f;
volatile float P_RDR  = 0.62f;
volatile float P_RDP  = 0.28f;

// 5. Tremolo
volatile bool  P_TON  = false;
volatile float P_TRT  = 4.8f;
volatile float P_TDP  = 0.40f;

// ==========================================
// ARMAZENAMENTO DE PRESETS DO USUÁRIO (FLASH)
// ==========================================
#define MAX_USER_PRESETS 12

struct UserPreset {
  bool  used;
  char  name[24];
  int   don, dmd;
  float drv, dtn;
  int   mon, mmd;
  float mrt, mdp;
  int   eon;
  float etm, efb, emx;
  int   ron;
  float rmx, rdc, rdr, rdp;
  int   ton;
  float trt, tdp;
};

UserPreset userPresets[MAX_USER_PRESETS];

void loadPresetsFromFlash() {
  memset(userPresets, 0, sizeof(userPresets));
  if (prefs.begin("pedal", true)) {
    size_t len = prefs.getBytesLength("upresets");
    if (len == sizeof(userPresets)) {
      prefs.getBytes("upresets", userPresets, sizeof(userPresets));
    }
    prefs.end();
  }
}

void savePresetsToFlash() {
  if (prefs.begin("pedal", false)) {
    prefs.putBytes("upresets", userPresets, sizeof(userPresets));
    prefs.end();
  }
}

String sanitizeName(String raw) {
  raw.trim();
  String clean = "";
  for (size_t i = 0; i < raw.length() && clean.length() < 22; i++) {
    char c = raw[i];
    if (c == '"' || c == '\\' || c < 32) continue;
    clean += c;
  }
  if (clean.length() == 0) clean = "Preset Custom";
  return clean;
}

// ==========================================
// FILTROS BIQUAD (ANTI-RUÍDO E PRÉ-EQ)
// ==========================================
struct BiquadD {
  double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
  double z1 = 0.0, z2 = 0.0;

  void setNotch(double freq, double Q, double fs) {
    double w0 = 6.283185307179586 * freq / fs;
    double c  = cos(w0);
    double a  = sin(w0) / (2.0 * Q);
    double a0 = 1.0 + a;
    b0 =  1.0 / a0;
    b1 = (-2.0 * c) / a0;
    b2 =  1.0 / a0;
    a1 = (-2.0 * c) / a0;
    a2 = (1.0 - a) / a0;
  }

  void setHPF(double freq, double Q, double fs) {
    double w0 = 6.283185307179586 * freq / fs;
    double c  = cos(w0);
    double a  = sin(w0) / (2.0 * Q);
    double a0 = 1.0 + a;
    b0 = ((1.0 + c) * 0.5) / a0;
    b1 = -(1.0 + c) / a0;
    b2 = ((1.0 + c) * 0.5) / a0;
    a1 = (-2.0 * c) / a0;
    a2 = (1.0 - a) / a0;
  }

  inline float process(float in) {
    double x = (double)in;
    double y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return (float)y;
  }
};

struct BiquadF {
  float b0 = 1.0f, b1 = 0.0f, b2 = 0.0f, a1 = 0.0f, a2 = 0.0f;
  float z1 = 0.0f, z2 = 0.0f;

  void setLPF(float freq, float Q, float fs) {
    float w0 = 6.2831853f * freq / fs;
    float c  = cosf(w0);
    float a  = sinf(w0) / (2.0f * Q);
    float a0 = 1.0f + a;
    b0 = ((1.0f - c) * 0.5f) / a0;
    b1 = (1.0f - c) / a0;
    b2 = ((1.0f - c) * 0.5f) / a0;
    a1 = (-2.0f * c) / a0;
    a2 = (1.0f - a) / a0;
  }

  void setPeaking(float freq, float Q, float gainDb, float fs) {
    float A  = powf(10.0f, gainDb / 40.0f);
    float w0 = 6.2831853f * freq / fs;
    float c  = cosf(w0);
    float a  = sinf(w0) / (2.0f * Q);
    float a0 = 1.0f + a / A;
    b0 = (1.0f + a * A) / a0;
    b1 = (-2.0f * c) / a0;
    b2 = (1.0f - a * A) / a0;
    a1 = (-2.0f * c) / a0;
    a2 = (1.0f - a / A) / a0;
  }

  inline float process(float x) {
    float y = b0 * x + z1;
    z1 = b1 * x - a1 * y + z2;
    z2 = b2 * x - a2 * y;
    return y;
  }
};

BiquadD hum60, hum120, subHpf;
BiquadF deHissLpf, drvMidBoost;
float   lastLpfFreq = 7000.0f;

// ==========================================
// ESTADOS DO NOISE GATE E DOS EFEITOS
// ==========================================
float dcPrevIn = 0.0f, dcPrevOut = 0.0f;

// Noise Gate Sidechain
float gateEnv      = 0.0f;
float gateGain     = 1.0f;
bool  gateOpen     = true;
int   gateHoldCnt  = 0;

// Drive (com estado para Oversampling 2x e filtro de 2 polos)
float drvHpState = 0.0f;
float drvPrevIn  = 0.0f;
float drvLp1     = 0.0f;
float drvLp2     = 0.0f;

// Modulação
float modBuf[2048];
int   modIdx   = 0;
float modPhase = 0.0f;

// Delay
int16_t delayBuf[32768];
int     delayIdx    = 0;
float   dTimeSmooth = 16320.0f;
float   delayLp     = 0.0f;

// Reverb
template <int N>
struct CombFilter {
  float buf[N];
  int   idx     = 0;
  float lpState = 0.0f;

  float process(float in, float feedback, float damp) {
    float delayed = buf[idx];
    lpState = delayed * (1.0f - damp) + lpState * damp;
    buf[idx] = in + lpState * feedback;
    if (++idx >= N) idx = 0;
    return delayed;
  }
};

template <int N>
struct AllpassFilter {
  float buf[N];
  int   idx = 0;

  float process(float in, float g) {
    float delayed = buf[idx];
    float w = in + g * delayed;
    buf[idx] = w;
    if (++idx >= N) idx = 0;
    return delayed - g * w;
  }
};

float revHpState = 0.0f;
AllpassFilter<197>  rAp1;
AllpassFilter<331>  rAp2;
AllpassFilter<521>  rAp3;
CombFilter<1559>    rC1;
CombFilter<1811>    rC2;
CombFilter<2089>    rC3;
CombFilter<2377>    rC4;

// Tremolo
float tremPhase = 0.0f;

// ==========================================
// FUNÇÕES DSP
// ==========================================

// Atualiza o ganho do Noise Gate lendo o sinal LIMPO (Sidechain Key)
inline void updateNoiseGateSidechain(float cleanKey, bool on, float sliderVal) {
  if (!on || sliderVal <= 0.005f) {
    gateGain += 0.01f * (1.0f - gateGain);
    return;
  }

  // Limiares com histerese larga (45%) para não picotar notas morrendo
  float openThresh  = 0.0004f * powf(160.0f, sliderVal);
  float closeThresh = openThresh * 0.45f;

  // Seguidor de envelope: ataque rápido, decaimento lento (~60 ms) imune à ondulação de 82 Hz
  float level = fabsf(cleanKey);
  if (level > gateEnv) gateEnv += 0.030f   * (level - gateEnv);
  else                 gateEnv += 0.00035f * (level - gateEnv);

  if (gateEnv >= openThresh) {
    gateOpen    = true;
    gateHoldCnt = 5760; // Hold de ~120 ms antes de começar a fechar
  } else if (gateEnv < closeThresh) {
    if (gateHoldCnt > 0) gateHoldCnt--;
    else                 gateOpen = false;
  }

  // Abre em ~1.5 ms (preserva palhetada), fecha suavemente em ~180 ms (sem corte seco)
  float target = gateOpen ? 1.0f : 0.0f;
  float rate   = gateOpen ? 0.015f : 0.00012f;
  gateGain += rate * (target - gateGain);
}

// Núcleo não-linear do Drive (executado em 2x oversampling para reduzir aliasing)
inline float shapeDriveSample(float in, int mode, float drv) {
  if (mode == 0) {
    // Overdrive valvulado assimétrico (harmônicos pares quentes)
    float gain = 4.5f + drv * 46.0f;
    float s = in * gain;
    float y = (s >= 0.0f) ? tanhf(s * 1.15f) : (tanhf(s * 0.85f) * 1.12f);
    return y * 0.44f;
  } else if (mode == 1) {
    // Distortion hard-clipping estilo diodo com joelho progressivo
    float gain = 12.0f + drv * 125.0f;
    float s = in * gain;
    if (s > 0.48f)       s = 0.48f + 0.12f * tanhf((s - 0.48f) * 4.0f);
    else if (s < -0.48f) s = -0.48f + 0.12f * tanhf((s + 0.48f) * 4.0f);
    return s * 0.56f;
  } else {
    // Fuzz assimétrico encorpado com saturação extrema
    float gain = 20.0f + drv * 220.0f;
    float s = in * gain + 0.12f; // Leve offset assimétrico para textura de fuzz clássico
    float y = (s >= 0.0f) ? tanhf(s * 1.8f) : (tanhf(s * 0.9f) * 1.1f);
    y -= tanhf(0.12f * 1.8f);
    if (y > 0.62f)  y = 0.62f;
    if (y < -0.62f) y = -0.62f;
    return y * 0.48f;
  }
}

inline float processDrive(float x, int mode, float drv, float tone) {
  // 1. Pré-filtragem: enxuga graves antes do ganho (exceto no Fuzz) e realça médios (~800 Hz)
  float hp = x - drvHpState;
  drvHpState += 0.015f * hp;
  float pre = (mode == 2) ? x : drvMidBoost.process(hp);

  // 2. Oversampling 2x (interpola ponto médio, ceifa em 96 kHz e filtra média)
  float mid = 0.5f * (drvPrevIn + pre);
  drvPrevIn = pre;

  float y0 = shapeDriveSample(mid, mode, drv);
  float y1 = shapeDriveSample(pre, mode, drv);
  float y  = 0.5f * (y0 + y1);

  // 3. Filtro de Tone + Simulação de Falante de 2 polos (corta chiado de abelha)
  float alpha = 0.12f + tone * 0.44f;
  drvLp1 += alpha * (y - drvLp1);
  drvLp2 += alpha * (drvLp1 - drvLp2);
  return drvLp2;
}

inline float processMod(float x, bool on, int mode, float rate, float depth) {
  float lfo = 0.5f + 0.5f * sinf(modPhase);
  modPhase += (6.2831853f * rate) / SAMPLE_RATE;
  if (modPhase >= 6.2831853f) modPhase -= 6.2831853f;

  float delaySamples, feedback;
  if (mode == 0) {
    delaySamples = 336.0f + lfo * (672.0f * depth);
    feedback = 0.0f;
  } else {
    delaySamples = 34.0f + lfo * (326.0f * depth);
    feedback = 0.68f * depth;
  }

  float readPos = (float)modIdx - delaySamples;
  if (readPos < 0.0f) readPos += 2048.0f;
  int i0 = ((int)readPos) & 2047;
  int i1 = (i0 + 1) & 2047;
  float frac = readPos - floorf(readPos);
  float delayed = modBuf[i0] * (1.0f - frac) + modBuf[i1] * frac;

  float writeSample = on ? tanhf(x + delayed * feedback) : 0.0f;
  modBuf[modIdx] = writeSample;
  modIdx = (modIdx + 1) & 2047;

  if (!on) return x;
  return x * (1.0f - 0.40f * depth) + delayed * (0.75f * depth);
}

inline float processDelay(float x, bool on, float timeMs, float fb, float mix) {
  float targetSamples = (timeMs * 0.001f) * SAMPLE_RATE;
  dTimeSmooth += 0.0008f * (targetSamples - dTimeSmooth);

  float readPos = (float)delayIdx - dTimeSmooth;
  while (readPos < 0.0f) readPos += 32768.0f;
  int i0 = ((int)readPos) & 32767;
  int i1 = (i0 + 1) & 32767;
  float frac = readPos - floorf(readPos);

  float delayed = (delayBuf[i0] * (1.0f - frac) + delayBuf[i1] * frac) * (1.0f / 32768.0f);
  delayLp = delayed * 0.68f + delayLp * 0.32f;

  float toWrite = on ? constrain(x + delayLp * fb, -0.98f, 0.98f) : 0.0f;
  delayBuf[delayIdx] = (int16_t)(toWrite * 32767.0f);
  delayIdx = (delayIdx + 1) & 32767;

  if (!on) return x;
  return x * (1.0f - mix * 0.70f) + delayed * (mix * 1.25f);
}

inline float processReverb(float x, bool on, float mix, float decay, float drip, float damp) {
  float in = on ? x : 0.0f;
  float hp = in - revHpState;
  revHpState += 0.022f * hp;

  float d = rAp1.process(hp, drip);
  d = rAp2.process(d, drip * 0.94f);
  d = rAp3.process(d, drip * 0.88f);

  float wet = rC1.process(d, decay, damp)
            + rC2.process(d, decay, damp)
            + rC3.process(d, decay, damp)
            + rC4.process(d, decay, damp);
  wet *= 0.45f;

  if (!on) return x;
  return x * (1.0f - mix) + wet * (mix * 1.95f);
}

// ==========================================
// PÁGINA WEB (PEDALEIRA + PRESETS + SCROLLBAR)
// ==========================================
const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="pt-BR">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>Pedaleira ESP32-S3</title>
<style>
  * { box-sizing: border-box; font-family: system-ui, -apple-system, sans-serif; }
  body { background: #0f172a; color: #f1f5f9; margin: 0; padding: 12px 44px 24px 12px; display: flex; justify-content: center; }
  .wrap { width: 100%; max-width: 480px; }
  h1 { margin: 4px 0 12px; font-size: 1.3rem; text-align: center; color: #38bdf8; letter-spacing: 0.6px; }
  .master-btn { width: 100%; padding: 13px; border: none; border-radius: 12px; font-size: 1rem; font-weight: 800; cursor: pointer; margin-bottom: 12px; }
  .m-on { background: #10b981; color: #052e16; box-shadow: 0 0 14px rgba(16,185,129,0.4); }
  .m-off { background: #475569; color: #e2e8f0; }

  .sec-lbl { font-size: 0.72rem; font-weight: 800; letter-spacing: 0.6px; color: #94a3b8; margin: 0 0 6px; text-transform: uppercase; }
  .presets { display: grid; grid-template-columns: repeat(3, 1fr); gap: 6px; margin-bottom: 10px; }
  .presets button { background: #1e293b; color: #e2e8f0; border: 1px solid #334155; border-radius: 9px; padding: 8px 4px; font-size: 0.8rem; font-weight: 600; cursor: pointer; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; }
  .presets button.act { border-color: #38bdf8; background: #0c4a6e; color: #e0f2fe; }
  .presets button.usr-act { border-color: #f59e0b; background: #451a03; color: #fef3c7; }

  .preset-bar { background: #1e293b; border: 1px solid #334155; border-radius: 11px; padding: 10px; margin-bottom: 14px; }
  .pb-top { display: flex; justify-content: space-between; align-items: center; gap: 6px; margin-bottom: 8px; }
  .pb-name { font-size: 0.82rem; font-weight: 700; color: #e2e8f0; }
  .pb-badge { font-size: 0.68rem; font-weight: 800; padding: 2px 7px; border-radius: 10px; }
  .b-lock { background: #334155; color: #94a3b8; }
  .b-edit { background: #78350f; color: #fde68a; }
  .pb-btns { display: flex; gap: 6px; }
  .pb-btns button { flex: 1; padding: 7px 6px; border: none; border-radius: 8px; font-size: 0.76rem; font-weight: 800; cursor: pointer; }
  .btn-new { background: #0284c7; color: #f0f9ff; }
  .btn-sav { background: #f59e0b; color: #0f172a; }
  .btn-del { background: #ef4444; color: #fff; }
  .pb-btns button:disabled { opacity: 0.35; cursor: not-allowed; }
  .empty-usr { font-size: 0.75rem; color: #64748b; margin-bottom: 10px; }

  .pedal { background: #1e293b; border-radius: 14px; padding: 14px; margin-bottom: 12px; border: 1px solid #334155; border-left: 5px solid var(--acc); }
  .p-head { display: flex; justify-content: space-between; align-items: center; margin-bottom: 10px; gap: 6px; }
  .p-title { font-weight: 800; font-size: 0.95rem; letter-spacing: 0.5px; color: var(--acc); }
  .tog { border: none; border-radius: 20px; padding: 6px 13px; font-size: 0.76rem; font-weight: 800; cursor: pointer; }
  .tog-on { background: var(--acc); color: #0f172a; box-shadow: 0 0 10px var(--acc); }
  .tog-off { background: #334155; color: #94a3b8; }
  .modes { display: flex; gap: 6px; margin-bottom: 10px; }
  .modes button { flex: 1; padding: 7px; border-radius: 8px; border: 1px solid #475569; background: #0f172a; color: #cbd5e1; font-size: 0.8rem; font-weight: 700; cursor: pointer; }
  .modes button.sel { background: var(--acc); color: #0f172a; border-color: var(--acc); }
  .ctrl { margin-bottom: 8px; }
  .ctrl:last-child { margin-bottom: 0; }
  .c-head { display: flex; justify-content: space-between; font-size: 0.84rem; margin-bottom: 2px; color: #cbd5e1; }
  .val { color: var(--acc); font-weight: 700; font-variant-numeric: tabular-nums; }
  input[type=range] { width: 100%; accent-color: var(--acc); height: 22px; cursor: pointer; touch-action: pan-y; }
  .hint { font-size: 0.74rem; color: #94a3b8; margin-top: 6px; line-height: 1.35; }

  /* Slider dedicado de rolagem à direita */
  .scroll-rail {
    position: fixed;
    top: 10px;
    right: 5px;
    bottom: 10px;
    width: 30px;
    background: rgba(30, 41, 59, 0.92);
    border: 1px solid #334155;
    border-radius: 15px;
    z-index: 999;
    touch-action: none;
    user-select: none;
    display: flex;
    justify-content: center;
  }
  .scroll-thumb {
    position: absolute;
    top: 2px;
    width: 22px;
    height: 54px;
    background: #38bdf8;
    border-radius: 11px;
    box-shadow: 0 0 8px rgba(56, 189, 248, 0.45);
    display: flex;
    flex-direction: column;
    justify-content: center;
    align-items: center;
    gap: 3px;
    pointer-events: none;
  }
  .scroll-thumb span {
    width: 10px;
    height: 2px;
    background: #0f172a;
    border-radius: 1px;
  }
</style>
</head>
<body>

<!-- Barra dedicada para rolar a página sem esbarrar nos sliders -->
<div id="scrollRail" class="scroll-rail" title="Arraste para rolar a página">
  <div id="scrollThumb" class="scroll-thumb">
    <span></span><span></span><span></span>
  </div>
</div>

<div class="wrap">
  <h1>PEDALEIRA ESP32-S3</h1>

  <button id="btnBp" class="master-btn m-on" onclick="toggle('bp')">PEDALEIRA: ATIVA</button>

  <div class="sec-lbl">Presets de Fábrica (Não editáveis)</div>
  <div class="presets" id="factoryGrid">
    <button id="fp_clean" onclick="loadFactory('clean','Limpo')">Limpo</button>
    <button id="fp_surf"  onclick="loadFactory('surf','Surf Rock')">Surf Rock</button>
    <button id="fp_rock"  onclick="loadFactory('rock','Rock Clássico')">Rock Clássico</button>
    <button id="fp_metal" onclick="loadFactory('metal','Metal / Peso')">Metal / Peso</button>
    <button id="fp_fuzz"  onclick="loadFactory('fuzz','Fuzz Psicod.')">Fuzz Psicod.</button>
    <button id="fp_80s"   onclick="loadFactory('80s','Anos 80')">Anos 80</button>
  </div>

  <div class="sec-lbl">Meus Presets Salvos</div>
  <div class="presets" id="userGrid"></div>
  <div id="emptyUsr" class="empty-usr">Nenhum preset próprio salvo ainda.</div>

  <div class="preset-bar">
    <div class="pb-top">
      <span class="pb-name" id="pbName">Preset: Surf Rock</span>
      <span class="pb-badge b-lock" id="pbBadge">PADRÃO</span>
    </div>
    <div class="pb-btns">
      <button id="btnSaveUsr" class="btn-sav" onclick="saveCurrentUserPreset()" disabled>Salvar Alterações</button>
      <button id="btnNewUsr"  class="btn-new" onclick="createNewUserPreset()">+ Salvar Novo</button>
      <button id="btnDelUsr"  class="btn-del" onclick="deleteCurrentUserPreset()" disabled>Excluir</button>
    </div>
  </div>

  <!-- 0. ANTI-RUÍDO -->
  <div class="pedal" style="--acc:#22c55e">
    <div class="p-head">
      <span class="p-title">0. ANTI-RUÍDO (SIDECHAIN)</span>
      <div>
        <button id="btnHum" class="tog tog-on" onclick="toggle('hum')">HUM 60Hz: ON</button>
        <button id="btnNgon" class="tog tog-on" onclick="toggle('ngon')">GATE: ON</button>
      </div>
    </div>
    <div class="ctrl">
      <div class="c-head"><span>Corte do Noise Gate (Sidechain)</span><span class="val" id="v_ngt">35%</span></div>
      <input type="range" id="ngt" min="0" max="1" step="0.01" value="0.35">
    </div>
    <div class="ctrl">
      <div class="c-head"><span>Redutor de Chiado Agudo (LPF)</span><span class="val" id="v_lpf">7000 Hz</span></div>
      <input type="range" id="lpf" min="2500" max="16000" step="100" value="7000">
    </div>
    <div class="hint">Gate lê o sinal limpo e silencia após o Drive, preservando o sustain e as caudas de eco/reverb.</div>
  </div>

  <!-- 1. DRIVE -->
  <div class="pedal" style="--acc:#f97316">
    <div class="p-head">
      <span class="p-title">1. DRIVE / DISTORÇÃO</span>
      <button id="btnDon" class="tog tog-off" onclick="toggle('don')">OFF</button>
    </div>
    <div class="modes">
      <button id="dmd0" class="sel" onclick="setMode('dmd',0)">Overdrive</button>
      <button id="dmd1" onclick="setMode('dmd',1)">Distortion</button>
      <button id="dmd2" onclick="setMode('dmd',2)">Fuzz</button>
    </div>
    <div class="ctrl">
      <div class="c-head"><span>Ganho (Drive)</span><span class="val" id="v_drv">55%</span></div>
      <input type="range" id="drv" min="0" max="1" step="0.01" value="0.55">
    </div>
    <div class="ctrl">
      <div class="c-head"><span>Tone (Falante / Brilho)</span><span class="val" id="v_dtn">55%</span></div>
      <input type="range" id="dtn" min="0" max="1" step="0.01" value="0.55">
    </div>
  </div>

  <!-- 2. MODULAÇÃO -->
  <div class="pedal" style="--acc:#a855f7">
    <div class="p-head">
      <span class="p-title">2. MODULAÇÃO</span>
      <button id="btnMon" class="tog tog-off" onclick="toggle('mon')">OFF</button>
    </div>
    <div class="modes">
      <button id="mmd0" class="sel" onclick="setMode('mmd',0)">Chorus</button>
      <button id="mmd1" onclick="setMode('mmd',1)">Flanger</button>
    </div>
    <div class="ctrl">
      <div class="c-head"><span>Intensidade</span><span class="val" id="v_mdp">70%</span></div>
      <input type="range" id="mdp" min="0" max="1" step="0.01" value="0.70">
    </div>
    <div class="ctrl">
      <div class="c-head"><span>Velocidade</span><span class="val" id="v_mrt">1.2 Hz</span></div>
      <input type="range" id="mrt" min="0.2" max="8.0" step="0.1" value="1.2">
    </div>
  </div>

  <!-- 3. DELAY -->
  <div class="pedal" style="--acc:#14b8a6">
    <div class="p-head">
      <span class="p-title">3. DELAY (ECO)</span>
      <button id="btnEon" class="tog tog-off" onclick="toggle('eon')">OFF</button>
    </div>
    <div class="ctrl">
      <div class="c-head"><span>Mix (Volume do Eco)</span><span class="val" id="v_emx">45%</span></div>
      <input type="range" id="emx" min="0" max="1" step="0.01" value="0.45">
    </div>
    <div class="ctrl">
      <div class="c-head"><span>Tempo</span><span class="val" id="v_etm">340 ms</span></div>
      <input type="range" id="etm" min="40" max="650" step="5" value="340">
    </div>
    <div class="ctrl">
      <div class="c-head"><span>Repetições (Feedback)</span><span class="val" id="v_efb">45%</span></div>
      <input type="range" id="efb" min="0" max="0.88" step="0.01" value="0.45">
    </div>
  </div>

  <!-- 4. REVERB -->
  <div class="pedal" style="--acc:#38bdf8">
    <div class="p-head">
      <span class="p-title">4. REVERB (MOLA / HALL)</span>
      <button id="btnRon" class="tog tog-on" onclick="toggle('ron')">ON</button>
    </div>
    <div class="ctrl">
      <div class="c-head"><span>Mix (Seco / Molhado)</span><span class="val" id="v_rmx">55%</span></div>
      <input type="range" id="rmx" min="0" max="1" step="0.01" value="0.55">
    </div>
    <div class="ctrl">
      <div class="c-head"><span>Cauda (Decay)</span><span class="val" id="v_rdc">86%</span></div>
      <input type="range" id="rdc" min="0.20" max="0.94" step="0.01" value="0.86">
    </div>
    <div class="ctrl">
      <div class="c-head"><span>Mola (Intensidade do Boing)</span><span class="val" id="v_rdr">86%</span></div>
      <input type="range" id="rdr" min="0" max="0.72" step="0.01" value="0.62">
    </div>
    <div class="ctrl">
      <div class="c-head"><span>Damp (Menos Brilho)</span><span class="val" id="v_rdp">28%</span></div>
      <input type="range" id="rdp" min="0.05" max="0.80" step="0.01" value="0.28">
    </div>
  </div>

  <!-- 5. TREMOLO -->
  <div class="pedal" style="--acc:#eab308">
    <div class="p-head">
      <span class="p-title">5. TREMOLO</span>
      <button id="btnTon" class="tog tog-off" onclick="toggle('ton')">OFF</button>
    </div>
    <div class="ctrl">
      <div class="c-head"><span>Profundidade</span><span class="val" id="v_tdp">40%</span></div>
      <input type="range" id="tdp" min="0" max="1" step="0.01" value="0.40">
    </div>
    <div class="ctrl">
      <div class="c-head"><span>Velocidade</span><span class="val" id="v_trt">4.8 Hz</span></div>
      <input type="range" id="trt" min="0.5" max="12.0" step="0.1" value="4.8">
    </div>
  </div>

  <!-- SAÍDA -->
  <div class="pedal" style="--acc:#94a3b8">
    <div class="p-head"><span class="p-title">VOLUME MASTER</span></div>
    <div class="ctrl">
      <div class="c-head"><span>Ganho de Saída (0.0x = Teste Mute DAC)</span><span class="val" id="v_vol">3.5x</span></div>
      <input type="range" id="vol" min="0.0" max="10.0" step="0.1" value="3.5">
    </div>
  </div>
</div>

<script>
  const st = {
    bp:0, vol:3.5,
    ngon:1, ngt:0.35, hum:1, lpf:7000,
    don:0, dmd:0, drv:0.55, dtn:0.55,
    mon:0, mmd:0, mrt:1.2,  mdp:0.70,
    eon:0, etm:340, efb:0.45, emx:0.45,
    ron:1, rmx:0.55, rdc:0.86, rdr:0.62, rdp:0.28,
    ton:0, trt:4.8, tdp:0.40
  };
  const effectKeys = ['don','dmd','drv','dtn','mon','mmd','mrt','mdp','eon','etm','efb','emx','ron','rmx','rdc','rdr','rdp','ton','trt','tdp'];
  const sliders = ['vol','ngt','lpf','drv','dtn','mrt','mdp','etm','efb','emx','rmx','rdc','rdr','rdp','trt','tdp'];
  let timer = null;
  const $ = id => document.getElementById(id);

  // Controle de Preset Ativo ('factory' não editável | 'user' editável)
  let activePreset = { type: 'factory', id: 'surf', name: 'Surf Rock', dirty: false };
  let userPresets = [];

  const factoryMap = {
    clean: {},
    surf:  { ron:1, rmx:0.65, rdc:0.89, rdr:0.70, rdp:0.22, ton:1, trt:4.8, tdp:0.35 },
    rock:  { don:1, dmd:0, drv:0.60, dtn:0.58, ron:1, rmx:0.28, rdc:0.72, rdr:0.25, rdp:0.45 },
    metal: { don:1, dmd:1, drv:0.88, dtn:0.52, eon:1, etm:210, efb:0.28, emx:0.24 },
    fuzz:  { don:1, dmd:2, drv:0.85, dtn:0.42, mon:1, mmd:1, mrt:0.6, mdp:0.78, ron:1, rmx:0.48, rdc:0.86, rdr:0.35, rdp:0.38 },
    '80s': { mon:1, mmd:0, mrt:1.2, mdp:0.82, eon:1, etm:380, efb:0.55, emx:0.52, ron:1, rmx:0.58, rdc:0.91, rdr:0.18, rdp:0.32 }
  };

  function markDirty() {
    activePreset.dirty = true;
    renderPresetBar();
  }

  function renderPresetBar() {
    document.querySelectorAll('#factoryGrid button').forEach(b => b.className = '');
    if (activePreset.type === 'factory' && $('fp_' + activePreset.id)) {
      $('fp_' + activePreset.id).className = 'act';
    }

    const uGrid = $('userGrid');
    uGrid.innerHTML = '';
    $('emptyUsr').style.display = (userPresets.length === 0) ? 'block' : 'none';

    userPresets.forEach(p => {
      const btn = document.createElement('button');
      btn.textContent = p.name;
      if (activePreset.type === 'user' && activePreset.id === p.id) {
        btn.className = 'usr-act';
      }
      btn.onclick = () => loadUserPreset(p.id);
      uGrid.appendChild(btn);
    });

    const isUser = (activePreset.type === 'user');
    $('pbName').textContent = 'Preset: ' + activePreset.name + (activePreset.dirty ? ' *' : '');
    const badge = $('pbBadge');
    badge.textContent = isUser ? 'EDITÁVEL' : 'PADRÃO';
    badge.className   = 'pb-badge ' + (isUser ? 'b-edit' : 'b-lock');

    $('btnSaveUsr').disabled = !isUser;
    $('btnDelUsr').disabled  = !isUser;
    $('btnNewUsr').disabled  = (userPresets.length >= 12);
  }

  function render() {
    sliders.forEach(k => { $(k).value = st[k]; });
    $('v_vol').textContent = (st.vol <= 0.01) ? 'MUTE (0.0x)' : parseFloat(st.vol).toFixed(1) + 'x';
    $('v_ngt').textContent = Math.round(st.ngt * 100) + '%';
    $('v_lpf').textContent = (st.lpf >= 15800) ? 'ABERTO (OFF)' : Math.round(st.lpf) + ' Hz';
    $('v_drv').textContent = Math.round(st.drv * 100) + '%';
    $('v_dtn').textContent = Math.round(st.dtn * 100) + '%';
    $('v_mdp').textContent = Math.round(st.mdp * 100) + '%';
    $('v_mrt').textContent = parseFloat(st.mrt).toFixed(1) + ' Hz';
    $('v_emx').textContent = Math.round(st.emx * 100) + '%';
    $('v_etm').textContent = Math.round(st.etm) + ' ms';
    $('v_efb').textContent = Math.round(st.efb * 100) + '%';
    $('v_rmx').textContent = Math.round(st.rmx * 100) + '%';
    $('v_rdc').textContent = Math.round(((st.rdc - 0.20) / 0.74) * 100) + '%';
    $('v_rdr').textContent = Math.round((st.rdr / 0.72) * 100) + '%';
    $('v_rdp').textContent = Math.round(st.rdp * 100) + '%';
    $('v_tdp').textContent = Math.round(st.tdp * 100) + '%';
    $('v_trt').textContent = parseFloat(st.trt).toFixed(1) + ' Hz';

    const bp = $('btnBp');
    bp.textContent = st.bp ? 'BYPASS GERAL (SOM LIMPO)' : 'PEDALEIRA: ATIVA';
    bp.className   = 'master-btn ' + (st.bp ? 'm-off' : 'm-on');

    const bNg = $('btnNgon');
    bNg.textContent = st.ngon ? 'GATE: ON' : 'GATE: OFF';
    bNg.className   = 'tog ' + (st.ngon ? 'tog-on' : 'tog-off');

    const bHm = $('btnHum');
    bHm.textContent = st.hum ? 'HUM 60Hz: ON' : 'HUM 60Hz: OFF';
    bHm.className   = 'tog ' + (st.hum ? 'tog-on' : 'tog-off');

    [['don','btnDon'],['mon','btnMon'],['eon','btnEon'],['ron','btnRon'],['ton','btnTon']].forEach(([k,id]) => {
      const b = $(id);
      b.textContent = st[k] ? 'ON' : 'OFF';
      b.className   = 'tog ' + (st[k] ? 'tog-on' : 'tog-off');
    });

    [0,1,2].forEach(i => $('dmd'+i).className = (st.dmd === i ? 'sel' : ''));
    [0,1].forEach(i   => $('mmd'+i).className = (st.mmd === i ? 'sel' : ''));
    renderPresetBar();
  }

  function sendNow() {
    const q = Object.keys(st).map(k => k + '=' + st[k]).join('&');
    return fetch('/set?' + q).catch(() => {});
  }

  function scheduleSend() {
    render();
    if (timer) return;
    timer = setTimeout(() => { timer = null; sendNow(); }, 45);
  }

  function toggle(k) {
    st[k] = st[k] ? 0 : 1;
    if (effectKeys.includes(k)) markDirty();
    render(); sendNow();
  }

  function setMode(k, v) {
    st[k] = v;
    if (k === 'dmd') st.don = 1;
    if (k === 'mmd') st.mon = 1;
    markDirty();
    render(); sendNow();
  }

  function loadFactory(id, label) {
    st.bp = 0; st.don = 0; st.mon = 0; st.eon = 0; st.ron = 0; st.ton = 0;
    Object.assign(st, factoryMap[id]);
    activePreset = { type: 'factory', id: id, name: label, dirty: false };
    render(); sendNow();
  }

  function loadUserPreset(id) {
    const p = userPresets.find(x => x.id === id);
    if (!p) return;
    st.bp = 0;
    effectKeys.forEach(k => { if (p[k] !== undefined) st[k] = p[k]; });
    activePreset = { type: 'user', id: p.id, name: p.name, dirty: false };
    render(); sendNow();
  }

  async function refreshUserPresets() {
    try {
      const r = await fetch('/presets');
      userPresets = await r.json();
      renderPresetBar();
    } catch (e) {}
  }

  async function createNewUserPreset() {
    if (userPresets.length >= 12) {
      alert('Limite de 12 presets próprios atingido. Exclua um antes de criar outro.');
      return;
    }
    const rawName = prompt('Nome do novo preset:', activePreset.name + ' 2');
    if (!rawName || !rawName.trim()) return;
    await sendNow();
    const url = '/preset/save?id=-1&name=' + encodeURIComponent(rawName.trim());
    const r = await fetch(url);
    const res = await r.json();
    await refreshUserPresets();
    if (res && res.id !== undefined) {
      activePreset = { type: 'user', id: res.id, name: res.name, dirty: false };
      renderPresetBar();
    }
  }

  async function saveCurrentUserPreset() {
    if (activePreset.type !== 'user') return;
    await sendNow();
    const url = '/preset/save?id=' + activePreset.id + '&name=' + encodeURIComponent(activePreset.name);
    const r = await fetch(url);
    const res = await r.json();
    activePreset.dirty = false;
    await refreshUserPresets();
    if (res && res.name) activePreset.name = res.name;
    renderPresetBar();
  }

  async function deleteCurrentUserPreset() {
    if (activePreset.type !== 'user') return;
    if (!confirm('Excluir o preset "' + activePreset.name + '"?')) return;
    await fetch('/preset/delete?id=' + activePreset.id);
    await refreshUserPresets();
    loadFactory('clean', 'Limpo');
  }

  sliders.forEach(k => {
    $(k).addEventListener('input', e => {
      st[k] = parseFloat(e.target.value);
      if (effectKeys.includes(k)) activePreset.dirty = true;
      scheduleSend();
    });
    $(k).addEventListener('change', e => {
      st[k] = parseFloat(e.target.value);
      if (effectKeys.includes(k)) activePreset.dirty = true;
      render(); sendNow();
    });
  });

  // ==========================================
  // CONTROLE DA BARRA DEDICADA DE ROLAGEM
  // ==========================================
  const rail  = $('scrollRail');
  const thumb = $('scrollThumb');
  let draggingRail = false;

  function syncScrollThumb() {
    const docH = document.documentElement.scrollHeight - window.innerHeight;
    const railH = rail.clientHeight - thumb.offsetHeight - 4;
    if (docH <= 0 || railH <= 0) {
      thumb.style.top = '2px';
      return;
    }
    const ratio = Math.min(1, Math.max(0, window.scrollY / docH));
    thumb.style.top = (2 + ratio * railH) + 'px';
  }

  function scrollFromPointer(clientY) {
    const rect = rail.getBoundingClientRect();
    const pad  = thumb.offsetHeight * 0.5;
    const usable = rect.height - thumb.offsetHeight;
    if (usable <= 0) return;
    const ratio = Math.min(1, Math.max(0, (clientY - rect.top - pad) / usable));
    const docH = document.documentElement.scrollHeight - window.innerHeight;
    window.scrollTo(0, ratio * docH);
  }

  rail.addEventListener('pointerdown', e => {
    draggingRail = true;
    rail.setPointerCapture(e.pointerId);
    scrollFromPointer(e.clientY);
  });
  rail.addEventListener('pointermove', e => {
    if (!draggingRail) return;
    scrollFromPointer(e.clientY);
  });
  rail.addEventListener('pointerup', () => { draggingRail = false; });
  rail.addEventListener('pointercancel', () => { draggingRail = false; });
  window.addEventListener('scroll', syncScrollThumb, { passive: true });
  window.addEventListener('resize', syncScrollThumb);

  // Inicialização
  fetch('/state').then(r => r.json()).then(d => {
    Object.assign(st, d);
    render();
    syncScrollThumb();
  }).catch(() => { render(); syncScrollThumb(); });
  refreshUserPresets();
</script>
</body>
</html>
)rawliteral";

// ==========================================
// SERVIDOR WEB E PRESETS (CORE 0)
// ==========================================
void handleRoot() {
  server.send(200, "text/html; charset=utf-8", INDEX_HTML);
}

void handleSet() {
  if (server.hasArg("bp"))   P_BYPASS = (server.arg("bp").toInt() != 0);
  if (server.hasArg("vol"))  P_VOL    = constrain(server.arg("vol").toFloat(), 0.0f, 10.0f);

  if (server.hasArg("ngon")) P_NGON = (server.arg("ngon").toInt() != 0);
  if (server.hasArg("ngt"))  P_NGT  = constrain(server.arg("ngt").toFloat(), 0.0f, 1.0f);
  if (server.hasArg("hum"))  P_HUM  = (server.arg("hum").toInt() != 0);
  if (server.hasArg("lpf"))  P_LPF  = constrain(server.arg("lpf").toFloat(), 2500.0f, 16000.0f);

  if (server.hasArg("don"))  P_DON = (server.arg("don").toInt() != 0);
  if (server.hasArg("dmd"))  P_DMD = constrain(server.arg("dmd").toInt(), 0, 2);
  if (server.hasArg("drv"))  P_DRV = constrain(server.arg("drv").toFloat(), 0.0f, 1.0f);
  if (server.hasArg("dtn"))  P_DTN = constrain(server.arg("dtn").toFloat(), 0.0f, 1.0f);

  if (server.hasArg("mon"))  P_MON = (server.arg("mon").toInt() != 0);
  if (server.hasArg("mmd"))  P_MMD = constrain(server.arg("mmd").toInt(), 0, 1);
  if (server.hasArg("mrt"))  P_MRT = constrain(server.arg("mrt").toFloat(), 0.2f, 8.0f);
  if (server.hasArg("mdp"))  P_MDP = constrain(server.arg("mdp").toFloat(), 0.0f, 1.0f);

  if (server.hasArg("eon"))  P_EON = (server.arg("eon").toInt() != 0);
  if (server.hasArg("etm"))  P_ETM = constrain(server.arg("etm").toFloat(), 40.0f, 650.0f);
  if (server.hasArg("efb"))  P_EFB = constrain(server.arg("efb").toFloat(), 0.0f, 0.88f);
  if (server.hasArg("emx"))  P_EMX = constrain(server.arg("emx").toFloat(), 0.0f, 1.0f);

  if (server.hasArg("ron"))  P_RON = (server.arg("ron").toInt() != 0);
  if (server.hasArg("rmx"))  P_RMX = constrain(server.arg("rmx").toFloat(), 0.0f, 1.0f);
  if (server.hasArg("rdc"))  P_RDC = constrain(server.arg("rdc").toFloat(), 0.20f, 0.94f);
  if (server.hasArg("rdr"))  P_RDR = constrain(server.arg("rdr").toFloat(), 0.0f, 0.72f);
  if (server.hasArg("rdp"))  P_RDP = constrain(server.arg("rdp").toFloat(), 0.05f, 0.80f);

  if (server.hasArg("ton"))  P_TON = (server.arg("ton").toInt() != 0);
  if (server.hasArg("trt"))  P_TRT = constrain(server.arg("trt").toFloat(), 0.5f, 12.0f);
  if (server.hasArg("tdp"))  P_TDP = constrain(server.arg("tdp").toFloat(), 0.0f, 1.0f);

  server.send(200, "text/plain", "OK");
}

void handleState() {
  char json[640];
  snprintf(json, sizeof(json),
    "{\"bp\":%d,\"vol\":%.1f,"
    "\"ngon\":%d,\"ngt\":%.2f,\"hum\":%d,\"lpf\":%.0f,"
    "\"don\":%d,\"dmd\":%d,\"drv\":%.2f,\"dtn\":%.2f,"
    "\"mon\":%d,\"mmd\":%d,\"mrt\":%.1f,\"mdp\":%.2f,"
    "\"eon\":%d,\"etm\":%.0f,\"efb\":%.2f,\"emx\":%.2f,"
    "\"ron\":%d,\"rmx\":%.2f,\"rdc\":%.2f,\"rdr\":%.2f,\"rdp\":%.2f,"
    "\"ton\":%d,\"trt\":%.1f,\"tdp\":%.2f}",
    P_BYPASS ? 1 : 0, P_VOL,
    P_NGON ? 1 : 0, P_NGT, P_HUM ? 1 : 0, P_LPF,
    P_DON ? 1 : 0, P_DMD, P_DRV, P_DTN,
    P_MON ? 1 : 0, P_MMD, P_MRT, P_MDP,
    P_EON ? 1 : 0, P_ETM, P_EFB, P_EMX,
    P_RON ? 1 : 0, P_RMX, P_RDC, P_RDR, P_RDP,
    P_TON ? 1 : 0, P_TRT, P_TDP);
  server.send(200, "application/json", json);
}

void handlePresetsList() {
  String out = "[";
  bool first = true;
  char item[320];
  for (int i = 0; i < MAX_USER_PRESETS; i++) {
    if (!userPresets[i].used) continue;
    if (!first) out += ",";
    first = false;
    UserPreset& p = userPresets[i];
    snprintf(item, sizeof(item),
      "{\"id\":%d,\"name\":\"%s\","
      "\"don\":%d,\"dmd\":%d,\"drv\":%.2f,\"dtn\":%.2f,"
      "\"mon\":%d,\"mmd\":%d,\"mrt\":%.1f,\"mdp\":%.2f,"
      "\"eon\":%d,\"etm\":%.0f,\"efb\":%.2f,\"emx\":%.2f,"
      "\"ron\":%d,\"rmx\":%.2f,\"rdc\":%.2f,\"rdr\":%.2f,\"rdp\":%.2f,"
      "\"ton\":%d,\"trt\":%.1f,\"tdp\":%.2f}",
      i, p.name,
      p.don, p.dmd, p.drv, p.dtn,
      p.mon, p.mmd, p.mrt, p.mdp,
      p.eon, p.etm, p.efb, p.emx,
      p.ron, p.rmx, p.rdc, p.rdr, p.rdp,
      p.ton, p.trt, p.tdp);
    out += item;
  }
  out += "]";
  server.send(200, "application/json", out);
}

void handlePresetSave() {
  int id = server.hasArg("id") ? server.arg("id").toInt() : -1;
  String name = server.hasArg("name") ? sanitizeName(server.arg("name")) : "Preset Custom";

  if (id < 0 || id >= MAX_USER_PRESETS) {
    id = -1;
    for (int i = 0; i < MAX_USER_PRESETS; i++) {
      if (!userPresets[i].used) { id = i; break; }
    }
  }
  if (id < 0) {
    server.send(400, "application/json", "{\"error\":\"full\"}");
    return;
  }

  UserPreset& p = userPresets[id];
  p.used = true;
  strncpy(p.name, name.c_str(), sizeof(p.name) - 1);
  p.name[sizeof(p.name) - 1] = '\0';

  p.don = P_DON ? 1 : 0; p.dmd = P_DMD; p.drv = P_DRV; p.dtn = P_DTN;
  p.mon = P_MON ? 1 : 0; p.mmd = P_MMD; p.mrt = P_MRT; p.mdp = P_MDP;
  p.eon = P_EON ? 1 : 0; p.etm = P_ETM; p.efb = P_EFB; p.emx = P_EMX;
  p.ron = P_RON ? 1 : 0; p.rmx = P_RMX; p.rdc = P_RDC; p.rdr = P_RDR; p.rdp = P_RDP;
  p.ton = P_TON ? 1 : 0; p.trt = P_TRT; p.tdp = P_TDP;

  savePresetsToFlash();

  char resp[96];
  snprintf(resp, sizeof(resp), "{\"ok\":true,\"id\":%d,\"name\":\"%s\"}", id, p.name);
  server.send(200, "application/json", resp);
}

void handlePresetDelete() {
  int id = server.hasArg("id") ? server.arg("id").toInt() : -1;
  if (id >= 0 && id < MAX_USER_PRESETS) {
    userPresets[id].used = false;
    savePresetsToFlash();
  }
  server.send(200, "application/json", "{\"ok\":true}");
}

void webTask(void* param) {
  for (;;) {
    server.handleClient();
    vTaskDelay(pdMS_TO_TICKS(5));
  }
}

// ==========================================
// I2S E TAREFA DE ÁUDIO (CORE 1)
// ==========================================
void setupI2S() {
  // 1. ADC na I2S_NUM_0 (RX)
  i2s_chan_config_t rx_chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  rx_chan_cfg.dma_desc_num  = 6;
  rx_chan_cfg.dma_frame_num = FRAMES_PER_BUFFER;
  i2s_new_channel(&rx_chan_cfg, NULL, &rx_handle);

  i2s_std_config_t rx_std_cfg = {};
  rx_std_cfg.clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG((uint32_t)SAMPLE_RATE);
  rx_std_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
  rx_std_cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
  rx_std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
  rx_std_cfg.gpio_cfg.mclk = ADC_SCK_PIN;
  rx_std_cfg.gpio_cfg.bclk = ADC_BCK_PIN;
  rx_std_cfg.gpio_cfg.ws   = ADC_LRC_PIN;
  rx_std_cfg.gpio_cfg.dout = I2S_GPIO_UNUSED;
  rx_std_cfg.gpio_cfg.din  = ADC_DIN_PIN;

  i2s_channel_init_std_mode(rx_handle, &rx_std_cfg);
  i2s_channel_enable(rx_handle);

  // 2. DAC na I2S_NUM_1 (TX) — Saída Dual-Mono (mesmo sinal em Left e Right)
  i2s_chan_config_t tx_chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
  tx_chan_cfg.dma_desc_num  = 6;
  tx_chan_cfg.dma_frame_num = FRAMES_PER_BUFFER;
  tx_chan_cfg.auto_clear    = true;
  i2s_new_channel(&tx_chan_cfg, &tx_handle, NULL);

  i2s_std_config_t tx_std_cfg = {};
  tx_std_cfg.clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG((uint32_t)SAMPLE_RATE);
  tx_std_cfg.clk_cfg.mclk_multiple = I2S_MCLK_MULTIPLE_256;
  tx_std_cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT, I2S_SLOT_MODE_STEREO);
  tx_std_cfg.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
  tx_std_cfg.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  tx_std_cfg.gpio_cfg.bclk = DAC_BCK_PIN;
  tx_std_cfg.gpio_cfg.ws   = DAC_LRC_PIN;
  tx_std_cfg.gpio_cfg.dout = DAC_DOUT_PIN;
  tx_std_cfg.gpio_cfg.din  = I2S_GPIO_UNUSED;

  i2s_channel_init_std_mode(tx_handle, &tx_std_cfg);
  i2s_channel_enable(tx_handle);
}

void audioTask(void* param) {
  const float escalaIn  = 1.0f / 2147483648.0f;
  const float escalaOut = 2147483647.0f;

  for (;;) {
    size_t bytesRead = 0, bytesWritten = 0;

    if (i2s_channel_read(rx_handle, audioBuffer, sizeof(audioBuffer), &bytesRead, portMAX_DELAY) == ESP_OK) {
      bool  bp   = P_BYPASS;
      float vol  = P_VOL;

      bool  ngon = P_NGON; float ngt = P_NGT; bool hum = P_HUM; float lpf = P_LPF;
      bool  don  = P_DON;  int   dmd = P_DMD; float drv = P_DRV; float dtn = P_DTN;
      bool  mon  = P_MON;  int   mmd = P_MMD; float mrt = P_MRT; float mdp = P_MDP;
      bool  eon  = P_EON;  float etm = P_ETM; float efb = P_EFB; float emx = P_EMX;
      bool  ron  = P_RON;  float rmx = P_RMX; float rdc = P_RDC; float rdr = P_RDR; float rdp = P_RDP;
      bool  ton  = P_TON;  float trt = P_TRT; float tdp = P_TDP;

      if (fabsf(lpf - lastLpfFreq) > 10.0f) {
        deHissLpf.setLPF(lpf, 0.707f, SAMPLE_RATE);
        lastLpfFreq = lpf;
      }

      float tremStep = (6.2831853f * trt) / SAMPLE_RATE;
      size_t total   = bytesRead / sizeof(int32_t);

      for (size_t i = 0; i < total; i += 2) {
        if (vol <= 0.01f) {
          audioBuffer[i]     = 0;
          audioBuffer[i + 1] = 0;
          continue;
        }

        // Soma entrada em mono
        float inL = (float)audioBuffer[i]     * escalaIn;
        float inR = (float)audioBuffer[i + 1] * escalaIn;
        float x   = (inL + inR) * 0.70f;

        // DC Blocker
        float sig = x - dcPrevIn + 0.995f * dcPrevOut;
        dcPrevIn  = x;
        dcPrevOut = sig;

        // 0A. Filtro de Zumbido (60Hz + 120Hz + Sub-grave 75Hz)
        if (hum) {
          sig = subHpf.process(sig);
          sig = hum60.process(sig);
          sig = hum120.process(sig);
        }

        // 0B. Detector do Noise Gate lê o sinal LIMPO (Sidechain)
        updateNoiseGateSidechain(sig, ngon, ngt);

        if (!bp) {
          // 1. Drive recebe o sinal limpo integral (sem ser picotado antes)
          if (don) sig = processDrive(sig, dmd, drv, dtn);

          // VCA do Noise Gate atua APÓS o Drive e ANTES do Delay/Reverb
          sig *= gateGain;

          // 2. Modulação
          sig = processMod(sig, mon, mmd, mrt, mdp);

          // 3. Delay (caudas seguem tocando quando o gate fecha)
          sig = processDelay(sig, eon, etm, efb, emx);

          // 4. Reverb (caudas seguem tocando quando o gate fecha)
          sig = processReverb(sig, ron, rmx, rdc, rdr, rdp);

          // 5. Tremolo
          if (ton) {
            float lfo = 0.5f + 0.5f * sinf(tremPhase);
            sig *= (1.0f - tdp) + tdp * lfo;
            tremPhase += tremStep;
            if (tremPhase >= 6.2831853f) tremPhase -= 6.2831853f;
          }
        } else {
          sig *= gateGain;
        }

        // 0C. Redutor de Chiado Agudo (De-Hiss LPF na saída)
        if (lpf < 15800.0f) {
          sig = deHissLpf.process(sig);
        }

        // Volume Master + Soft Limiter
        sig *= vol;
        if (sig > 0.72f) {
          sig = 0.72f + 0.26f * tanhf((sig - 0.72f) / 0.26f);
        } else if (sig < -0.72f) {
          sig = -0.72f + 0.26f * tanhf((sig + 0.72f) / 0.26f);
        }

        // Saída Dual-Mono: mesmo sinal idêntico no Left e no Right
        int32_t outSample = (int32_t)(sig * escalaOut);
        audioBuffer[i]     = outSample;
        audioBuffer[i + 1] = outSample;
      }

      i2s_channel_write(tx_handle, audioBuffer, bytesRead, &bytesWritten, portMAX_DELAY);
    }
  }
}

void setup() {
  Serial.begin(115200);

  loadPresetsFromFlash();

  // Inicializa filtros anti-ruído e pré-EQ do Drive antes de ligar o áudio
  subHpf.setHPF(75.0, 0.707, (double)SAMPLE_RATE);
  hum60.setNotch(60.0, 8.0, (double)SAMPLE_RATE);
  hum120.setNotch(120.0, 10.0, (double)SAMPLE_RATE);
  deHissLpf.setLPF(P_LPF, 0.707f, SAMPLE_RATE);
  drvMidBoost.setPeaking(800.0f, 1.1f, 4.5f, SAMPLE_RATE);

  setupI2S();

  WiFi.mode(WIFI_AP);
  WiFi.softAP(WIFI_SSID, WIFI_PASS);
  WiFi.setTxPower(WIFI_POWER_8_5dBm);

  server.on("/", handleRoot);
  server.on("/set", handleSet);
  server.on("/state", handleState);
  server.on("/presets", handlePresetsList);
  server.on("/preset/save", handlePresetSave);
  server.on("/preset/delete", handlePresetDelete);
  server.begin();

  xTaskCreatePinnedToCore(audioTask, "AudioDSP", 8192, NULL, 5, NULL, 1);
  xTaskCreatePinnedToCore(webTask,   "WebUI",    8192, NULL, 1, NULL, 0);
}

void loop() {
  vTaskDelay(pdMS_TO_TICKS(1000));
}