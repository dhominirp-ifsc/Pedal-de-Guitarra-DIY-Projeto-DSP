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
- **Hardware dedicado:** Alimentação obrigatória padrão de pedal **9 V DC** (proteção `1N5819` + regulador `7805` com `1N4007`), pré-amp com ganho AC ajustável (`1×` a `31,3×`), filtro anti-aliasing (`15,9 kHz`), proteção do ADC (`±2,1 V`), buffer P10 e saída P2 *dual-mono*. Placa confeccionada em fresadora CNC (*bottom layer*).

---

## Modificação Obrigatória no Módulo ADC PCM1808

> [!IMPORTANT]
> **Remova os dois capacitores cerâmicos SMD destacados abaixo antes de montar o módulo PCM1808 na placa.**

Nos testes experimentais, verificou-se que esses dois capacitores nas entradas analógicas do módulo comercial formam um filtro passa-baixas muito agressivo, cortando os agudos e abafando o timbre da guitarra. Como o pré-amplificador deste projeto já possui um filtro anti-aliasing dimensionado em **15,9 kHz** (`R15 = 1 kΩ`, `C15 = 10 nF`) — além da filtragem anti-aliasing interna do próprio CI `PCM1808` —, a remoção deles restabelece a largura de banda projetada.

![Capacitores removidos no módulo PCM1808](imagens/fotos_pcb/capacitores_removidos_pcm1808.png)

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

1. Instale a **Arduino IDE** e adicione o pacote de placas **esp32 by Espressif Systems** na versão **4.0.0** (compatível com `driver/i2s_std.h`).
2. Abra `firmware/pedaleira_esp32s3/pedaleira_esp32s3.ino`.
3. Selecione a placa **ESP32S3 Dev Module** e faça o upload via USB.
4. Alimente a placa com uma fonte externa **9 V DC** padrão de pedal.
5. Conecte seu celular ou PC à rede Wi-Fi **`Pedal-ESP32`** (senha "12345678") e acesse **`http://192.168.4.1`** no navegador.

> [!NOTE]
> A porta USB alimenta apenas o microcontrolador **ESP32-S3** (para gravação de firmware e monitor serial). A placa não opera sob alimentação USB — o uso da fonte externa de **9 V DC** é obrigatório para o funcionamento do pedal.

---

## Galeria do Protótipo

### Placa Eletrônica (PCI CNC)
![Placa Montada](imagens/fotos_pcb/captura_superior_com_modulos.png)
![Placa sem Módulos](imagens/fotos_pcb/captura_superior_sem_modulos.png)
![Face Inferior CNC](imagens/fotos_pcb/captura_inferior.png)

### Interface Web Local
![Interface Web - Presets](imagens/pagina_web/configuracao_presets.png)
![Interface Web - Anti-Ruído e Drive](imagens/pagina_web/anti-ruido_e_distorcoes.png)
![Interface Web - Modulação e Delay](imagens/pagina_web/modulacao_e_delay.png)
![Interface Web - Reverb, Tremolo e Master](imagens/pagina_web/reverb_tremolo_e_volume.png)
