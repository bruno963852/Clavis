"""
Testes da migracao leve de dev (app/db.py::_add_missing_columns).

Simula um DB de dev ANTIGO - tabela `devices` de antes da fase 5, sem `cmd_key`,
ja com uma linha - e confere que a coluna faltante e adicionada preservando os
dados e que rodar de novo e inofensivo. Usa uma engine SQLite sincrona propria
(nao a do app), pois a funcao recebe a conexao.
"""

from sqlalchemy import create_engine, inspect, text

from app import models  # noqa: F401 - registra os modelos no metadata
from app.db import _add_missing_columns

_DEVICES_ANTIGO = """
CREATE TABLE devices (
  id INTEGER PRIMARY KEY,
  device_id VARCHAR(64), name VARCHAR(120), created_at DATETIME,
  mqtt_secret_hash VARCHAR(255),
  availability VARCHAR(16), state VARCHAR(16), rssi INTEGER,
  firmware VARCHAR(32), last_seen_at DATETIME
)
"""


def _colunas(conn, tabela):
    return {c["name"] for c in inspect(conn).get_columns(tabela)}


def test_adiciona_coluna_faltante_preservando_linhas(tmp_path):
    eng = create_engine(f"sqlite:///{tmp_path / 'antigo.db'}")
    with eng.begin() as conn:
        conn.execute(text(_DEVICES_ANTIGO))
        conn.execute(text("INSERT INTO devices (id, device_id, name) VALUES (1, 'd1', 'Porta')"))

    with eng.begin() as conn:
        assert "cmd_key" not in _colunas(conn, "devices")
        _add_missing_columns(conn)
        assert "cmd_key" in _colunas(conn, "devices")
        # a linha antiga continua la, com a coluna nova em NULL
        assert conn.execute(text("SELECT device_id, cmd_key FROM devices")).one() == ("d1", None)


def test_idempotente_e_ignora_tabelas_inexistentes(tmp_path):
    eng = create_engine(f"sqlite:///{tmp_path / 'antigo2.db'}")
    with eng.begin() as conn:
        conn.execute(text(_DEVICES_ANTIGO))  # so devices existe; users/lock_events nao
    with eng.begin() as conn:
        _add_missing_columns(conn)
        _add_missing_columns(conn)  # 2a vez: nada a fazer, nao pode falhar
        assert "cmd_key" in _colunas(conn, "devices")
        # tabelas que nao existiam NAO sao criadas aqui (isso e papel do create_all)
        assert not inspect(conn).has_table("users")
