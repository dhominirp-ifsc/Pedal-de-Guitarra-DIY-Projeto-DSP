# Pedaleira Multi-Efeitos Digital para Guitarra (ESP32-S3)

Projeto acadêmico de uma pedaleira multi-efeitos digital para guitarra elétrica baseada no microcontrolador **ESP32-S3**, integrando front-end analógico de alta impedância (**TL072**), conversores de áudio I2S de 32 bits (**PCM1808** e **PCM5102A**), placa de circuito impresso confeccionada em fresadora CNC e interface web local via Wi-Fi com presets salvos em memória Flash.

**Autores:** Dhomini Ricardo Prochnow e Diogo Henrique de França Santos

---

## Fluxo do Sinal

```text
Guitarra (P10) ──▶ Pré-Amp / Anti-Aliasing (TL072) ──▶ ADC I2S (PCM1808)
                                                               │
                                                               ▼
Saída P10 (Buffer TL072) / P2 Dual-Mono ◀── DAC I2S (PCM5102A) ◀── ESP32-S3 (DSP Core 1)
```

---

## Recursos Principais

### Processamento DSP em Tempo Real (Core 1 — 48 kHz / 32 bits)
- **Execução determinística:** Tarefa dedicada de áudio (`audioTask`) em blocos DMA de 64 amostras (~1,33 ms por bloco), isolada da pilha Wi-Fi.
- **Filtros anti-ruído em precisão dupla (`double`):** Passa-altas em 75 Hz e filtros *Notch* em 60 Hz e 120 Hz.
- **Noise Gate em topologia Sidechain:** Detector de envelope monitorando o sinal limpo da entrada (histerese de 45%, *hold* de 120 ms), com atuação do VCA pós-Drive e pré-efeitos temporais para preservar o *sustain* e as caudas de ambiência.
- **Drive com Oversampling 2× (96 kHz internos):** Modos *Overdrive*, *Distortion* e *Fuzz*, com pré-filtragem passa-altas, realce de médios em 800 Hz (+4,5 dB) e controle de *Tone* de dois polos.
- **Efeitos temporais e de modulação:** *Chorus*, *Flanger*, *Delay* (até 650 ms), *Reverb* de Schroeder (3 *Allpass* em série + 4 *Comb* em paralelo com *damping*), *Tremolo*, filtro *De-Hiss* ajustável (2,5 kHz a 16 kHz) e *Soft Limiter* na saída.

### Interface Web Local e Presets (Core 0)
- **Acesso sem internet e sem aplicativo:** Ponto de acesso Wi-Fi local **`Pedal-ESP32`** (potência reduzida a 8,5 dBm para minimizar EMI) servindo a interface em **`http://192.168.4.1`**.
- **Gerenciamento de presets:** 6 presets de fábrica protegidos contra sobrescrita + até 12 presets personalizáveis salvos em memória Flash (`Preferences`).
- **Ergonomia móvel:** Barra de rolagem lateral dedicada para navegação segura em smartphones sem alterar sliders acidentalmente.

### Hardware Dedicado (PCI Fresada em CNC)
- **Alimentação padrão de pedal (9 V DC — obrigatória para operação):** Proteção contra inversão de polaridade (`1N5819`), barramento analógico de 9 V para maior *headroom* no `TL072` e regulador linear `7805` (com proteção `1N4007`) fornecendo 5 V ao circuito digital. A porta USB serve apenas para alimentar/programar o ESP32-S3 — a placa não opera sob alimentação USB.
- **Pré-tratamento analógico (`TL072` — `U1:A`):** Impedância de entrada de ~687 kΩ, polarização virtual em 4,5 V, ganho AC ajustável via trimpot de 100 kΩ (`1×` a `31,3×`), filtro passa-baixas anti-aliasing em **15,9 kHz** (`R15 = 1 kΩ`, `C15 = 10 nF`) e proteção de entrada do ADC por diodos `1N4148` (±2,1 V).
- **Saídas duplas:** Saída P10 mono bufferizada com ganho unitário (`TL072` — `U1:B`, proteção contra curto e supressão de estalos) e saída P2 *dual-mono* integrada no módulo `PCM5102A`.

---

## Estrutura do Repositório

```text
Pedal-de-Guitarra-DIY-Projeto-DSP/
├── firmware/
│   └── pedaleira_esp32s3/
│       └── pedaleira_esp32s3.ino   # Código-fonte completo (DSP + Interface Web)
├── hardware/
│   ├── esquematico_proteus.pdf     # Esquemático eletrônico completo
│   ├── projeto_proteus.pdsprj      # Projeto editável no Proteus
│   └── gerber_cnc/                 # Arquivos de usinagem CNC (bottom layer)
├── imagens/
│   ├── mod_pcm1808_capacitores.png # Capacitores SMD removidos no módulo PCM1808
│   ├── placa_superior.jpg          # Vista superior da placa montada
│   ├── placa_superior_sem_modulos.jpg
│   ├── placa_inferior_cnc.jpg      # Face inferior usinada em CNC
│   └── interface_web1..4.png       # Capturas de tela da interface web local
├── LICENSE                         # Licença MIT
└── README.md
```

---

## Modificação Obrigatória no Módulo ADC PCM1808

> [!IMPORTANT]
> **Remova fisicamente os dois capacitores cerâmicos SMD destacados abaixo antes de montar o módulo PCM1808 na placa.**

Nos testes experimentais de bancada, verificou-se que os dois capacitores SMD presentes nas entradas analógicas (`LIN` e `RIN`) da placa comercial do `PCM1808` formam um filtro passa-baixas excessivamente agressivo, atenuando prematuramente os agudos e deixando o timbre da guitarra abafado.

Como o circuito de pré-tratamento analógico deste projeto já implementa um filtro passa-baixas anti-aliasing dimensionado em **15,9 kHz** (`R15 = 1 kΩ`, `C15 = 10 nF`) — adequado à amostragem de 48 kHz e à preservação dos harmônicos do instrumento — e o próprio CI `PCM1808` já dispõe de filtragem anti-aliasing interna, a remoção desses dois capacitores elimina a filtragem redundante e restabelece a resposta em frequência projetada.

![Capacitores SMD removidos no módulo ADC PCM1808](imagens/mod_pcm1808_capacitores.png)

---

## Pinagem I2S (ESP32-S3)

| Periférico I2S | Sinal | GPIO ESP32-S3 | Função |
| :--- | :--- | :---: | :--- |
| **ADC PCM1808 (`I2S_NUM_0` RX)** | MCLK / SCK | `17` | Relógio mestre (`12,288 MHz = 256 × fs`) |
| **ADC PCM1808 (`I2S_NUM_0` RX)** | BCK | `7` | Relógio serial de bits (*Bit Clock*) |
| **ADC PCM1808 (`I2S_NUM_0` RX)** | LRC / WS | `16` | Seleção de canal esquerdo/direito (`48 kHz`) |
| **ADC PCM1808 (`I2S_NUM_0` RX)** | DIN (ADC OUT) | `15` | Recepção digital das amostras da guitarra |
| **DAC PCM5102A (`I2S_NUM_1` TX)** | BCK | `3` | Relógio serial de bits do DAC |
| **DAC PCM5102A (`I2S_NUM_1` TX)** | LRC / WS | `9` | Seleção de canal esquerdo/direito (`48 kHz`) |
| **DAC PCM5102A (`I2S_NUM_1` TX)** | DOUT (DAC DIN) | `46` | Transmissão *dual-mono* para o DAC |

---

## Como Compilar e Usar

1. Instale a **Arduino IDE** e adicione o pacote de placas **esp32 by Espressif Systems** na versão **4.0.0** (compatível com o driver `driver/i2s_std.h`).
2. Abra o arquivo `firmware/pedaleira_esp32s3/pedaleira_esp32s3.ino`.
3. No menu **Ferramentas**, selecione a placa **ESP32S3 Dev Module** e faça o upload para o microcontrolador via USB.
4. Alimente a placa obrigatoriamente por uma fonte externa **9 V DC** padrão de pedal e ajuste o trimpot de 100 kΩ para casar o ganho com a saída da sua guitarra sem saturar o ADC.
5. Conecte seu celular ou computador à rede Wi-Fi **`Pedal-ESP32`** e acesse **`http://192.168.4.1`** no navegador.

> [!NOTE]
> A conexão USB alimenta exclusivamente o microcontrolador **ESP32-S3** (para gravação de firmware e monitor serial). A placa e os estágios analógicos/conversores **não operam sob alimentação USB** — é indispensável conectar a fonte externa de **9 V DC** para o funcionamento da pedaleira.

---

## Galeria do Protótipo

### Placa Eletrônica (PCI CNC)

![Vista superior da placa montada](imagens/placa_superior.jpg)
![Vista superior da placa sem os módulos](imagens/placa_superior_sem_modulos.jpg)
![Face inferior usinada em fresadora CNC](imagens/placa_inferior_cnc.jpg)

### Interface Web Local

![Interface Web - Controle de Presets](imagens/interface_web1.png)
![Interface Web - Anti-Ruído e Drive](imagens/interface_web2.png)
![Interface Web - Modulação e Delay](imagens/interface_web3.png)
![Interface Web - Reverb, Tremolo e Volume Master](imagens/interface_web4.png)

---

## Licença

Este projeto é distribuído sob a licença **MIT**. Consulte o arquivo [`LICENSE`](LICENSE) para mais detalhes.
