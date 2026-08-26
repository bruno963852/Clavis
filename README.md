# Tranca FR10 + ESP32-C6 — sistema completo

Projeto DIY/educacional para controlar e configurar a **própria** fechadura
Intelbras FR10 por um ESP32-C6, com controle **local** (o teclado físico continua
funcionando) e **remoto** (dashboard online para várias trancas, um admin).

## Estrutura do repositório

```
.
├── README.md          # este arquivo
├── CLAUDE.md          # contexto/estado de trabalho (carregado pelo assistente)
├── ARCHITECTURE.md    # arquitetura de sistema + contrato MQTT (firmware↔web)
├── firmware/          # firmware ESP-IDF (ESP32-C6)
│   └── docs/          # documentação do firmware
└── web/               # sistema online (broker + back-end + front-end, Docker)
    └── docs/          # documentação da web
```

- **[firmware/](firmware/)** — controla a tranca por espelhamento da matriz do
  teclado + tamper + botão de cadastro, lê o sensor de lingueta e expõe uma API
  (`tranca.h`) e um console de comandos.
- **[web/](web/)** — broker MQTT + back-end FastAPI + front-end SPA, atrás do
  Traefik (TLS), em Docker.

## Documentação

Cada submódulo tem seus próprios docs; o que cruza os dois fica na raiz.

**Firmware** — [firmware/docs/](firmware/docs/):

| Doc | Assunto |
|-----|---------|
| [FIRMWARE.md](firmware/docs/FIRMWARE.md) | Visão geral do firmware, como funciona, como usar |
| [HARDWARE.md](firmware/docs/HARDWARE.md) | Pinout, fiação, tensões medidas, avisos elétricos |
| [API.md](firmware/docs/API.md) | API da fechadura (funções derivadas do manual) |
| [Manual FR10 (PDF)](firmware/docs/Manual_Guia_FR_10_01-26_site_0.pdf) | Manual oficial da FR10 |

**Web** — [web/docs/](web/docs/):

| Doc | Assunto |
|-----|---------|
| [WEB.md](web/docs/WEB.md) | Stack e plano do sistema online (broker/back/front) |
| [DESIGN_SYSTEM.md](web/docs/DESIGN_SYSTEM.md) | Design system do dashboard (Clavis) |

**Sistema** — [ARCHITECTURE.md](ARCHITECTURE.md): arquitetura ponta a ponta e o
contrato MQTT entre firmware e web.

## Como o ESP controla a tranca (resumo)

Espelhamento ("mirror"): para apertar a tecla `(linha, coluna)`, a linha vira
saída e acompanha o nível da coluna — reproduz o curto da tecla física. Em
repouso tudo fica em entrada (alta impedância), então o teclado físico não é
perturbado. Feedback real de estado pelo sensor de lingueta (IO21). Sem LEDs no
teclado nesta unidade — feedback observável = buzzer + sensor.

## Começar

- Firmware: `cd firmware && idf.py build` (ESP-IDF v6.0.2). Ver [FIRMWARE.md](firmware/docs/FIRMWARE.md).
- Web: `cd web && cp .env.example .env && docker compose up -d`. Ver [WEB.md](web/docs/WEB.md).

## Estado atual

- Firmware: operação (abrir/trancar) confirmada pelo sensor; console de comandos;
  autoteste. Em aberto: cadastro pelo botão IO22 (ver [CLAUDE.md](CLAUDE.md)).
- Web: **scaffold e plano** definidos; implementação por fases.
