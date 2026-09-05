"""
Hooks HTTP do EMQX para autenticar e autorizar os DEVICES (trancas) - fase 4.

O EMQX 5 chama estes endpoints (pela rede interna do compose) a cada conexao e
a cada publish/subscribe de um cliente MQTT:

  POST /internal/mqtt/auth  - authn: username=device_id, password=segredo MQTT
                              (conferido contra Device.mqtt_secret_hash).
  POST /internal/mqtt/acl   - authz: um device so acessa `tranca/{device_id}/#`.

A conta de servico do backend (a ponte, settings.mqtt_username) e tratada como
SUPERUSER: autentica pela senha do .env e ignora a ACL (precisa assinar
`tranca/+/...` e publicar em `set`/`cfg/set`).

Contrato de resposta do EMQX 5 (HTTP authn/authz): HTTP 200 + JSON
`{"result": "allow" | "deny" | "ignore"}` (authn aceita `is_superuser`).

Protecao: estes endpoints concedem acesso ao broker, entao exigem o token
compartilhado `MQTT_HOOK_TOKEN` no header `X-Hook-Token`. FAIL-CLOSED: se o token
do servidor nao estiver configurado, ou nao casar, respondem 403 (o EMQX trata
como negacao). Nunca expor publicamente - idealmente so na rede interna.
"""

import secrets

from fastapi import APIRouter, Depends, Header, HTTPException, status
from pydantic import BaseModel
from sqlalchemy import select
from sqlalchemy.ext.asyncio import AsyncSession

from app.config import get_settings
from app.db import get_session
from app.models import Device
from app.security import verify_password

router = APIRouter(prefix="/internal/mqtt", tags=["mqtt-hook"], include_in_schema=False)
settings = get_settings()


def _require_hook_token(x_hook_token: str = Header(default="")) -> None:
    """Fail-closed: exige o token compartilhado do EMQX. 403 se o servidor nao
    tem token configurado (evita broker aberto por esquecimento) ou se o header
    nao casar. compare_digest para nao vazar por timing."""
    expected = settings.mqtt_hook_token
    if not expected or not secrets.compare_digest(x_hook_token, expected):
        raise HTTPException(
            status_code=status.HTTP_403_FORBIDDEN, detail="hook token invalido"
        )


def _allow_auth(is_superuser: bool = False) -> dict:
    """Resposta de AUTHN (inclui is_superuser: superuser ignora a ACL)."""
    return {"result": "allow", "is_superuser": is_superuser}


def _allow() -> dict:
    """Resposta de AUTHZ/ACL (sem is_superuser, que so vale na authn)."""
    return {"result": "allow"}


def _deny() -> dict:
    return {"result": "deny"}


def _is_service_account(username: str) -> bool:
    """A conta de servico do backend (a ponte). So vale se estiver configurada
    (senha nao vazia), para nao 'liberar' por comparacao com strings vazias."""
    return bool(settings.mqtt_username) and username == settings.mqtt_username


# --- Authentication -----------------------------------------------------

class AuthIn(BaseModel):
    # tudo opcional: uma requisicao malformada NEGA (nao 422, que o EMQX trataria
    # como erro de forma menos previsivel)
    username: str | None = None
    password: str | None = None
    clientid: str | None = None


@router.post("/auth")
async def mqtt_auth(
    body: AuthIn,
    _: None = Depends(_require_hook_token),
    session: AsyncSession = Depends(get_session),
) -> dict:
    """Autentica um cliente MQTT. Conta de servico -> superuser; device ->
    confere o segredo contra o hash cadastrado. Qualquer falta -> deny."""
    if not body.username or not body.password:
        return _deny()

    if _is_service_account(body.username):
        if settings.mqtt_password and secrets.compare_digest(
            body.password, settings.mqtt_password
        ):
            return _allow_auth(is_superuser=True)
        return _deny()

    dev = (
        await session.execute(select(Device).where(Device.device_id == body.username))
    ).scalar_one_or_none()
    if dev is None or not dev.mqtt_secret_hash:
        return _deny()
    if verify_password(body.password, dev.mqtt_secret_hash):
        return _allow_auth()
    return _deny()


# --- Authorization (ACL) ------------------------------------------------

class AclIn(BaseModel):
    username: str | None = None
    topic: str | None = None
    action: str | None = None  # publish | subscribe


@router.post("/acl")
async def mqtt_acl(
    body: AclIn,
    _: None = Depends(_require_hook_token),
) -> dict:
    """Autoriza um publish/subscribe. Conta de servico -> allow (tudo); device ->
    so o proprio subtree `tranca/{device_id}/`. Nao toca o DB: o username ja veio
    autenticado pelo /auth."""
    if not body.username or not body.topic:
        return _deny()

    if _is_service_account(body.username):
        return _allow()

    prefix = f"{settings.mqtt_base_topic}/{body.username}/"
    return _allow() if body.topic.startswith(prefix) else _deny()
