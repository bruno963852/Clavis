"""
Testes dos comandos assinados (fase 5) de ponta a ponta na API.

Captura o que SERIA publicado no broker (monkeypatch em mqtt.publish_set) e
confere que o payload e um envelope assinado valido com a cmd_key do device -
ligando o /unlock ao app/signing.py. Tambem cobre nonce novo por comando e
rotacao da chave.
"""

import json

from app import mqtt
from app.signing import decrypt_secret, verify_command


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


def _captura_cfg(monkeypatch):
    """Coletor para o cfg/set (publish_cfg_raw)."""
    enviados: list[tuple[str, str]] = []

    async def fake_publish(device_id, payload):
        enviados.append((device_id, payload))

    monkeypatch.setattr(mqtt, "publish_cfg_raw", fake_publish)
    return enviados


def test_cfg_publica_envelope_assinado_com_senha_cifrada(client, auth, monkeypatch):
    """A senha de usuario abre a porta: nao pode sair em claro nem ser gravada."""
    pk, device_id, cmd_key = _novo_device(client, auth, "tranca-cfg-01")
    enviados = _captura_cfg(monkeypatch)

    r = client.post(f"/devices/{pk}/cfg", json={"op": "user-add", "senha": "482197"}, headers=auth)
    assert r.status_code == 202, r.text

    did, payload = enviados[0]
    assert did == device_id
    assert "482197" not in payload            # nada de senha em claro no broker
    env = json.loads(payload)
    assert verify_command(cmd_key, device_id, env) is True
    interno = json.loads(env["cmd"])
    assert interno["op"] == "user-add"
    assert decrypt_secret(cmd_key, interno["iv"], interno["enc"], "user-add") == "482197"

    # auditoria registra a operacao, nunca a senha
    ev = client.get(f"/devices/{pk}/events", headers=auth).json()
    assert any(e["tipo"] == "COMANDO_CFG" for e in ev)
    assert all("482197" not in (e["detalhe"] or "") for e in ev)


def test_cfg_sem_senha_nao_carrega_campo_cifrado(client, auth, monkeypatch):
    pk, device_id, cmd_key = _novo_device(client, auth, "tranca-cfg-02")
    enviados = _captura_cfg(monkeypatch)
    r = client.post(f"/devices/{pk}/cfg", json={"op": "user-del", "pos": 3}, headers=auth)
    assert r.status_code == 202, r.text
    interno = json.loads(json.loads(enviados[0][1])["cmd"])
    assert interno == {"op": "user-del", "pos": 3}


def test_cfg_recusa_corpo_invalido(client, auth, monkeypatch):
    pk, _, _ = _novo_device(client, auth, "tranca-cfg-03")
    enviados = _captura_cfg(monkeypatch)
    for corpo in (
        {"op": "user-add"},                      # senha faltando
        {"op": "user-add", "senha": "12a4"},     # senha nao numerica
        {"op": "user-del", "pos": 9},            # posicao fora de 1..4
        {"op": "inexistente"},                   # operacao desconhecida
    ):
        r = client.post(f"/devices/{pk}/cfg", json=corpo, headers=auth)
        assert r.status_code == 422, (corpo, r.status_code)
    assert enviados == []   # nada malformado chega ao broker


def test_cfg_sem_cmd_key_e_recusado(client, auth, monkeypatch):
    """Fail-closed: sem chave nao da para assinar, entao nao envia."""
    from app.db import SessionLocal
    from app.models import Device

    pk, _, _ = _novo_device(client, auth, "tranca-cfg-04")
    enviados = _captura_cfg(monkeypatch)

    import anyio

    async def zerar():
        async with SessionLocal() as s:
            dev = await s.get(Device, pk)
            dev.cmd_key = None
            await s.commit()

    anyio.run(zerar)
    r = client.post(f"/devices/{pk}/cfg", json={"op": "reset"}, headers=auth)
    assert r.status_code == 409
    assert enviados == []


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
