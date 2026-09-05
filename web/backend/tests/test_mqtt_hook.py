"""
Testes dos hooks de auth/ACL do EMQX (fase 4), via TestClient.

Cobre: token do hook (fail-closed), autenticacao de device (segredo certo/errado),
conta de servico como superuser, e ACL (device so no proprio subtree). Ambiente e
fixtures (client/auth) vem do conftest.py.
"""

import pytest

# devem casar com o env montado no conftest.py
HOOK_TOKEN = "token-do-hook-123"
SERVICE_USER = "backend-svc"
SERVICE_PASS = "svc-super-secret"

HOOK = {"X-Hook-Token": HOOK_TOKEN}


@pytest.fixture(scope="module")
def device(client, auth):
    """Cadastra uma tranca e devolve (device_id, mqtt_secret)."""
    r = client.post(
        "/devices",
        json={"device_id": "tranca-teste-01", "name": "Porta Teste"},
        headers=auth,
    )
    assert r.status_code == 201, r.text
    body = r.json()
    return body["device_id"], body["mqtt_secret"]


# --- token do hook (fail-closed) ----------------------------------------

def test_auth_sem_token_do_hook_e_403(client, device):
    device_id, secret = device
    r = client.post(
        "/internal/mqtt/auth", json={"username": device_id, "password": secret}
    )
    assert r.status_code == 403


def test_auth_token_errado_e_403(client, device):
    device_id, secret = device
    r = client.post(
        "/internal/mqtt/auth",
        json={"username": device_id, "password": secret},
        headers={"X-Hook-Token": "errado"},
    )
    assert r.status_code == 403


# --- autenticacao de device ---------------------------------------------

def test_device_com_segredo_certo_allow(client, device):
    device_id, secret = device
    r = client.post(
        "/internal/mqtt/auth",
        json={"username": device_id, "password": secret},
        headers=HOOK,
    )
    assert r.status_code == 200
    assert r.json() == {"result": "allow", "is_superuser": False}


def test_device_com_segredo_errado_deny(client, device):
    device_id, _ = device
    r = client.post(
        "/internal/mqtt/auth",
        json={"username": device_id, "password": "senha-errada"},
        headers=HOOK,
    )
    assert r.json() == {"result": "deny"}


def test_device_inexistente_deny(client):
    r = client.post(
        "/internal/mqtt/auth",
        json={"username": "nao-existe", "password": "x"},
        headers=HOOK,
    )
    assert r.json() == {"result": "deny"}


def test_campos_faltando_deny(client):
    r = client.post("/internal/mqtt/auth", json={"username": "x"}, headers=HOOK)
    assert r.json() == {"result": "deny"}


# --- conta de servico (superuser) ---------------------------------------

def test_conta_de_servico_superuser(client):
    r = client.post(
        "/internal/mqtt/auth",
        json={"username": SERVICE_USER, "password": SERVICE_PASS},
        headers=HOOK,
    )
    assert r.json() == {"result": "allow", "is_superuser": True}


def test_conta_de_servico_senha_errada_deny(client):
    r = client.post(
        "/internal/mqtt/auth",
        json={"username": SERVICE_USER, "password": "errada"},
        headers=HOOK,
    )
    assert r.json() == {"result": "deny"}


# --- ACL ----------------------------------------------------------------

def test_acl_device_no_proprio_subtree_allow(client, device):
    device_id, _ = device
    for topic in (
        f"tranca/{device_id}/state",
        f"tranca/{device_id}/evt",
        f"tranca/{device_id}/set",
    ):
        r = client.post(
            "/internal/mqtt/acl",
            json={"username": device_id, "topic": topic, "action": "publish"},
            headers=HOOK,
        )
        assert r.json() == {"result": "allow"}, topic


def test_acl_device_em_outro_subtree_deny(client, device):
    device_id, _ = device
    r = client.post(
        "/internal/mqtt/acl",
        json={"username": device_id, "topic": "tranca/outra/set", "action": "subscribe"},
        headers=HOOK,
    )
    assert r.json() == {"result": "deny"}


def test_acl_device_no_root_deny(client, device):
    device_id, _ = device
    # 'tranca/{id}' sem barra final NAO e o subtree 'tranca/{id}/'
    r = client.post(
        "/internal/mqtt/acl",
        json={"username": device_id, "topic": f"tranca/{device_id}", "action": "publish"},
        headers=HOOK,
    )
    assert r.json() == {"result": "deny"}


def test_acl_servico_allow_tudo(client):
    r = client.post(
        "/internal/mqtt/acl",
        json={"username": SERVICE_USER, "topic": "tranca/qualquer/set", "action": "subscribe"},
        headers=HOOK,
    )
    assert r.json() == {"result": "allow"}
