"""
Router de dispositivos (trancas): CRUD + eventos.

  GET    /devices                     - lista com estado de runtime
  POST   /devices                     - cadastra (retorna MQTT secret + cmd_key 1x)
  GET    /devices/{id}                 - detalhe
  PATCH  /devices/{id}                 - renomeia
  DELETE /devices/{id}                 - remove
  POST   /devices/{id}/rotate-cmd-key  - nova chave de assinatura (retorna 1x)
  GET    /devices/{id}/events          - historico de eventos (auditoria)

Ao cadastrar, o device recebe DOIS segredos, exibidos em claro UMA vez (para
provisionar no ESP): a credencial MQTT (o banco guarda so o hash) e a cmd_key
(chave de assinatura anti-replay dos comandos, fase 5; guardada em claro - ver
models.py). Comandos (lock/unlock/cfg) ficam no router commands.py.
"""

import secrets

from fastapi import APIRouter, Depends, HTTPException, Query, status
from sqlalchemy import select
from sqlalchemy.ext.asyncio import AsyncSession

from app.db import get_session
from app.models import Device, LockEvent, User
from app.schemas import (
    CmdKeyOut,
    DeviceCreate,
    DeviceCreated,
    DeviceOut,
    DeviceUpdate,
    EventOut,
)
from app.security import get_current_user, hash_password
from app.signing import new_cmd_key

router = APIRouter(prefix="/devices", tags=["devices"])


async def _get_or_404(session: AsyncSession, device_pk: int) -> Device:
    device = await session.get(Device, device_pk)
    if device is None:
        raise HTTPException(status_code=status.HTTP_404_NOT_FOUND, detail="Tranca nao encontrada")
    return device


@router.get("", response_model=list[DeviceOut])
async def list_devices(
    _: User = Depends(get_current_user),
    session: AsyncSession = Depends(get_session),
):
    res = await session.execute(select(Device).order_by(Device.name))
    return list(res.scalars())


@router.post("", response_model=DeviceCreated, status_code=status.HTTP_201_CREATED)
async def create_device(
    body: DeviceCreate,
    _: User = Depends(get_current_user),
    session: AsyncSession = Depends(get_session),
):
    exists = await session.execute(
        select(Device).where(Device.device_id == body.device_id)
    )
    if exists.scalar_one_or_none() is not None:
        raise HTTPException(
            status_code=status.HTTP_409_CONFLICT, detail="device_id ja cadastrado"
        )
    # credencial MQTT (guardada so como hash) + chave de assinatura de comandos
    # (guardada em claro; ver models.py). Ambas exibidas 1x, para provisionar o ESP.
    mqtt_secret = secrets.token_urlsafe(24)
    cmd_key = new_cmd_key()
    device = Device(
        device_id=body.device_id,
        name=body.name,
        mqtt_secret_hash=hash_password(mqtt_secret),
        cmd_key=cmd_key,
    )
    session.add(device)
    await session.commit()
    await session.refresh(device)
    # devolve os campos do device + os segredos em claro (unica vez)
    return DeviceCreated(
        **DeviceOut.model_validate(device).model_dump(),
        mqtt_secret=mqtt_secret,
        cmd_key=cmd_key,
    )


@router.get("/{device_pk}", response_model=DeviceOut)
async def get_device(
    device_pk: int,
    _: User = Depends(get_current_user),
    session: AsyncSession = Depends(get_session),
):
    return await _get_or_404(session, device_pk)


@router.patch("/{device_pk}", response_model=DeviceOut)
async def update_device(
    device_pk: int,
    body: DeviceUpdate,
    _: User = Depends(get_current_user),
    session: AsyncSession = Depends(get_session),
):
    device = await _get_or_404(session, device_pk)
    device.name = body.name
    await session.commit()
    await session.refresh(device)
    return device


@router.delete("/{device_pk}", status_code=status.HTTP_204_NO_CONTENT)
async def delete_device(
    device_pk: int,
    _: User = Depends(get_current_user),
    session: AsyncSession = Depends(get_session),
):
    device = await _get_or_404(session, device_pk)
    await session.delete(device)
    await session.commit()


@router.post("/{device_pk}/rotate-cmd-key", response_model=CmdKeyOut)
async def rotate_cmd_key(
    device_pk: int,
    _: User = Depends(get_current_user),
    session: AsyncSession = Depends(get_session),
):
    """Gera uma nova chave de assinatura de comandos e a devolve UMA vez. Use ao
    provisionar o ESP (ou se a chave vazar). Depois disso, reprovisionar o ESP
    com a nova chave - a antiga deixa de assinar comandos validos."""
    device = await _get_or_404(session, device_pk)
    device.cmd_key = new_cmd_key()
    await session.commit()
    return CmdKeyOut(device_id=device.device_id, cmd_key=device.cmd_key)


@router.get("/{device_pk}/events", response_model=list[EventOut])
async def device_events(
    device_pk: int,
    limit: int = Query(50, ge=1, le=500),
    _: User = Depends(get_current_user),
    session: AsyncSession = Depends(get_session),
):
    await _get_or_404(session, device_pk)
    res = await session.execute(
        select(LockEvent)
        .where(LockEvent.device_pk == device_pk)
        # ts tem resolucao de segundo (server_default now()): varios eventos de
        # uma mesma operacao empatam; o id desempata na ordem real de insercao
        .order_by(LockEvent.ts.desc(), LockEvent.id.desc())
        .limit(limit)
    )
    return list(res.scalars())
