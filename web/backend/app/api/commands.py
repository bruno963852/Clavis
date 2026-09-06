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
app/signing.py). Um broker/DB comprometido nao abre portas sozinho.

O `cfg` usa o MESMO envelope assinado e, alem disso, CIFRA a senha nova
(user-add/visit-add/admin-set) com uma chave derivada da cmd_key: uma senha de
usuario abre a porta, e enquanto o broker roda sem TLS ela seria legivel por
quem esta na rede - e pelo proprio broker. As demais operacoes nao transmitem
segredo algum: a senha do admin ja vive no NVS do ESP.
"""

import json

from fastapi import APIRouter, Depends, HTTPException, status
from sqlalchemy.ext.asyncio import AsyncSession

from app import mqtt
from app.db import get_session
from app.models import Device, LockEvent, User
from app.schemas import CfgCommand
from app.security import get_current_user
from app.signing import sign_cfg, sign_command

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
    body: CfgCommand,
    user: User = Depends(get_current_user),
    session: AsyncSession = Depends(get_session),
):
    """Envia uma operacao de configuracao ASSINADA (e com a senha nova CIFRADA)
    para `cfg/set`. Como no lock/unlock, a resposta 202 diz apenas que o comando
    foi publicado; o resultado real chega depois em `cfg/res` e vira evento.

    A senha nunca e persistida nem registrada na auditoria - so o `op` (e a
    posicao, quando houver), para nao gravar no banco algo que abre a porta."""
    dev = await _get_or_404(session, device_pk)
    if not dev.cmd_key:
        raise HTTPException(
            status_code=status.HTTP_409_CONFLICT,
            detail="Tranca sem chave de comando; use POST /devices/{id}/rotate-cmd-key e reprovisione o ESP",
        )
    op = body.op.value
    envelope = sign_cfg(dev.cmd_key, dev.device_id, op, body.args(), senha=body.senha)
    try:
        await mqtt.publish_cfg_raw(dev.device_id, json.dumps(envelope))
    except mqtt.MqttUnavailable:
        raise HTTPException(
            status_code=status.HTTP_503_SERVICE_UNAVAILABLE,
            detail="Broker MQTT indisponivel; comando nao enviado",
        )
    detalhe = op
    if body.pos is not None:
        detalhe += f" pos={body.pos}"
    if body.nome:
        detalhe += f" {body.nome}"
    await _registrar(session, dev, "COMANDO_CFG", user.username,
                     detalhe=f"{detalhe} nonce={envelope['nonce']}")
    return {"status": "enviado", "op": op}
