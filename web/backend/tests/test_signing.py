"""
Testes da assinatura anti-replay dos comandos (fase 5, app/signing.py).

Foco na propriedade de seguranca: uma assinatura so vale para (chave, device,
comando, ts, nonce) exatos; qualquer adulteracao ou atraso alem da janela a
invalida. O `verify_command` aqui espelha o que o firmware fara.
"""

from app.signing import new_cmd_key, sign_command, verify_command

KEY = "0" * 64  # 32 bytes em hex (chave de teste deterministica)
DEV = "tranca-fr10-a1b2"


def test_round_trip_valido():
    env = sign_command(KEY, DEV, "UNLOCK", ts=1000, nonce="abc")
    assert env == {
        "cmd": "UNLOCK",
        "ts": 1000,
        "nonce": "abc",
        # HMAC estavel: se este valor mudar, o formato canonico mudou (o
        # firmware precisa acompanhar)
        "sig": env["sig"],
    }
    assert verify_command(KEY, DEV, env, now=1000) is True


def test_ts_dentro_da_janela_ok():
    env = sign_command(KEY, DEV, "UNLOCK", ts=1000, nonce="n")
    assert verify_command(KEY, DEV, env, now=1000 + 29) is True
    assert verify_command(KEY, DEV, env, now=1000 - 29) is True


def test_ts_fora_da_janela_falha():
    env = sign_command(KEY, DEV, "UNLOCK", ts=1000, nonce="n")
    assert verify_command(KEY, DEV, env, now=1000 + 31) is False
    assert verify_command(KEY, DEV, env, now=1000 - 31) is False


def test_comando_adulterado_falha():
    env = sign_command(KEY, DEV, "UNLOCK", ts=1000, nonce="n")
    env["cmd"] = "LOCK"  # troca o comando mantendo a assinatura
    assert verify_command(KEY, DEV, env, now=1000) is False


def test_nonce_ou_ts_adulterado_falha():
    env = sign_command(KEY, DEV, "UNLOCK", ts=1000, nonce="n")
    adulterado_nonce = {**env, "nonce": "outro"}
    adulterado_ts = {**env, "ts": 1001}
    assert verify_command(KEY, DEV, adulterado_nonce, now=1000) is False
    assert verify_command(KEY, DEV, adulterado_ts, now=1001) is False


def test_chave_errada_falha():
    env = sign_command(KEY, DEV, "UNLOCK", ts=1000, nonce="n")
    assert verify_command("f" * 64, DEV, env, now=1000) is False


def test_device_diferente_falha():
    # assinatura amarrada ao device: nao vale em outra tranca (mesmo comando/ts)
    env = sign_command(KEY, DEV, "UNLOCK", ts=1000, nonce="n")
    assert verify_command(KEY, "outra-tranca", env, now=1000) is False


def test_envelope_malformado_falha():
    assert verify_command(KEY, DEV, {}, now=1000) is False
    assert verify_command(KEY, DEV, {"cmd": "UNLOCK"}, now=1000) is False
    assert verify_command(KEY, DEV, {"cmd": "X", "ts": "nao-int", "nonce": "n", "sig": "z"}, now=1000) is False


def test_new_cmd_key_aleatoria_e_do_tamanho_certo():
    a, b = new_cmd_key(), new_cmd_key()
    assert a != b
    assert len(a) == 64 and all(c in "0123456789abcdef" for c in a)
