"""
Assinatura anti-replay dos comandos `set` (fase 5).

Um broker/DB comprometido nao pode abrir portas sozinho: o backend assina cada
comando com a chave simetrica da tranca (HMAC-SHA256) embutindo um `nonce` e um
`ts` (timestamp). O ESP, com a MESMA chave (provisionada no NVS), verifica a
assinatura, recusa `ts` fora da janela e recusa `nonce` ja visto (cache curto,
so precisa cobrir a janela) - isso e o anti-replay, feito no firmware.

Envelope publicado em `tranca/{ID}/set` (JSON):
    {"cmd": "UNLOCK", "ts": 1725500000, "nonce": "<hex>", "sig": "<hex>"}

A assinatura cobre `device_id | cmd | ts | nonce`: incluir o device_id AMARRA o
comando aquela tranca (uma assinatura capturada nao vale em outra); a ordem e os
separadores sao fixos para os dois lados calcularem o mesmo MAC.

`verify_command` aqui espelha o que o firmware fara (assinatura + frescor do ts);
o cache de nonce (anti-replay de verdade) mora no firmware. Serve para testar o
round-trip e como referencia da implementacao em C.
"""

import hashlib
import hmac
import json
import secrets
import time

# Janela de frescor do ts (segundos). O ESP recusa comandos fora de +-JANELA;
# precisa cobrir a latencia de rede/broker e o desvio de relogio ESP x backend.
MAX_SKEW_SECONDS = 30


def _canonical(device_id: str, cmd: str, ts: int, nonce: str) -> bytes:
    """Bytes assinados. Ordem/separadores FIXOS (o firmware monta identico)."""
    return f"{device_id}\n{cmd}\n{ts}\n{nonce}".encode()


def sign_command(
    cmd_key: str,
    device_id: str,
    cmd: str,
    *,
    ts: int | None = None,
    nonce: str | None = None,
) -> dict:
    """Monta o envelope assinado para `cmd` (ex.: 'UNLOCK'/'LOCK'). `ts`/`nonce`
    sao injetaveis so para teste; em uso real vem do relogio + aleatorio."""
    ts = int(time.time()) if ts is None else ts
    nonce = secrets.token_hex(16) if nonce is None else nonce
    sig = hmac.new(
        cmd_key.encode(), _canonical(device_id, cmd, ts, nonce), hashlib.sha256
    ).hexdigest()
    return {"cmd": cmd, "ts": ts, "nonce": nonce, "sig": sig}


def verify_command(
    cmd_key: str,
    device_id: str,
    envelope: dict,
    *,
    max_skew_seconds: int = MAX_SKEW_SECONDS,
    now: int | None = None,
) -> bool:
    """Confere assinatura + frescor do ts (o que o firmware fara). NAO checa
    reuso de nonce - isso e o cache do firmware. Retorna False em qualquer
    inconsistencia (campo faltando, tipo errado, ts velho, MAC diferente)."""
    try:
        cmd = str(envelope["cmd"])
        ts = int(envelope["ts"])
        nonce = str(envelope["nonce"])
        sig = str(envelope["sig"])
    except (KeyError, TypeError, ValueError):
        return False

    now = int(time.time()) if now is None else now
    if abs(now - ts) > max_skew_seconds:
        return False

    expected = hmac.new(
        cmd_key.encode(), _canonical(device_id, cmd, ts, nonce), hashlib.sha256
    ).hexdigest()
    return hmac.compare_digest(expected, sig)


def new_cmd_key() -> str:
    """Chave de comando nova (256 bits em hex). Gerada no cadastro/rotate."""
    return secrets.token_hex(32)


# --- Canal de configuracao (cfg/set) ------------------------------------
#
# O cfg reusa o MESMO envelope assinado do `set`. O que muda e o conteudo do
# campo `cmd`: em vez de "UNLOCK", ele carrega o JSON da operacao COMO STRING.
# Assinar uma unica string evita canonicalizacao de JSON - os dois lados
# teriam de serializar identicamente, byte a byte, para o HMAC bater; assim o
# firmware assina exatamente os bytes que recebeu e so depois faz o parse.
#
# Senhas novas (user-add/visit-add/admin-set) NAO vao em claro: seguem num
# campo cifrado com AES-256-GCM cuja chave e DERIVADA da cmd_key. Enquanto o
# broker roda sem TLS (dev), e isso que impede quem esta na rede - e o proprio
# broker - de ler a senha que abre a porta. Com TLS, vira defesa em profundidade.

CFG_INFO = b"clavis-cfg-v1"   # rotulo da derivacao (igual ao CMD_VERIFY_CFG_INFO em C)


def cfg_key(cmd_key: str) -> bytes:
    """Chave de cifra do cfg (32 bytes), derivada da cmd_key. Chave de assinar
    e chave de cifrar nunca sao a mesma."""
    return hmac.new(cmd_key.encode(), CFG_INFO, hashlib.sha256).digest()


def encrypt_secret(
    cmd_key: str, plaintext: str, aad: str, *, iv: bytes | None = None
) -> tuple[str, str]:
    """Cifra um segredo do cfg (a senha nova). Devolve (iv_hex, enc_hex), onde
    enc = criptograma + tag do GCM. `aad` (o nome da operacao) e autenticado mas
    nao cifrado: amarra o criptograma aquele `op`. `iv` so e injetado em teste -
    reusar IV com a mesma chave quebra o GCM."""
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM

    iv = secrets.token_bytes(12) if iv is None else iv
    enc = AESGCM(cfg_key(cmd_key)).encrypt(iv, plaintext.encode(), aad.encode())
    return iv.hex(), enc.hex()


def decrypt_secret(cmd_key: str, iv_hex: str, enc_hex: str, aad: str) -> str:
    """Inverso de encrypt_secret (espelha o cmd_verify_decifrar do firmware).
    Serve aos testes e de referencia; levanta excecao se a tag nao conferir."""
    from cryptography.hazmat.primitives.ciphers.aead import AESGCM

    plain = AESGCM(cfg_key(cmd_key)).decrypt(
        bytes.fromhex(iv_hex), bytes.fromhex(enc_hex), aad.encode()
    )
    return plain.decode()


def sign_cfg(
    cmd_key: str,
    device_id: str,
    op: str,
    args: dict | None = None,
    *,
    senha: str | None = None,
    ts: int | None = None,
    nonce: str | None = None,
    iv: bytes | None = None,
) -> dict:
    """Monta o envelope assinado de uma operacao de configuracao.

    `args` sao os campos em claro (posicao, nome do tempo, valor...); `senha`,
    quando existe, e cifrada e vira os campos `iv`/`enc`. A senha NUNCA aparece
    em claro no envelope. O JSON interno usa separadores compactos e chaves
    ordenadas so por estabilidade de leitura/log - a assinatura cobre a string
    exata que vai no ar, entao a ordem nao precisa casar com o firmware."""
    payload: dict = {"op": op, **(args or {})}
    if senha is not None:
        iv_hex, enc_hex = encrypt_secret(cmd_key, senha, op, iv=iv)
        payload["iv"] = iv_hex
        payload["enc"] = enc_hex
    inner = json.dumps(payload, separators=(",", ":"), sort_keys=True)
    return sign_command(cmd_key, device_id, inner, ts=ts, nonce=nonce)
