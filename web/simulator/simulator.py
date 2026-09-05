"""
Simulador de trancas FR10 sobre MQTT.

Instancia N trancas (config TOML) que falam o MESMO protocolo do firmware real
(ver ../../ARCHITECTURE.md - "Contrato firmware <-> back-end"):

  tranca/{id}/avail    (retained, LWT)  online | offline
  tranca/{id}/state    (retained)       LOCKED | UNLOCKED
  tranca/{id}/set      (assina)         LOCK | UNLOCK
  tranca/{id}/evt      (publica, JSON)  eventos de auditoria
  tranca/{id}/cfg/set  (assina, JSON)   comando de configuracao
  tranca/{id}/cfg/res  (publica, JSON)  resultado do cfg

Cada tranca e uma task asyncio com seu proprio cliente MQTT, e pode ter broker
proprio (host/porta/TLS/credenciais) ou herdar o [broker] global. Ao receber um
comando, simula a operacao (pequeno atraso, como o assentamento do sensor),
atualiza o estado e publica state + evt - igual a uma tranca de verdade.
"""

import argparse
import asyncio
import json
import logging
import os
import random
import ssl
import tomllib
from dataclasses import dataclass, field

import aiomqtt

logging.basicConfig(
    level=logging.INFO, format="%(asctime)s [%(name)s] %(message)s", datefmt="%H:%M:%S"
)
log = logging.getLogger("sim")


# ----------------------------------------------------------------------------
# Configuracao
# ----------------------------------------------------------------------------

@dataclass
class BrokerCfg:
    host: str = "localhost"
    port: int = 1883
    tls: bool = False
    tls_insecure: bool = False       # aceitar cert self-signed (so em dev)
    ca_cert: str | None = None       # caminho de uma CA propria (opcional)
    username: str = ""
    password: str = ""
    base_topic: str = "tranca"

    @classmethod
    def from_dict(cls, d: dict, base: "BrokerCfg | None" = None) -> "BrokerCfg":
        b = base or cls()
        return cls(
            host=d.get("host", b.host),
            port=int(d.get("port", b.port)),
            tls=bool(d.get("tls", b.tls)),
            tls_insecure=bool(d.get("tls_insecure", b.tls_insecure)),
            ca_cert=d.get("ca_cert", b.ca_cert),
            username=d.get("username", b.username),
            password=d.get("password", b.password),
            base_topic=d.get("base_topic", b.base_topic),
        )


@dataclass
class LockCfg:
    id: str
    name: str = ""
    state: str = "LOCKED"            # estado inicial
    rssi: int = -55
    firmware: str = "sim-1.0"
    op_delay_s: float = 1.2          # atraso da operacao (simula o sensor)
    heartbeat_s: int = 30            # republica avail p/ manter last_seen fresco (0=off)
    broker: BrokerCfg = field(default_factory=BrokerCfg)


def load_config(path: str) -> list[LockCfg]:
    with open(path, "rb") as f:
        data = tomllib.load(f)

    global_broker = BrokerCfg.from_dict(data.get("broker", {}))
    defaults = data.get("defaults", {})

    locks: list[LockCfg] = []
    for item in data.get("locks", []):
        if "id" not in item:
            raise ValueError("cada [[locks]] precisa de um 'id'")
        broker = BrokerCfg.from_dict(item.get("broker", {}), base=global_broker)
        locks.append(
            LockCfg(
                id=item["id"],
                name=item.get("name", item["id"]),
                state=item.get("state", defaults.get("state", "LOCKED")),
                rssi=int(item.get("rssi", defaults.get("rssi", -55))),
                firmware=item.get("firmware", defaults.get("firmware", "sim-1.0")),
                op_delay_s=float(item.get("op_delay_s", defaults.get("op_delay_s", 1.2))),
                heartbeat_s=int(item.get("heartbeat_s", defaults.get("heartbeat_s", 30))),
                broker=broker,
            )
        )
    if not locks:
        raise ValueError("nenhuma tranca definida (adicione [[locks]] no TOML)")
    return locks


# ----------------------------------------------------------------------------
# Uma tranca simulada
# ----------------------------------------------------------------------------

class SimLock:
    def __init__(self, cfg: LockCfg) -> None:
        self.cfg = cfg
        self.state = cfg.state if cfg.state in ("LOCKED", "UNLOCKED") else "LOCKED"
        self.log = logging.getLogger(f"sim.{cfg.id}")

    def _t(self, sub: str) -> str:
        return f"{self.cfg.broker.base_topic}/{self.cfg.id}/{sub}"

    def _tls_params(self):
        b = self.cfg.broker
        if not b.tls:
            return None
        return aiomqtt.TLSParameters(
            ca_certs=b.ca_cert or None,
            cert_reqs=ssl.CERT_NONE if b.tls_insecure else ssl.CERT_REQUIRED,
        )

    async def _publish_evt(self, client, tipo: str, origem: str, detalhe: str | None = None,
                           incluir_telemetria: bool = False) -> None:
        payload = {"tipo": tipo, "origem": origem}
        if detalhe is not None:
            payload["detalhe"] = detalhe
        if incluir_telemetria:
            # jitter no rssi so para a UI parecer viva (simulador, nao firmware)
            payload["rssi"] = self.cfg.rssi + random.randint(-3, 3)
            payload["fw"] = self.cfg.firmware
        await client.publish(self._t("evt"), json.dumps(payload).encode(), qos=1)

    async def _anunciar(self, client) -> None:
        """Estado inicial ao conectar: avail online + state (retained) + boot evt."""
        await client.publish(self._t("avail"), b"online", qos=1, retain=True)
        await client.publish(self._t("state"), self.state.encode(), qos=1, retain=True)
        await self._publish_evt(client, "BOOT", "esp", detalhe="online", incluir_telemetria=True)
        self.log.info("online (%s) em %s:%s%s", self.state, self.cfg.broker.host,
                      self.cfg.broker.port, " TLS" if self.cfg.broker.tls else "")

    async def _operar(self, client, alvo: str) -> None:
        """Simula LOCK/UNLOCK: atraso do sensor, novo estado, state + evt."""
        await asyncio.sleep(self.cfg.op_delay_s)
        self.state = alvo
        await client.publish(self._t("state"), self.state.encode(), qos=1, retain=True)
        tipo = "TRANCADA" if alvo == "LOCKED" else "DESTRANCADA"
        await self._publish_evt(client, tipo, "esp", detalhe="comando remoto",
                                incluir_telemetria=True)
        self.log.info("-> %s", self.state)

    async def _on_set(self, client, payload: str) -> None:
        cmd = payload.strip().upper()
        if cmd == "UNLOCK":
            await self._operar(client, "UNLOCKED")
        elif cmd == "LOCK":
            await self._operar(client, "LOCKED")
        else:
            self.log.warning("comando set desconhecido: %r", payload)

    async def _on_cfg(self, client, payload: str) -> None:
        try:
            data = json.loads(payload)
        except (ValueError, TypeError):
            data = {"op": payload}
        op = str(data.get("op", "?"))
        await asyncio.sleep(self.cfg.op_delay_s)
        res = {"op": op, "status": "ok"}
        await client.publish(self._t("cfg/res"), json.dumps(res).encode(), qos=1)
        await self._publish_evt(client, "OPERACAO", "esp", detalhe=op)
        self.log.info("cfg %s -> ok", op)

    async def _heartbeat(self, client) -> None:
        if self.cfg.heartbeat_s <= 0:
            return
        while True:
            await asyncio.sleep(self.cfg.heartbeat_s)
            # republica avail (retained) so para manter o last_seen do backend fresco
            await client.publish(self._t("avail"), b"online", qos=1, retain=True)

    async def run(self) -> None:
        """Loop de conexao com reconexao automatica (como o firmware faria)."""
        b = self.cfg.broker
        while True:
            try:
                async with aiomqtt.Client(
                    hostname=b.host,
                    port=b.port,
                    username=b.username or None,
                    password=b.password or None,
                    tls_params=self._tls_params(),
                    # LWT: o broker publica offline se a tranca cair
                    will=aiomqtt.Will(self._t("avail"), b"offline", qos=1, retain=True),
                    identifier=f"sim-{self.cfg.id}",
                ) as client:
                    await client.subscribe(self._t("set"), qos=1)
                    await client.subscribe(self._t("cfg/set"), qos=1)
                    await self._anunciar(client)
                    hb = asyncio.create_task(self._heartbeat(client))
                    try:
                        async for msg in client.messages:
                            payload = (
                                msg.payload.decode("utf-8", "replace")
                                if isinstance(msg.payload, (bytes, bytearray))
                                else str(msg.payload)
                            )
                            topic = str(msg.topic)
                            if topic.endswith("/set"):
                                await self._on_set(client, payload)
                            elif topic.endswith("/cfg/set"):
                                await self._on_cfg(client, payload)
                    finally:
                        hb.cancel()
            except aiomqtt.MqttError as e:
                self.log.warning("MQTT indisponivel (%s); reconectando em 5s", e)
                await asyncio.sleep(5)


# ----------------------------------------------------------------------------
# main
# ----------------------------------------------------------------------------

async def main_async(path: str) -> None:
    locks = load_config(path)
    log.info("iniciando %d tranca(s) de %s", len(locks), path)
    await asyncio.gather(*(SimLock(c).run() for c in locks))


def main() -> None:
    p = argparse.ArgumentParser(description="Simulador de trancas FR10 (MQTT)")
    p.add_argument(
        "--config",
        default=os.environ.get("SIMULATOR_CONFIG", "/config/simulator.toml"),
        help="caminho do TOML de configuracao",
    )
    args = p.parse_args()
    try:
        asyncio.run(main_async(args.config))
    except KeyboardInterrupt:
        log.info("encerrando")


if __name__ == "__main__":
    main()
