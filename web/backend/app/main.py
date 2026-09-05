"""
API do sistema de trancas Clavis.

Reune: auth JWT + CRUD de dispositivos + auditoria (fase 2), ponte MQTT
(aiomqtt) consumindo state/evt -> DB + broadcast WebSocket e endpoints de
comando lock/unlock/cfg (fase 3), e os hooks de auth/ACL de device do EMQX
(fase 4, router mqtt_hook em /internal/mqtt/*). Tudo sobre SQLAlchemy async; no
boot cria as tabelas (dev) e semeia o admin inicial do .env se nao houver
nenhum usuario.

Proximas fases: anti-replay do abrir (HMAC/nonce, fase 5) e front-end (fase 6).
"""

import logging
from contextlib import asynccontextmanager

from fastapi import FastAPI
from fastapi.middleware.cors import CORSMiddleware

from app import mqtt
from app.api import auth, commands, devices, mqtt_hook, ws
from app.config import get_settings
from app.db import SessionLocal, init_models
from app.security import get_user_by_username, hash_password

settings = get_settings()

# Loggers da app ("clavis.*") em INFO com handler proprio: o uvicorn so configura
# os loggers dele, entao sem isto o `log.info` (ex.: "ponte MQTT conectada")
# some e so os warnings aparecem - o que confunde o diagnostico da ponte.
_clavis_log = logging.getLogger("clavis")
_clavis_log.setLevel(logging.INFO)
if not _clavis_log.handlers:
    _h = logging.StreamHandler()
    _h.setFormatter(logging.Formatter("%(levelname)s:     %(name)s: %(message)s"))
    _clavis_log.addHandler(_h)
    _clavis_log.propagate = False


async def _seed_admin() -> None:
    """Cria o admin inicial (owner) se a tabela de usuarios estiver vazia."""
    from app.models import User

    async with SessionLocal() as session:
        existing = await get_user_by_username(session, settings.admin_username)
        if existing is not None:
            return
        # so semeia se NAO ha nenhum usuario (1o boot)
        from sqlalchemy import select

        any_user = (await session.execute(select(User).limit(1))).scalar_one_or_none()
        if any_user is not None:
            return
        session.add(
            User(
                username=settings.admin_username,
                password_hash=hash_password(settings.admin_password),
                role="owner",
            )
        )
        await session.commit()


@asynccontextmanager
async def lifespan(app: FastAPI):
    await init_models()
    await _seed_admin()
    mqtt.start()          # ponte MQTT em background (reconecta sozinha)
    yield
    await mqtt.stop()     # encerra a ponte no shutdown


app = FastAPI(title="Clavis API", version="0.2.0", lifespan=lifespan)

app.add_middleware(
    CORSMiddleware,
    allow_origins=settings.cors_origins_list,
    allow_credentials=True,
    allow_methods=["*"],
    allow_headers=["*"],
)

app.include_router(auth.router)
app.include_router(devices.router)
app.include_router(commands.router)
app.include_router(ws.router)
app.include_router(mqtt_hook.router)   # hooks de auth/ACL do EMQX (fase 4)


@app.get("/health")
async def health():
    return {"status": "ok"}
