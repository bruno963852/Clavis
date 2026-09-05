"""
Engine e sessao SQLAlchemy 2.0 async.

Uma engine por processo; sessao por request via dependencia get_session().
Base declarativa compartilhada pelos modelos. create_all() no boot para dev;
em producao usar Alembic (migracoes versionadas) - TODO.
"""

import logging
from collections.abc import AsyncGenerator

from sqlalchemy import inspect, text
from sqlalchemy.ext.asyncio import (
    AsyncSession,
    async_sessionmaker,
    create_async_engine,
)
from sqlalchemy.orm import DeclarativeBase

from app.config import get_settings

log = logging.getLogger("clavis.db")


class Base(DeclarativeBase):
    pass


_settings = get_settings()
engine = create_async_engine(_settings.database_url, echo=False, future=True)
SessionLocal = async_sessionmaker(engine, expire_on_commit=False)


async def get_session() -> AsyncGenerator[AsyncSession, None]:
    async with SessionLocal() as session:
        yield session


def _add_missing_columns(sync_conn) -> None:
    """Migracao LEVE de dev: `create_all` so cria tabelas novas, nunca adiciona
    coluna a tabela existente - entao um modelo que ganhou coluna (ex.: cmd_key na
    fase 5) quebrava um DB de dev antigo. Aqui, para cada tabela ja existente,
    adiciona via ALTER as colunas mapeadas que faltam. Cobre so colunas NULLABLE
    sem server_default (as unicas seguras de acrescentar a linhas existentes);
    qualquer outra e logada e exige migracao real (Alembic, em producao)."""
    insp = inspect(sync_conn)
    for table in Base.metadata.sorted_tables:
        if not insp.has_table(table.name):
            continue  # tabela nova: create_all ja cuidou
        existing = {c["name"] for c in insp.get_columns(table.name)}
        for col in table.columns:
            if col.name in existing:
                continue
            if not col.nullable or col.server_default is not None:
                log.warning(
                    "coluna %s.%s falta no DB e nao e nullable/sem default: "
                    "precisa de migracao (Alembic)", table.name, col.name,
                )
                continue
            coltype = col.type.compile(dialect=sync_conn.dialect)
            sync_conn.execute(
                text(f'ALTER TABLE "{table.name}" ADD COLUMN "{col.name}" {coltype}')
            )
            log.info("dev-migrate: coluna %s.%s adicionada (%s)", table.name, col.name, coltype)


async def init_models() -> None:
    """Cria as tabelas que ainda nao existem e acrescenta colunas novas a tabelas
    existentes (dev bootstrap). Em producao usar Alembic (migracoes versionadas)."""
    from app import models  # noqa: F401 - registra os modelos no metadata

    async with engine.begin() as conn:
        await conn.run_sync(Base.metadata.create_all)
        await conn.run_sync(_add_missing_columns)
