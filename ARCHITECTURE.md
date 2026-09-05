# Arquitetura de sistema — trancas FR10 online

Objetivo: controlar e monitorar **várias trancas** FR10 pela internet, por um
**dashboard customizado**, com **um admin**. Decisão: sistema próprio numa **VPS**
(broker MQTT + back-end FastAPI + front-end React), atrás do **Traefik** (proxy
reverso + TLS). Stack detalhada e plano em [web/README.md](web/docs/WEB.md).

> É uma **fechadura**: segurança e disponibilidade vêm antes de conveniência.

Alternativas consideradas (registradas, não escolhidas): **Home Assistant**
(rápido, mas voltado a 1 casa/1 admin, exige host próprio) e **ThingsBoard**
(multi-tenant/frota, mais pesado). O transporte **MQTT/TLS** aqui vale para todas.

## Princípios

- **O ESP é sempre cliente** (conexão de saída MQTT/TLS). Nenhuma porta aberta
  para um dispositivo que destranca portas. NAT-friendly, escala para N trancas.
- **A tranca funciona offline.** O teclado físico nunca é afetado; se a internet
  cair, a porta continua operável localmente.
- **Reuso da API.** O agente MQTT do firmware é só mais um transporte sobre
  [firmware/API.md](firmware/docs/API.md) (`tranca.h`) — mesmo padrão do console.
- **O browser nunca fala com o broker.** Só com o back-end (REST + WebSocket).

## Topologia

```
┌─────────────┐  Wi-Fi (cliente)    ┌─────────┐        ┌──────────┐   REST/WS   ┌──────────┐
│  ESP32-C6   │──── MQTT/TLS ───────▶│  EMQX   │◀─MQTT─▶│ FastAPI  │◀──(HTTPS)──▶│  React   │
│  + FR10     │◀────────────────────│ (broker)│        │ back-end │             │ (browser)│
│  API tranca │   comandos           └─────────┘        └────┬─────┘             └──────────┘
└─────────────┘                          ▲                   │
 teclado sempre                          │ auth/ACL hook     ▼
 funciona (offline)                      └──────────────  PostgreSQL (estado, usuários, auditoria)

        Traefik termina TLS (Let's Encrypt) e roteia:  app.<dom> → front,  api.<dom> → back,  broker.<dom>:8883 → EMQX
```

Tudo em Docker na VPS (ver [web/docker-compose.yml](web/docker-compose.yml)).

## Contrato firmware ↔ back-end (tópicos MQTT)

`ID` único por tranca (derivado do MAC/efuse). Base: `tranca/{ID}`.

| Tópico | Sentido | Retained | Conteúdo |
|--------|---------|----------|----------|
| `tranca/{ID}/avail` | ESP→ | sim (LWT) | `online` / `offline` |
| `tranca/{ID}/state` | ESP→ | sim | `LOCKED` / `UNLOCKED` (sensor IO21) |
| `tranca/{ID}/set` | →ESP | não | `LOCK` / `UNLOCK` (+ payload assinado, ver Segurança) |
| `tranca/{ID}/evt` | ESP→ | não | JSON: abertura/tentativa/erro (auditoria) |
| `tranca/{ID}/cfg/set` | →ESP | não | JSON: `{op:"user-add", senha:"..."}` etc. |
| `tranca/{ID}/cfg/res` | ESP→ | não | resultado do cfg (ok/falha) |

O back-end consome `state`/`evt`/`cfg/res`, persiste no Postgres e faz
**broadcast por WebSocket** ao browser; publica em `set`/`cfg/set`.

## Segurança (inegociável)

- **TLS em tudo** (Traefik/ACME para web e broker).
- **Credencial única por tranca**; EMQX autentica cada device por **hook HTTP** no
  back-end e aplica **ACL** (device só acessa `tranca/{ID}/#`).
- **Admin**: JWT, senha com argon2, só HTTPS, rate-limit no login.
- **Comando `abrir` com anti-replay**: back-end assina o payload (HMAC + nonce +
  timestamp) com a chave da tranca; o ESP verifica antes de acionar. Broker/DB
  comprometido não abre portas sozinho. Envelope em `tranca/{ID}/set` (JSON):
  `{"cmd":"UNLOCK","ts":<unix>,"nonce":"<hex>","sig":"<hmac_sha256_hex>"}`, onde
  `sig = HMAC-SHA256(cmd_key, "device_id\ncmd\nts\nnonce")` — incluir o
  `device_id` amarra a assinatura àquela tranca. O ESP recusa `ts` fora de ±30 s
  e `nonce` já visto (cache curto, só cobre a janela). A `cmd_key` (256 bits) é
  provisionada por tranca: gerada no cadastro (exibida 1x), guardada no back-end
  e no NVS do ESP; rotacionável por `POST /devices/{id}/rotate-cmd-key`. **Lado
  ESP implementado** em `firmware/main/cmd_verify.c` (HMAC via PSA Crypto, janela
  ±30 s, cache de 32 nonces, recusa relógio não sincronizado); o comando
  `hmac-test` confere o HMAC on-device contra o vetor do `signing.py`. **Validado
  de ponta a ponta na tranca real** (2026-09-05): comando assinado pelo back-end
  → EMQX → ESP verifica → motor → sensor → estado de volta ao back-end.
- **Auditoria**: toda abertura/tentativa/erro no Postgres (quem, quando, origem).
- **Segredos** via `.env`/secrets, nunca no código.

## Camadas

| Camada | O que é | Onde |
|--------|---------|------|
| Fechadura | API `tranca_*` (matriz, tamper, cadastro, sensor IO21) | `firmware/components/tranca` |
| Agente MQTT | mapeia tópicos ↔ API; publica estado/eventos; LWT; verifica assinatura (`cmd_verify`) — TLS pendente | `firmware/main/mqtt_agent.c` ✅ |
| Conectividade | Wi-Fi STA (credenciais do NVS, provisão pelo console) + SNTP | `firmware/main/wifi_controller.c` ✅ |
| Broker | EMQX; auth/ACL via hooks HTTP do back-end (`emqx/emqx.conf`) — TLS via Traefik | `web/` (Docker) ✅ |
| Back-end | FastAPI: REST + WebSocket + ponte MQTT + auditoria + assinatura de comandos | `web/backend` ✅ |
| Front-end | React/Vite: login, trancas em tempo real (WS), abrir/trancar confirmados pelo sensor, cadastro (segredos 1x), histórico, conta | `web/frontend` ✅ |
| Borda | Traefik: TLS/ACME + roteamento | `web/` (Docker) |

## Fases

Firmware: **(1)** senhas → NVS ✅ · **(2)** Wi-Fi + provisão (pelo console, no
NVS) ✅ · **(3)** agente MQTT reusando `tranca.h` ✅ (TLS pendente) · **(4)** OTA.
Web: fases 1–6 ✅ (infra, back-end, ponte MQTT, auth de device, anti-replay,
front-end) — ver [web/docs/WEB.md](web/docs/WEB.md); resta a fase 7
(endurecimento).

> Estado (2026-09-05): a cadeia completa **browser → API → EMQX → ESP → FR10 →
> sensor → browser** está validada na tranca real (trancar 1,3 s / abrir 2,3 s
> medidos na UI). Próximo: **canal `cfg` no firmware**. O **TLS no MQTT ficou
> para a subida na VPS** (decisão do Bruno): o certificado depende do
> Traefik/ACME num domínio real, então não há como validá-lo na bancada. Até lá,
> o broker roda em 1883 na LAN de desenvolvimento.
