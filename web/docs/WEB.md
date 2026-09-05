# web — dashboard e back-end das trancas

Sistema de controle online das trancas FR10: **broker MQTT + back-end FastAPI +
front-end SPA**, atrás do **Traefik** (proxy reverso + TLS), hospedado numa VPS.
Cenário: **um admin** controlando várias trancas.

Visão do repositório em [../README.md](../../README.md); arquitetura de sistema em
[../ARCHITECTURE.md](../../ARCHITECTURE.md); firmware em [../firmware](../../firmware).

## Stack recomendada (e por quê)

| Camada | Escolha | Por quê | Alternativa |
|--------|---------|---------|-------------|
| Proxy/TLS | **Traefik v3** + Let's Encrypt (ACME) | roteia web e MQTT; certificados automáticos; config por labels do compose | Caddy, Nginx+certbot |
| Broker MQTT | **EMQX 5** | MQTT 5; **auth/ACL por HTTP hook** batendo no back-end (device autenticado no DB); dashboard; wss | Mosquitto (mais leve, auth via plugin) |
| Back-end | **FastAPI** + Uvicorn | pedido; async nativo, Pydantic v2, OpenAPI, WebSocket | Litestar |
| Cliente MQTT (back) | **aiomqtt** | asyncio-native (paho por baixo), casa com FastAPI | paho puro |
| Banco | **PostgreSQL 16** | estado, usuários, **auditoria**; robusto | +TimescaleDB p/ histórico de eventos |
| ORM/migrações | **SQLAlchemy 2.0 async** (asyncpg) + **Alembic** | padrão maduro; migrações versionadas | SQLModel |
| Auth admin | **OAuth2 JWT** (python-jose) + **argon2** (passlib) | login do admin; hash forte | fastapi-users |
| Front-end | **React 18 + TypeScript + Vite** | pedido (SPA de dashboard); DX excelente | Vue/Nuxt, SvelteKit |
| UI | **Tailwind CSS + shadcn/ui** | componentes acessíveis, tema claro/escuro | MUI, Mantine |
| Dados/estado (front) | **TanStack Query** + WebSocket | cache/refetch + tempo real do estado das trancas | Redux Toolkit Query |
| Gráficos | **Recharts** | histórico de aberturas/eventos | visx |
| Empacotamento | **Docker + docker compose** | pedido; um arquivo descreve todo o sistema | — |

## Fluxo de dados

```
ESP32 ──MQTT/TLS(8883)──▶ EMQX ──MQTT──▶ FastAPI ──WS/REST(HTTPS)──▶ React (browser)
                           ▲                 │
                           │ auth/ACL hook   ▼
                           └──────────────  PostgreSQL (estado, usuários, auditoria)
Traefik termina TLS de app./api./broker. e roteia cada um.
```

- Dispositivo publica `state`/`evt` e assina `set`/`cfg` (esquema em
  [../ARCHITECTURE.md](../../ARCHITECTURE.md)).
- Back-end consome MQTT, persiste no Postgres e **faz broadcast por WebSocket**
  para o browser (estado em tempo real, sem polling).
- Browser fala só com o back-end (REST + WS). **Nunca** direto com o broker.

## Estrutura de pastas (alvo)

```
web/
├── docker-compose.yml        # traefik, emqx, postgres, backend, frontend
├── .env.example              # copie para .env e preencha os segredos
├── backend/
│   ├── Dockerfile
│   ├── requirements.txt
│   └── app/
│       ├── main.py           # app FastAPI + lifespan do agente MQTT
│       ├── config.py         # settings (pydantic-settings)
│       ├── mqtt.py           # ponte MQTT ↔ DB ↔ WebSocket
│       ├── db.py             # engine/sessão SQLAlchemy async
│       ├── models.py         # Device, LockEvent, User(admin)
│       ├── security.py       # JWT, hashing, anti-replay do "abrir"
│       └── api/              # routers: auth, devices, commands, ws, mqtt-hook
├── emqx/emqx.conf            # authn/authz HTTP dos devices (token = MQTT_HOOK_TOKEN)
├── design/                   # mocks das telas (Login, Main, Tranca, Conta, Modais)
└── frontend/
    ├── Dockerfile            # multi-stage: node build → nginx
    ├── nginx.conf
    ├── package.json
    ├── .env.development      # VITE_API_URL=http://localhost:8000
    └── src/
        ├── api/              # client.ts (fetch+JWT), types.ts, hooks.ts (TanStack Query)
        ├── auth/             # AuthContext (login/logout, /auth/me)
        ├── realtime/         # useRealtime: WebSocket → cache (sem polling)
        ├── components/       # ui/ (Button, Field, Badge, Card, Modal, Toast), layout/, devices/
        ├── pages/            # Login, Devices (dashboard), DeviceDetail, Account
        ├── lib/              # format.ts (pt-BR, rótulos de eventos), theme.ts
        └── styles/           # tokens.css (design system) + index.css (Tailwind)
```

## Segurança (é uma fechadura)

- **TLS em tudo** (Traefik/ACME para web e broker).
- **Credencial única por tranca**; EMQX autentica cada device via hook HTTP no
  back-end e aplica **ACL** (device só acessa `tranca/{id}/#`).
- **Admin**: JWT, senha com argon2, só HTTPS, rate-limit no login.
- **Comando `abrir` com anti-replay**: back-end assina payload (HMAC + nonce +
  timestamp) com a chave da tranca; o ESP verifica antes de acionar. Um broker/DB
  comprometido não abre portas sozinho.
- **Auditoria**: toda abertura/tentativa/erro no Postgres (quem, quando, origem).
- **Segredos** via `.env`/secrets, nunca no código; imagens sem segredo embutido.

## Rodar (desenvolvimento → produção)

```bash
cp .env.example .env      # preencha DOMAIN, e-mail ACME, senhas, JWT secret
docker compose up -d      # sobe traefik, emqx, postgres, backend, frontend
```

Em produção: apontar os DNS `app.`, `api.` e `broker.` do seu domínio para a VPS;
o Traefik emite os certificados automaticamente.

## Plano de implementação (fases)

1. **Esqueleto/infra**: docker-compose com Traefik+EMQX+Postgres+backend+frontend
   subindo (healthchecks, TLS de dev). *(scaffold já neste diretório)*
2. **Back-end base** ✅ (2026-08-27): modelos (User/Device/LockEvent), auth JWT
   (argon2), CRUD de dispositivos + eventos, seed do admin (papel `owner`) no 1º
   boot. Multi-admin ready (`/auth/admins`). Dev roda em **SQLite** sem Postgres
   (`DATABASE_URL` default `sqlite+aiosqlite`); o compose sobrepõe para Postgres.
   Migrações Alembic ficam para produção (hoje `create_all` no boot). Testado de
   ponta a ponta via TestClient. Comandos (lock/unlock/cfg) dependem da ponte
   MQTT (fase 3).
3. **Ponte MQTT** ✅ (2026-08-27): `aiomqtt` (conta de serviço) assina
   `tranca/+/avail|state|evt|cfg/res`, atualiza o estado de runtime do device +
   grava `LockEvent`, e faz **broadcast WebSocket** (`/ws?token=`). Endpoints
   `POST /devices/{id}/lock|unlock` publicam em `set`; `POST /devices/{id}/cfg`
   em `cfg/set`. Loop de reconexão: sem broker (dev) a API segue de pé e a ponte
   tenta de novo; comando sem broker → 503. `process_message` testado
   isoladamente (persistência + broadcast). Anti-replay do abrir = fase 5.
4. **Auth de device no EMQX** ✅ (2026-09-05): hooks HTTP no backend
   (`app/api/mqtt_hook.py`) — `POST /internal/mqtt/auth` (authn: `device_id` +
   segredo MQTT conferido contra o hash) e `POST /internal/mqtt/acl` (authz:
   device só acessa `tranca/{device_id}/#`; a conta de serviço da ponte é
   superuser). Protegidos por `MQTT_HOOK_TOKEN` (header `X-Hook-Token`),
   **fail-closed**: token ausente/errado → 403 (nega). O EMQX é apontado para
   eles por `emqx/emqx.conf` (montado no serviço EMQX). Backend **testado via
   TestClient** (`tests/test_mqtt_hook.py`, 12 casos) e o conjunto **validado de
   ponta a ponta contra um `emqx/emqx:5.8.6` real** (2026-09-05): segredo certo
   conecta; errado/inexistente → `Not authorized`; conta de serviço = superuser;
   ACL nega subscribe fora de `tranca/{id}/#` **inclusive por wildcard**
   (`tranca/+/set` → SUBACK `0x87`). Achado e corrigido nessa validação: o
   `emqx.conf` montado SOBRE o da imagem precisa manter os blocos
   `node`/`cluster`/`dashboard` — `node.cookie`/`node.data_dir` são obrigatórios
   sem default; sem eles o EMQX nem sobe (`required_field node.cookie`). O
   `x-hook-token` no `emqx.conf` **tem que ser igual** ao `MQTT_HOOK_TOKEN` do
   `.env`. Ao testar ACL: no MQTT v5 um subscribe negado **não é exceção** — vem
   como SUBACK reason `0x87`; publish negado é descartado em silêncio
   (`deny_action = ignore`, default).
5. **Anti-replay do abrir** ✅ (2026-09-05, lado back-end): cada tranca ganha uma
   `cmd_key` (256 bits) no cadastro (exibida 1x, com o segredo MQTT; guardada em
   claro pois HMAC é simétrico — ver `models.py`). `lock`/`unlock` vão ASSINADOS
   (`app/signing.py`): envelope JSON `{cmd, ts, nonce, sig}` com
   `sig = HMAC-SHA256(cmd_key, device_id\ncmd\nts\nnonce)` publicado em `set`;
   auditoria registra o `nonce`. Device sem chave → 409 (fail-closed, não envia
   comando não assinado); `POST /devices/{id}/rotate-cmd-key` rotaciona.
   **Testado via TestClient** (`test_signing.py` + `test_commands.py`). Lado
   firmware **implementado** (2026-09-05): `firmware/main/cmd_verify.c` (HMAC via
   PSA + janela ±30 s + cache de nonce); o `hmac-test` on-device bate **byte a
   byte** com o `signing.py`, e a cadeia host (API → assinatura → EMQX → assinante
   com as credenciais reais do device → `verify`) foi validada sem o ESP e, em
   seguida, **de ponta a ponta na tranca real** (2026-09-05: `POST /lock` →
   LOCKED em 1,5 s; `POST /unlock` → UNLOCKED em 2,5 s; HMAC verificado no ESP
   em 7 ms). cfg ainda vai em claro (assinar quando o firmware consumir).
6. **Front-end** ✅ (2026-09-05): SPA React 18 + TypeScript + Vite + Tailwind
   sobre os tokens do [design system](DESIGN_SYSTEM.md) (dark-first, tema claro),
   fiel aos mocks de `web/design/`. Telas: **login** (JWT), **dashboard** (cards
   com badge de status, RSSI, ação rápida, resumo por status, cadastro de tranca
   → modal com os segredos exibidos **1x** + comandos prontos para o console do
   ESP), **detalhe da tranca** (estado com abrir/trancar, histórico de eventos em
   português, conexão MQTT/RSSI/firmware, renomear, remover com confirmação por
   nome, rotação da `cmd_key`) e **conta** (dados, trocar senha, lista/criação de
   administradores). **Tempo real** por WebSocket (`/ws?token=`) aplicado direto
   no cache do TanStack Query (sem polling; reconexão com backoff). A ação
   abrir/trancar só aparece como concluída quando o **sensor confirma** (evento
   `state` via WS); sem confirmação em 15 s, avisa. A ação é um **botão único que
   alterna**, com a direção vinda do **último `state` conhecido** (não do status),
   para o rótulo continuar coerente quando a tranca fica offline. **Sem `state`
   nenhum** (online, mas o sensor ainda não reportou) a UI **não infere direção**:
   o detalhe mostra *Abrir* e *Trancar* separados com um aviso, e o card do
   dashboard desabilita a ação e manda abrir o detalhe — é uma fechadura, um
   toggle que adivinha poderia trancar quando se queria abrir. **Validado no browser
   (Playwright headless) contra o backend + a tranca real**: login → dashboard →
   detalhe → *Trancar* confirmado em **1,3 s** → *Abrir* em **2,3 s**, toasts e
   histórico atualizando ao vivo, tema claro e layout mobile. Fora do escopo por
   enquanto (sem backend/firmware): gestão de senhas/tempos/reset via `cfg` e
   códigos de recuperação/reset de senha.
7. **Subida na VPS + endurecimento**: TLS de verdade (Traefik/ACME para web e
   **broker 8883**, com o CA no ESP), Postgres no lugar do SQLite, rate-limit no
   login, backups, observabilidade, OTA. **Decisão (2026-09-05): esta fase fica
   para o fim** — o certificado depende de um domínio real, então TLS no MQTT só
   é testável na hora de subir. Até lá o broker é 1883 em claro na LAN de dev.

### Rodar o front-end em desenvolvimento

```bash
cd web/backend && .venv/bin/uvicorn app.main:app --port 8000   # API (CORS libera :5173)
cd web/frontend && npm install && npm run dev                  # http://localhost:5173
```

`frontend/.env.development` aponta `VITE_API_URL` para `http://localhost:8000`;
em produção o Dockerfile recebe `VITE_API_URL=https://api.<DOMAIN>` (build arg do
compose). `npm run build` = `tsc -b` + Vite (≈ 270 kB de JS, 82 kB gzip).
Estrutura: `src/api` (cliente HTTP, tipos, hooks), `src/auth` (sessão),
`src/realtime` (WebSocket → cache), `src/components/{ui,layout,devices}`,
`src/pages`, `src/lib` (formatação pt-BR, tema).

> Do lado do firmware, Wi‑Fi + agente MQTT (comandos assinados) já estão
> implementados e validados na tranca real — ver [../CLAUDE.md](../../CLAUDE.md).
> Pendências cruzadas: TLS no MQTT (8883 + CA no ESP) e o canal `cfg`
> (o backend publica, o firmware ainda não consome).
