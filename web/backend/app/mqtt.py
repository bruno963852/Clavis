"""
Ponte MQTT <-> DB <-> WebSocket (fase 3).

O backend conecta ao broker como conta de servico e assina os topicos de todas
as trancas:
  tranca/{id}/avail    (retained, LWT)  online|offline
  tranca/{id}/state    (retained)       LOCKED|UNLOCKED
  tranca/{id}/evt      (JSON)           eventos de auditoria (espelha o firmware)
  tranca/{id}/cfg/res  (JSON)           resultado de um comando de configuracao

Cada mensagem: atualiza o estado de runtime do Device e/ou grava um LockEvent,
e faz broadcast para os browsers via WebSocket (sem polling). Publicacao de
comandos (set / cfg/set) e feita por publish_set()/publish_cfg(), usadas pelos
endpoints REST.

Robustez: um loop de reconexao mantem a ponte viva; se o broker cair (ou nem
existir, em dev), o resto da API continua funcionando e a ponte tenta de novo.
"""

import asyncio
import contextlib
import json
import logging
from datetime import datetime, timezone

import aiomqtt

from app.api.ws import manager
from app.config import get_settings
from app.db import SessionLocal
from app.models import Device, LockEvent

log = logging.getLogger("clavis.mqtt")
settings = get_settings()

_client: aiomqtt.Client | None = None   # setado quando conectado; None caso contrario
_task: asyncio.Task | None = None
_stop = False


def _base() -> str:
    return settings.mqtt_base_topic


def _split_topic(topic: str) -> tuple[str, str] | None:
    """`tranca/{id}/{sub...}` -> (id, sub). None se nao casar o padrao."""
    parts = topic.split("/")
    if len(parts) < 3 or parts[0] != _base():
        return None
    return parts[1], "/".join(parts[2:])


async def process_message(session, topic: str, payload: str) -> list[dict]:
    """Aplica uma mensagem ao DB e devolve as mensagens de broadcast (para WS).
    Pura em relacao a rede: recebe a sessao, facil de testar isoladamente."""
    parsed = _split_topic(topic)
    if parsed is None:
        return []
    device_id, sub = parsed

    from sqlalchemy import select

    dev = (
        await session.execute(select(Device).where(Device.device_id == device_id))
    ).scalar_one_or_none()
    if dev is None:
        log.warning("mensagem de device desconhecido: %s", device_id)
        return []

    now = datetime.now(timezone.utc)
    dev.last_seen_at = now
    out: list[dict] = []

    if sub == "avail":
        dev.availability = "online" if payload.strip() == "online" else "offline"
    elif sub == "state":
        st = payload.strip()
        if st in ("LOCKED", "UNLOCKED"):
            dev.state = st
    elif sub in ("evt", "cfg/res"):
        try:
            data = json.loads(payload)
        except (ValueError, TypeError):
            data = {"tipo": "raw", "detalhe": payload}
        # campos opcionais de telemetria que alguns eventos carregam
        if isinstance(data.get("rssi"), int):
            dev.rssi = data["rssi"]
        if isinstance(data.get("fw"), str):
            dev.firmware = data["fw"]
        if sub == "cfg/res":
            # o firmware responde {"op","ok","detalhe"} (sem "tipo"): aqui vira
            # um evento de auditoria legivel, com o resultado no proprio tipo
            tipo = "CFG_OK" if data.get("ok") else "CFG_FALHOU"
            origem = "mqtt"
            detalhe = f"{data.get('op', '?')}: {data.get('detalhe', '')}".strip(": ")
        else:
            tipo = str(data.get("tipo", "?"))
            origem = str(data.get("origem", "esp"))
            detalhe = None if data.get("detalhe") is None else str(data.get("detalhe"))
        ev = LockEvent(
            device_pk=dev.id,
            tipo=tipo,
            origem=origem,
            detalhe=detalhe,
        )
        session.add(ev)
        await session.flush()  # atribui ev.id/ts
        out.append(
            {
                "kind": "event",
                "device_id": device_id,
                "event": {
                    "id": ev.id,
                    "tipo": ev.tipo,
                    "origem": ev.origem,
                    "detalhe": ev.detalhe,
                    "ts": (ev.ts or now).isoformat(),
                },
            }
        )

    await session.commit()

    # snapshot do estado do device apos a atualizacao (sempre util ao browser)
    out.insert(
        0,
        {
            "kind": "device",
            "device_id": device_id,
            "availability": dev.availability,
            "state": dev.state,
            "rssi": dev.rssi,
            "firmware": dev.firmware,
            "last_seen_at": now.isoformat(),
        },
    )
    return out


async def _run() -> None:
    """Loop de conexao/consumo com reconexao automatica."""
    global _client
    topics = [
        (f"{_base()}/+/avail", 1),
        (f"{_base()}/+/state", 1),
        (f"{_base()}/+/evt", 1),
        (f"{_base()}/+/cfg/res", 1),
    ]
    while not _stop:
        try:
            async with aiomqtt.Client(
                hostname=settings.mqtt_host,
                port=settings.mqtt_port,
                username=settings.mqtt_username or None,
                password=settings.mqtt_password or None,
            ) as client:
                _client = client
                for t, q in topics:
                    await client.subscribe(t, qos=q)
                log.info("ponte MQTT conectada a %s:%s", settings.mqtt_host, settings.mqtt_port)
                async for message in client.messages:
                    payload = (
                        message.payload.decode("utf-8", "replace")
                        if isinstance(message.payload, (bytes, bytearray))
                        else str(message.payload)
                    )
                    try:
                        async with SessionLocal() as session:
                            msgs = await process_message(session, str(message.topic), payload)
                        for m in msgs:
                            await manager.broadcast(m)
                    except Exception:  # noqa: BLE001 - uma msg ruim nao derruba a ponte
                        log.exception("falha ao processar mensagem MQTT")
        except aiomqtt.MqttError as e:
            _client = None
            if _stop:
                break
            log.warning("MQTT indisponivel (%s); tentando de novo em %ss", e, settings.mqtt_reconnect_seconds)
            await asyncio.sleep(settings.mqtt_reconnect_seconds)
        finally:
            _client = None


def start() -> None:
    """Inicia a ponte em background (chamado no lifespan)."""
    global _task, _stop
    _stop = False
    _task = asyncio.create_task(_run())


async def stop() -> None:
    """Encerra a ponte (chamado no shutdown do lifespan)."""
    global _stop
    _stop = True
    if _task is not None:
        _task.cancel()
        with contextlib.suppress(asyncio.CancelledError):
            await _task


class MqttUnavailable(RuntimeError):
    """Broker indisponivel: comando nao pode ser publicado agora."""


async def _publish(topic: str, payload: str) -> None:
    if _client is None:
        raise MqttUnavailable("ponte MQTT desconectada")
    await _client.publish(topic, payload.encode("utf-8"), qos=1)


async def publish_set(device_id: str, payload: str) -> None:
    """Publica em tranca/{id}/set. Transporte puro: o payload ja vem pronto (na
    fase 5, o envelope JSON assinado montado por commands.py)."""
    await _publish(f"{_base()}/{device_id}/set", payload)


async def publish_cfg_raw(device_id: str, payload: str) -> None:
    """Publica em tranca/{id}/cfg/set. Transporte puro: o payload ja vem pronto
    (o envelope assinado, com a senha cifrada, montado por commands.py)."""
    await _publish(f"{_base()}/{device_id}/cfg/set", payload)
