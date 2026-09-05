"""
Testes dos comandos assinados (fase 5) de ponta a ponta na API.

Captura o que SERIA publicado no broker (monkeypatch em mqtt.publish_set) e
confere que o payload e um envelope assinado valido com a cmd_key do device -
ligando o /unlock ao app/signing.py. Tambem cobre nonce novo por comando e
rotacao da chave.
"""

import json

from app import mqtt
from app.signing import verify_command


def _novo_device(client, auth, device_id):
    r = client.post("/devices", json={"device_id": device_id, "name": device_id}, headers=auth)
    assert r.status_code == 201, r.text
    b = r.json()
    return b["id"], b["device_id"], b["cmd_key"]


def _captura(monkeypatch):
    """Substitui mqtt.publish_set por um coletor; devolve a lista de payloads."""
    enviados: list[tuple[str, str]] = []

    async def fake_publish(device_id, payload):
        enviados.append((device_id, payload))

    monkeypatch.setattr(mqtt, "publish_set", fake_publish)
    return enviados


def test_unlock_publica_envelope_assinado(client, auth, monkeypatch):
    pk, device_id, cmd_key = _novo_device(client, auth, "tranca-cmd-01")
    enviados = _captura(monkeypatch)

    r = client.post(f"/devices/{pk}/unlock", headers=auth)
    assert r.status_code == 202, r.text

    assert len(enviados) == 1
    did, payload = enviados[0]
    assert did == device_id
    env = json.loads(payload)
    assert env["cmd"] == "UNLOCK"
    assert verify_command(cmd_key, device_id, env) is True
    # a assinatura NAO vale com outra chave nem em outro device
    assert verify_command("f" * 64, device_id, env) is False
    assert verify_command(cmd_key, "outra", env) is False


def test_lock_tambem_assina(client, auth, monkeypatch):
    pk, device_id, cmd_key = _novo_device(client, auth, "tranca-cmd-02")
    enviados = _captura(monkeypatch)
    r = client.post(f"/devices/{pk}/lock", headers=auth)
    assert r.status_code == 202
    env = json.loads(enviados[0][1])
    assert env["cmd"] == "LOCK"
    assert verify_command(cmd_key, device_id, env) is True


def test_nonce_novo_por_comando(client, auth, monkeypatch):
    pk, _, _ = _novo_device(client, auth, "tranca-cmd-03")
    enviados = _captura(monkeypatch)
    client.post(f"/devices/{pk}/unlock", headers=auth)
    client.post(f"/devices/{pk}/unlock", headers=auth)
    nonces = [json.loads(p)["nonce"] for _, p in enviados]
    assert len(nonces) == 2 and nonces[0] != nonces[1]


def test_rotate_troca_a_chave(client, auth, monkeypatch):
    pk, device_id, cmd_key_antiga = _novo_device(client, auth, "tranca-cmd-04")
    r = client.post(f"/devices/{pk}/rotate-cmd-key", headers=auth)
    assert r.status_code == 200, r.text
    cmd_key_nova = r.json()["cmd_key"]
    assert cmd_key_nova != cmd_key_antiga

    enviados = _captura(monkeypatch)
    client.post(f"/devices/{pk}/unlock", headers=auth)
    env = json.loads(enviados[0][1])
    # agora assina com a chave NOVA; a antiga nao valida mais
    assert verify_command(cmd_key_nova, device_id, env) is True
    assert verify_command(cmd_key_antiga, device_id, env) is False
