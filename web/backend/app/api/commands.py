"""
Comandos para as trancas (publicam via MQTT e registram na auditoria).

  POST /devices/{pk}/unlock  - abre  (publica UNLOCK em tranca/{id}/set)
  POST /devices/{pk}/lock    - tranca (publica LOCK)
  POST /devices/{pk}/cfg     - comando de configuracao (JSON em cfg/set)

O resultado REAL (confirmado pelo sensor) volta de forma assincrona pelos
topicos state/evt/cfg-res e chega ao browser pela ponte MQTT + WebSocket; estes
endpoints so ENVIAM o comando e registram a intencao (quem/quando).

Anti-replay (fase 5): lock/unlock vao ASSINADOS (HMAC + nonce + timestamp, com a
cmd_key da tranca) num envelope JSON; o ESP verifica antes de acionar (ver
app/signing.py). Um broker/DB comprometido nao abre portas sozinho. O cfg ainda
vai em claro (assinar o cfg fica para quando o firmware consumir os dois).
"""

import json

from fastapi import APIRouter, Depends, HTTPException, status
from sqlalchemy.ext.asyncio import AsyncSession

from app import mqtt
from app.db import get_session
from app.models import Device, LockEvent, User
from app.security import get_current_user
from app.signing import sign_command

router = APIRouter(prefix="/devices", tags=["commands"])


async def _get_or_404(session: AsyncSession, device_pk: int) -> Device:
    device = await session.get(Device, device_pk)
    if device is None:
        raise HTTPException(status_code=status.HTTP_404_NOT_FOUND, detail="Tranca nao encontrada")
    return device


async def _registrar(session: AsyncSession, dev: Device, tipo: str, ator: str, detalhe: str | None = None) -> None:
    session.add(
        LockEvent(device_pk=dev.id, tipo=tipo, origem="dashboard", ator=ator, detalhe=detalhe)
    )
    await session.commit()


async def _enviar(session: AsyncSession, device_pk: int, comando: str, tipo: str, user: User):
    dev = await _get_or_404(session, device_pk)
    if not dev.cmd_key:
        # device de antes da fase 5 (sem chave): nao da para assinar. Fail-closed:
        # nao envia comando nao assinado. Rotacione a chave e reprovisione o ESP.
        raise HTTPException(
            status_code=status.HTTP_409_CONFLICT,
            detail="Tranca sem chave de comando; use POST /devices/{id}/rotate-cmd-key e reprovisione o ESP",
        )
    envelope = sign_command(dev.cmd_key, dev.device_id, comando)
    try:
        await mqtt.publish_set(dev.device_id, json.dumps(envelope))
    except mqtt.MqttUnavailable:
        raise HTTPException(
            status_code=status.HTTP_503_SERVICE_UNAVAILABLE,
            detail="Broker MQTT indisponivel; comando nao enviado",
        )
    # auditoria registra o nonce (rastreabilidade), nunca a assinatura/chave
    await _registrar(session, dev, tipo, user.username, detalhe=f"nonce={envelope['nonce']}")
    return {"status": "enviado", "comando": comando}


@router.post("/{device_pk}/unlock", status_code=status.HTTP_202_ACCEPTED)
async def unlock(
    device_pk: int,
    user: User = Depends(get_current_user),
    session: AsyncSession = Depends(get_session),
):
    return await _enviar(session, device_pk, "UNLOCK", "COMANDO_ABRIR", user)


@router.post("/{device_pk}/lock", status_code=status.HTTP_202_ACCEPTED)
async def lock(
    device_pk: int,
    user: User = Depends(get_current_user),
    session: AsyncSession = Depends(get_session),
):
    return await _enviar(session, device_pk, "LOCK", "COMANDO_TRANCAR", user)


@router.post("/{device_pk}/cfg", status_code=status.HTTP_202_ACCEPTED)
async def cfg(
    device_pk: int,
    payload: dict,
    user: User = Depends(get_current_user),
    session: AsyncSession = Depends(get_session),
):
    dev = await _get_or_404(session, device_pk)
    op = str(payload.get("op", "?"))
    try:
        await mqtt.publish_cfg(dev.device_id, payload)
    except mqtt.MqttUnavailable:
        raise HTTPException(
            status_code=status.HTTP_503_SERVICE_UNAVAILABLE,
            detail="Broker MQTT indisponivel; comando nao enviado",
        )
    await _registrar(session, dev, "COMANDO_CFG", user.username, detalhe=op)
    return {"status": "enviado", "op": op}
