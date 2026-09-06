"""
Canal de configuracao (cfg/set): cifra da senha, envelope assinado, validacao
dos campos por operacao e o que a auditoria pode registrar.

O ponto sensivel destes testes: uma senha de usuario ABRE A PORTA. Ela nao pode
aparecer em claro no que vai para o broker, nem no banco de auditoria.
"""

import json

import pytest

from app.schemas import CfgCommand, CfgOp
from app.signing import (
    cfg_key,
    decrypt_secret,
    encrypt_secret,
    new_cmd_key,
    sign_cfg,
    verify_command,
)

DEV = "tranca-fr10-teste"
KEY = "chave-de-teste-para-cfg"


# --- Cifra ---------------------------------------------------------------

def test_chave_do_cfg_e_derivada_e_diferente_da_cmd_key():
    """A chave que cifra nunca e a mesma que assina."""
    k = cfg_key(KEY)
    assert len(k) == 32
    assert k != KEY.encode()
    assert cfg_key(KEY) == k          # deterministica
    assert cfg_key(KEY + "x") != k    # ligada a cmd_key


def test_cifra_e_decifra_ida_e_volta():
    iv, enc = encrypt_secret(KEY, "482197", "user-add")
    assert decrypt_secret(KEY, iv, enc, "user-add") == "482197"


def test_cifra_nao_repete_iv():
    """IV reusado com a mesma chave quebra o GCM."""
    ivs = {encrypt_secret(KEY, "482197", "user-add")[0] for _ in range(20)}
    assert len(ivs) == 20


def test_decifra_recusa_aad_de_outra_operacao():
    """O criptograma de um user-add nao pode ser movido para um admin-set."""
    iv, enc = encrypt_secret(KEY, "482197", "user-add")
    with pytest.raises(Exception):
        decrypt_secret(KEY, iv, enc, "admin-set")


def test_decifra_recusa_chave_errada():
    iv, enc = encrypt_secret(KEY, "482197", "user-add")
    with pytest.raises(Exception):
        decrypt_secret(new_cmd_key(), iv, enc, "user-add")


def test_decifra_recusa_criptograma_adulterado():
    iv, enc = encrypt_secret(KEY, "482197", "user-add")
    b = bytearray.fromhex(enc)
    b[0] ^= 1
    with pytest.raises(Exception):
        decrypt_secret(KEY, iv, b.hex(), "user-add")


# --- Envelope ------------------------------------------------------------

def test_envelope_do_cfg_e_assinado_e_verificavel():
    env = sign_cfg(KEY, DEV, "user-del", {"pos": 2})
    assert verify_command(KEY, DEV, env)
    assert json.loads(env["cmd"]) == {"op": "user-del", "pos": 2}


def test_envelope_nao_vale_para_outro_device():
    env = sign_cfg(KEY, DEV, "user-del", {"pos": 2})
    assert not verify_command(KEY, "outra-tranca", env)


def test_senha_nao_aparece_em_claro_no_envelope():
    """A garantia central: o que vai ao broker nao contem a senha."""
    env = sign_cfg(KEY, DEV, "user-add", senha="482197")
    bruto = json.dumps(env)
    assert "482197" not in bruto
    payload = json.loads(env["cmd"])
    assert "senha" not in payload
    assert decrypt_secret(KEY, payload["iv"], payload["enc"], "user-add") == "482197"


def test_adulterar_o_payload_invalida_a_assinatura():
    env = sign_cfg(KEY, DEV, "user-del", {"pos": 2})
    env["cmd"] = env["cmd"].replace('"pos":2', '"pos":3')
    assert not verify_command(KEY, DEV, env)


# --- Validacao dos campos por operacao ----------------------------------

def test_operacao_com_senha_exige_senha():
    with pytest.raises(ValueError):
        CfgCommand(op=CfgOp.user_add)


def test_operacao_sem_senha_recusa_senha():
    """Nao aceita senha onde ela nao tem uso (evita mandar segredo a toa)."""
    with pytest.raises(ValueError):
        CfgCommand(op=CfgOp.reset, senha="123456")


@pytest.mark.parametrize("senha", ["12345", "1234567", "1234", "12a456", "", "12 456"])
def test_senha_precisa_ser_digitos_da_fr10(senha):
    with pytest.raises(ValueError):
        CfgCommand(op=CfgOp.user_add, senha=senha)


@pytest.mark.parametrize("pos", [0, 5, -1])
def test_posicao_fora_de_1_a_4_e_recusada(pos):
    with pytest.raises(ValueError):
        CfgCommand(op=CfgOp.user_del, pos=pos)


def test_exclusao_exige_posicao():
    with pytest.raises(ValueError):
        CfgCommand(op=CfgOp.user_del)


def test_travauto_exige_ativar():
    with pytest.raises(ValueError):
        CfgCommand(op=CfgOp.travauto)


def test_volume_recusa_zero_passos():
    with pytest.raises(ValueError):
        CfgCommand(op=CfgOp.volume, passos=0)


def test_tempo_exige_nome_e_valor():
    with pytest.raises(ValueError):
        CfgCommand(op=CfgOp.tempo, nome="hold_cfg_5s")
    with pytest.raises(ValueError):
        CfgCommand(op=CfgOp.tempo, ms=5000)


def test_tempo_com_default_dispensa_ms():
    c = CfgCommand(op=CfgOp.tempo, nome="hold_cfg_5s", default=True)
    assert c.args() == {"nome": "hold_cfg_5s", "default": True}


def test_args_carrega_so_o_que_a_operacao_usa():
    assert CfgCommand(op=CfgOp.user_del, pos=3).args() == {"pos": 3}
    assert CfgCommand(op=CfgOp.travauto, ativar=True).args() == {"ativar": True}
    assert CfgCommand(op=CfgOp.volume, passos=-2).args() == {"passos": -2}
    assert CfgCommand(op=CfgOp.reset).args() == {}
    # a senha nunca entra nos args em claro
    assert CfgCommand(op=CfgOp.user_add, senha="482197").args() == {}
