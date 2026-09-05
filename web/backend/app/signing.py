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
