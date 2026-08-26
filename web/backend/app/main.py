"""
API do sistema de trancas (esqueleto).

Responsabilidades (a implementar por fases, ver ../README.md):
  - REST: auth (JWT), CRUD de dispositivos, comandos (lock/unlock/cadastro).
  - WebSocket: empurra estado/eventos em tempo real para o browser.
  - Ponte MQTT (aiomqtt): consome tranca/{id}/state|evt -> DB + broadcast WS;
    publica em tranca/{id}/set e cfg/set.
  - Hook de auth/ACL do EMQX: /internal/mqtt/auth valida credencial do device.

Este arquivo sobe um app minimo com /health e o esqueleto do lifespan do MQTT.
"""

from contextlib import asynccontextmanager

from fastapi import FastAPI


@asynccontextmanager
async def lifespan(app: FastAPI):
    # TODO fase 3: iniciar o consumidor MQTT (aiomqtt) em background:
    #   async with aiomqtt.Client(host=..., port=...) as client:
    #       subscribe tranca/+/state, tranca/+/evt, tranca/+/cfg/res
    #       for message in client.messages: persistir + broadcast WS
    yield
    # TODO: encerrar tarefas de fundo


app = FastAPI(title="Trancas API", version="0.1.0", lifespan=lifespan)

# TODO fase 2+: incluir routers
# from app.api import auth, devices, commands, ws, mqtt_hook
# app.include_router(auth.router)
# app.include_router(devices.router)
# app.include_router(commands.router)
# app.include_router(ws.router)
# app.include_router(mqtt_hook.router)


@app.get("/health")
async def health():
    return {"status": "ok"}
