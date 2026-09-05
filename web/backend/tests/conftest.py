"""
Fixtures compartilhadas dos testes.

CENTRAL: o ambiente e montado AQUI, antes de qualquer import do app, porque
`get_settings()` e cacheada (@lru_cache) e a engine do banco e criada no import -
se cada arquivo de teste setasse o seu env, o primeiro import venceria e
contaminaria os demais. O conftest e importado pelo pytest antes dos modulos de
teste, entao este bloco roda primeiro.

DB SQLite temporario, admin conhecido, conta de servico e token do hook fixos.
`client`/`auth` sao de sessao (um app, um DB para todos os testes; cada teste usa
device_ids proprios para nao colidir).
"""

import os
import tempfile

import pytest

_DB_FD, _DB_PATH = tempfile.mkstemp(suffix=".db", prefix="clavis-test-")
os.close(_DB_FD)
os.environ.update(
    {
        "DATABASE_URL": f"sqlite+aiosqlite:///{_DB_PATH}",
        "ADMIN_USERNAME": "admin",
        "ADMIN_PASSWORD": "admin123",
        "MQTT_USERNAME": "backend-svc",
        "MQTT_PASSWORD": "svc-super-secret",
        "MQTT_HOOK_TOKEN": "token-do-hook-123",
        "JWT_SECRET": "test-secret",
    }
)

# valores publicos para os testes referenciarem (batem com o env acima)
HOOK_TOKEN = "token-do-hook-123"
SERVICE_USER = "backend-svc"
SERVICE_PASS = "svc-super-secret"

from fastapi.testclient import TestClient  # noqa: E402

from app.main import app  # noqa: E402


@pytest.fixture(scope="session")
def client():
    with TestClient(app) as c:
        yield c
    try:
        os.unlink(_DB_PATH)
    except OSError:
        pass


@pytest.fixture(scope="session")
def auth(client):
    """Header Authorization do admin semeado."""
    r = client.post("/auth/login", data={"username": "admin", "password": "admin123"})
    assert r.status_code == 200, r.text
    return {"Authorization": f"Bearer {r.json()['access_token']}"}
