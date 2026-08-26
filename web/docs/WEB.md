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
└── frontend/
    ├── Dockerfile            # multi-stage: node build → nginx
    ├── nginx.conf
    ├── package.json
    └── src/                  # App, páginas, componentes, hook de WebSocket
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
2. **Back-end base**: modelos (Device/Event/User), migrações, auth JWT, CRUD de
   dispositivos.
3. **Ponte MQTT**: `aiomqtt` consome `state/evt`, grava no DB, faz broadcast WS;
   endpoints REST `POST /devices/{id}/lock|unlock` publicam em `set`.
4. **Auth de device no EMQX**: hook HTTP → `/internal/mqtt/auth` + ACL por device.
5. **Anti-replay do abrir** (HMAC/nonce) + auditoria completa.
6. **Front-end**: login, lista de trancas com estado em tempo real, ações
   (abrir/trancar), tela de cadastro de usuários, histórico de eventos.
7. **Endurecimento**: rate-limit, backups do Postgres, observabilidade, OTA do
   firmware.

> Pré-condição do lado do firmware: fechar o cadastro pelo IO22 (ver
> [../CLAUDE.md](../../CLAUDE.md)) e implementar Wi-Fi + agente MQTT reusando
> `tranca.h`.
