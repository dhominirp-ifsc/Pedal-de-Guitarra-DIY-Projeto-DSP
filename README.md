# Pedaleira Multi-Efeitos Digital para Guitarra (ESP32-S3)

Projeto acadêmico de uma pedaleira multi-efeitos digital baseada no microcontrolador **ESP32-S3**, com front-end analógico de alta impedância (**TL072**), conversores de áudio I2S (**PCM1808** e **PCM5102A**) e interface web local via Wi-Fi com presets salvos em memória Flash.

**Autores:** Dhomini Ricardo Prochnow e Diogo Henrique de França Santos

---

## Recursos Principais

- **Processamento Dual-Core (48 kHz / 32 bits):** Core 1 dedicado ao DSP em tempo real (blocos DMA de 64 amostras) e Core 0 dedicado ao servidor web e armazenamento Flash.
- **Cadeia DSP completa:**
  - Filtros Biquad em precisão dupla (`double`): HPF 75 Hz e Notch 60 Hz / 120 Hz.
  - **Noise Gate em topologia Sidechain** (histerese 45%, *hold* de 120 ms).
  - **Drive com Oversampling 2× (96 kHz internos):** modos *Overdrive*, *Distortion* e *Fuzz* com pré-EQ em 800 Hz e controle de *Tone*.
  - **Modulação** (*Chorus* e *Flanger*), **Delay** (até 650 ms), **Reverb de Schroeder**, **Tremolo** e **De-Hiss**.
- **Interface Web Local (`http://192.168.4.1`):** 6 presets de fábrica protegidos + até 12 presets personalizáveis salvos via `Preferences`, com barra de rolagem lateral dedicada para uso em celular.
- **Hardware dedicado:** Alimentação padrão de pedal **9 V DC** (proteção `1N5819` + regulador `7805` com `1N4007`), pré-amp com ganho AC ajustável (`1×` a `31,3×`), filtro anti-aliasing (`15,9 kHz`), proteção do ADC (`±2,1 V`), buffer P10 e saída P2 *dual-mono*. Placa confeccionada em fresadora CNC (*bottom layer*).

---

## Pinagem I2S (ESP32-S3)

| Periférico | Sinal | GPIO ESP32-S3 |
| :--- | :--- | :---: |
| **ADC PCM1808 (`I2S_NUM_0` RX)** | MCLK / SCK | `17` |
| **ADC PCM1808 (`I2S_NUM_0` RX)** | BCK | `7` |
| **ADC PCM1808 (`I2S_NUM_0` RX)** | LRC / WS | `16` |
| **ADC PCM1808 (`I2S_NUM_0` RX)** | DIN (ADC OUT) | `15` |
| **DAC PCM5102A (`I2S_NUM_1` TX)** | BCK | `3` |
| **DAC PCM5102A (`I2S_NUM_1` TX)** | LRC / WS | `9` |
| **DAC PCM5102A (`I2S_NUM_1` TX)** | DOUT (DAC DIN) | `46` |

---

## Como Compilar e Usar

1. Instale a **Arduino IDE** e adicione o pacote de placas **esp32 by Espressif Systems** (versão 3.x, compatível com `driver/i2s_std.h`).
2. Abra `firmware/pedaleira_esp32s3/pedaleira_esp32s3.ino`.
3. Selecione a placa **ESP32S3 Dev Module** (versão 4.0.0 da Espressif Board Library) e faça o upload.
4. Conecte seu celular ou PC à rede Wi-Fi **`Pedal-ESP32`** e acesse **`http://192.168.4.1`** no navegador.

---

## Galeria do Protótipo

## Galeria do Protótipo

### Placa Eletrônica (PCB CNC)
![Placa Montada](imagens/placa_superior.jpg)
![Placa sem Módulos](imagens/placa_superior_sem_modulos.jpg)
![Face Inferior CNC](imagens/placa_inferior_cnc.jpg)

### Interface Web Local
![Interface Web - Presets](imagens/interface_web1.png)
![Interface Web - Anti-Ruído e Drive](imagens/interface_web2.png)
![Interface Web - Modulação e Delay](imagens/interface_web3.png)
![Interface Web - Reverb, Tremolo e Master](imagens/interface_web4.png)
