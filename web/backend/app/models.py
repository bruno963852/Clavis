"""
Modelos do banco (SQLAlchemy 2.0).

  - User  : administrador do dashboard. Single-tenant hoje (1 admin), mas com
            papel (role) e tabela desde o dia 1 para evoluir a multi-admin sem
            migracao dolorosa.
  - Device: uma tranca. Campos de cadastro (device_id, nome) + estado de runtime
            (availability/state/rssi/firmware/last_seen) atualizado pela ponte
            MQTT (fase 3) + hash da credencial MQTT do device.
  - LockEvent: auditoria - espelha os eventos do firmware (tranca_evento_t) +
            acoes do dashboard.

Enums ficam como str (colunas de texto) para evitar atrito de migracao; os
valores validos vivem nos schemas Pydantic.
"""

from datetime import datetime, timezone

from sqlalchemy import DateTime, ForeignKey, Integer, String, Text, func
from sqlalchemy.orm import Mapped, mapped_column, relationship

from app.db import Base


def _utcnow() -> datetime:
    return datetime.now(timezone.utc)


class User(Base):
    __tablename__ = "users"

    id: Mapped[int] = mapped_column(Integer, primary_key=True)
    username: Mapped[str] = mapped_column(String(64), unique=True, index=True)
    password_hash: Mapped[str] = mapped_column(String(255))
    # "owner" (proprietario) | "admin"; base para multi-admin/convites futuros
    role: Mapped[str] = mapped_column(String(16), default="admin")
    created_at: Mapped[datetime] = mapped_column(DateTime(timezone=True), default=_utcnow)
    last_login_at: Mapped[datetime | None] = mapped_column(DateTime(timezone=True), nullable=True)


class Device(Base):
    __tablename__ = "devices"

    id: Mapped[int] = mapped_column(Integer, primary_key=True)
    # ID logico anunciado pelo firmware (ex.: "tranca-fr10-a1b2")
    device_id: Mapped[str] = mapped_column(String(64), unique=True, index=True)
    name: Mapped[str] = mapped_column(String(120))
    created_at: Mapped[datetime] = mapped_column(DateTime(timezone=True), default=_utcnow)

    # Credencial MQTT do device (hash; o segredo em claro so e exibido 1x ao criar)
    mqtt_secret_hash: Mapped[str | None] = mapped_column(String(255), nullable=True)

    # Chave simetrica de assinatura de comandos (HMAC anti-replay do `set`,
    # fase 5). Guardada em CLARO porque o backend precisa dela para assinar (HMAC
    # e simetrico) - um vazamento do DB a expoe; mitigar com disco cifrado/secret
    # em producao. A MESMA chave e provisionada no ESP (NVS) para ele verificar.
    # Exibida em claro so 1x (na criacao / no rotate-cmd-key).
    cmd_key: Mapped[str | None] = mapped_column(String(128), nullable=True)

    # Estado de runtime (atualizado pela ponte MQTT; nulo ate o 1o report)
    availability: Mapped[str] = mapped_column(String(16), default="offline")  # online|offline
    state: Mapped[str | None] = mapped_column(String(16), nullable=True)       # LOCKED|UNLOCKED
    rssi: Mapped[int | None] = mapped_column(Integer, nullable=True)
    firmware: Mapped[str | None] = mapped_column(String(32), nullable=True)
    last_seen_at: Mapped[datetime | None] = mapped_column(DateTime(timezone=True), nullable=True)

    events: Mapped[list["LockEvent"]] = relationship(
        back_populates="device", cascade="all, delete-orphan"
    )


class LockEvent(Base):
    __tablename__ = "lock_events"

    id: Mapped[int] = mapped_column(Integer, primary_key=True)
    device_pk: Mapped[int] = mapped_column(
        ForeignKey("devices.id", ondelete="CASCADE"), index=True
    )
    # tipo/origem espelham tranca_evento_t do firmware (TRANCADA, DESTRANCADA,
    # BOTAO, USUARIO_INICIO/FIM, TECLA, SENHA_VISITANTE_USADA, OPERACAO, ...) +
    # acoes do dashboard (COMANDO_ABRIR, COMANDO_TRANCAR, ...)
    tipo: Mapped[str] = mapped_column(String(32), index=True)
    origem: Mapped[str] = mapped_column(String(16), default="desconhecida")  # esp|teclado|botao|dashboard
    detalhe: Mapped[str | None] = mapped_column(Text, nullable=True)
    ator: Mapped[str | None] = mapped_column(String(64), nullable=True)  # username quando origem=dashboard
    ts: Mapped[datetime] = mapped_column(DateTime(timezone=True), server_default=func.now(), index=True)

    device: Mapped["Device"] = relationship(back_populates="events")
