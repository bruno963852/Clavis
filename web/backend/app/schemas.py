"""
Schemas Pydantic v2 (contratos da API): entrada/saida dos endpoints.
Separados dos modelos ORM para nao vazar hash de senha nem colunas internas.
"""

from datetime import datetime
from enum import Enum

from pydantic import BaseModel, ConfigDict, Field


class Role(str, Enum):
    owner = "owner"
    admin = "admin"


# --- Auth ---------------------------------------------------------------

class Token(BaseModel):
    access_token: str
    token_type: str = "bearer"


class UserOut(BaseModel):
    model_config = ConfigDict(from_attributes=True)
    id: int
    username: str
    role: Role
    created_at: datetime
    last_login_at: datetime | None = None


class AdminCreate(BaseModel):
    username: str = Field(min_length=3, max_length=64)
    password: str = Field(min_length=8, max_length=128)
    role: Role = Role.admin


class PasswordChange(BaseModel):
    senha_atual: str
    nova_senha: str = Field(min_length=8, max_length=128)


# --- Devices ------------------------------------------------------------

class Availability(str, Enum):
    online = "online"
    offline = "offline"


class LockState(str, Enum):
    locked = "LOCKED"
    unlocked = "UNLOCKED"


class DeviceCreate(BaseModel):
    device_id: str = Field(min_length=3, max_length=64)
    name: str = Field(min_length=1, max_length=120)


class DeviceUpdate(BaseModel):
    name: str = Field(min_length=1, max_length=120)


class DeviceOut(BaseModel):
    model_config = ConfigDict(from_attributes=True)
    id: int
    device_id: str
    name: str
    availability: Availability
    state: LockState | None = None
    rssi: int | None = None
    firmware: str | None = None
    last_seen_at: datetime | None = None
    created_at: datetime


class DeviceCreated(DeviceOut):
    """Retornado SO na criacao: inclui os segredos em claro UMA unica vez -
    a credencial MQTT e a chave de assinatura de comandos (provisionar no ESP)."""
    mqtt_secret: str
    cmd_key: str


class CmdKeyOut(BaseModel):
    """Retorno do rotate: a nova chave de comando (exibida uma unica vez)."""
    device_id: str
    cmd_key: str


# --- Eventos ------------------------------------------------------------

class EventOut(BaseModel):
    model_config = ConfigDict(from_attributes=True)
    id: int
    tipo: str
    origem: str
    detalhe: str | None = None
    ator: str | None = None
    ts: datetime
