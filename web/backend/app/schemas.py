"""
Schemas Pydantic v2 (contratos da API): entrada/saida dos endpoints.
Separados dos modelos ORM para nao vazar hash de senha nem colunas internas.
"""

from datetime import datetime
from enum import Enum

from pydantic import BaseModel, ConfigDict, Field, model_validator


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


# --- Configuracao da fechadura (cfg/set) --------------------------------

class CfgOp(str, Enum):
    """Operacoes aceitas no canal de configuracao (espelham cfg_handler.c)."""
    user_add = "user-add"
    visit_add = "visit-add"
    admin_set = "admin-set"
    user_del = "user-del"
    visit_del = "visit-del"
    user_del_all = "user-del-all"
    visit_del_all = "visit-del-all"
    travauto = "travauto"
    volume = "volume"
    tempo = "tempo"
    tempo_default = "tempo-default"
    reset = "reset"


#: Operacoes que levam uma senha NOVA (cifrada no envelope, nunca em claro).
CFG_OPS_COM_SENHA = {CfgOp.user_add, CfgOp.visit_add, CfgOp.admin_set}


class CfgCommand(BaseModel):
    """Comando de configuracao. Os campos usados dependem do `op`; o validador
    abaixo exige o que cada um precisa e recusa o resto AQUI, para nada
    malformado chegar ao teclado da fechadura.

    A `senha` tem EXATAMENTE 6 digitos: confirmado na bancada (2026-09-05) que a
    FR10 executa a sequencia inteira com 4 digitos, sem reclamar, mas nao grava
    a senha - e o cadastro nao tem oraculo, entao ninguem perceberia. Validar
    aqui evita mandar a fechadura fazer algo que ela vai descartar em silencio.
    Ela entra no envelope CIFRADA (ver app/signing.py) e nunca e persistida."""

    op: CfgOp
    senha: str | None = Field(None, pattern=r"^\d{6}$", description="exatamente 6 digitos")
    pos: int | None = Field(None, ge=1, le=4)          # user-del / visit-del
    ativar: bool | None = None                          # travauto
    passos: int | None = Field(None, ge=-10, le=10)     # volume
    nome: str | None = Field(None, max_length=32)       # tempo
    ms: int | None = Field(None, ge=1, le=60_000)       # tempo
    default: bool = False                               # tempo (restaurar)

    @model_validator(mode="after")
    def _checar_campos(self) -> "CfgCommand":
        def exigir(cond: bool, msg: str) -> None:
            if not cond:
                raise ValueError(msg)

        if self.op in CFG_OPS_COM_SENHA:
            exigir(self.senha is not None, f"{self.op.value} exige `senha`")
        else:
            exigir(self.senha is None, f"{self.op.value} nao aceita `senha`")

        if self.op in (CfgOp.user_del, CfgOp.visit_del):
            exigir(self.pos is not None, f"{self.op.value} exige `pos` (1 a 4)")
        if self.op is CfgOp.travauto:
            exigir(self.ativar is not None, "travauto exige `ativar`")
        if self.op is CfgOp.volume:
            exigir(self.passos not in (None, 0), "volume exige `passos` diferente de zero")
        if self.op is CfgOp.tempo:
            exigir(bool(self.nome), "tempo exige `nome`")
            exigir(self.default or self.ms is not None, "tempo exige `ms` ou `default`")
        return self

    def args(self) -> dict:
        """Campos em claro que vao no payload (a senha vai a parte, cifrada)."""
        campos = {
            CfgOp.user_del: ("pos",),
            CfgOp.visit_del: ("pos",),
            CfgOp.travauto: ("ativar",),
            CfgOp.volume: ("passos",),
            CfgOp.tempo: ("nome", "ms", "default"),
        }.get(self.op, ())
        out = {}
        for c in campos:
            v = getattr(self, c)
            if v is not None and not (c == "default" and v is False):
                out[c] = v
        # `default` e `ms` sao mutuamente exclusivos: restaurar ignora o valor
        if self.op is CfgOp.tempo and out.get("default"):
            out.pop("ms", None)
        return out


# --- Eventos ------------------------------------------------------------

class EventOut(BaseModel):
    model_config = ConfigDict(from_attributes=True)
    id: int
    tipo: str
    origem: str
    detalhe: str | None = None
    ator: str | None = None
    ts: datetime
