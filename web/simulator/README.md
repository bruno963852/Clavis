# Simulador de trancas FR10 (MQTT)

Instancia **N trancas** virtuais que falam o **mesmo protocolo MQTT** do firmware
real (ver [../../ARCHITECTURE.md](../../ARCHITECTURE.md) — contrato de tópicos):
LWT + `avail`/`state` retained, assina `set`/`cfg/set`, publica `evt`/`cfg/res`.
Serve para desenvolver e testar o back-end e o dashboard sem hardware.

## Configuração (TOML)

Copie `simulator.example.toml` para `simulator.toml` e ajuste. O bloco `[broker]`
é o padrão de todas as trancas; cada `[[locks]]` pode sobrepor com seu próprio
`[locks.broker]` — **endereço, porta e TLS configuráveis por tranca**:

```toml
[broker]
host = "emqx"   # "localhost" fora do docker
port = 1883     # 8883 se tls = true
tls = false

[[locks]]
id = "tranca-fr10-a1b2"
name = "Entrada principal"
state = "LOCKED"
```

> O `id` de cada tranca precisa estar **cadastrado no back-end** (mesmo
> `device_id`), senão a ponte MQTT ignora as mensagens (device desconhecido).

## Rodar

**Via docker-compose (junto da stack):** o serviço está no compose principal com
profile `sim`, apontando para o `emqx` interno:

```bash
cd web
cp simulator/simulator.example.toml simulator/simulator.toml   # ajuste os ids
docker compose --profile sim up simulator
```

**Local (sem Docker), contra um broker acessível:**

```bash
cd web/simulator
pip install -r requirements.txt
python simulator.py --config simulator.toml   # use host="localhost"
```

## Comportamento (igual a uma tranca de verdade)

- Ao conectar: publica `avail=online` e `state` (retained) + um evento `BOOT`
  com `rssi`/`fw`. LWT publica `avail=offline` se cair.
- `set` = `LOCK`/`UNLOCK`: espera `op_delay_s` (simula o sensor), muda o estado,
  publica o novo `state` + um `evt` (`TRANCADA`/`DESTRANCADA`, origem `esp`).
- `cfg/set`: responde em `cfg/res` `{op, status:"ok"}` + `evt` `OPERACAO`.
- `heartbeat_s`: republica `avail` periodicamente para manter o `last_seen`
  fresco no back-end (0 desliga).
