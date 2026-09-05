# Tranca FR10 + ESP32-C6 — firmware

Firmware ESP-IDF (v6.0.2) que **controla e configura** a fechadura Intelbras FR10
por um ESP32-C6 Super Mini ligado ao conector interno do teclado. O ESP fica em
paralelo com o teclado físico e simula o pressionar das teclas e a chave de
tampa (tamper), então a tranca continua funcionando **normalmente pelo teclado**
e ganha um segundo caminho de comando: console USB, console BLE e, remotamente,
um **agente MQTT** que fala com o back-end ([WEB.md](../../web/docs/WEB.md)).

Visão do sistema em [ARCHITECTURE.md](../../ARCHITECTURE.md); contexto de
desenvolvimento, decisões e armadilhas em [CLAUDE.md](../../CLAUDE.md); elétrica
e pinos em [HARDWARE.md](HARDWARE.md); funções do manual em [API.md](API.md).

## Como funciona

**Espelhamento ("mirror").** No repouso todos os pinos da matriz ficam em entrada
de alta impedância — o ESP é invisível para a tranca. Para "apertar" a tecla
`(linha, coluna)`, a linha vira saída e **acompanha o nível da coluna** por
interrupção de borda (o curto exato que a tecla física faz); a duração do toque é
um timer one-shot. Sem busy-wait, sem janelas cegas.

**Tampa (tamper, IO23).** Dirigida pelo ESP para "acordar" a FR10 antes de
digitar. **Obrigatória para qualquer tecla ser aceita** — com o IO23 solto as
teclas entram só intermitentemente (confirmado na bancada; ver HARDWARE.md).

**Feedback real (sensor IO21).** Nível ALTO = lingueta cravada = porta trancada.
Toda operação de abrir/trancar é **confirmada pelo sensor** (não pelo bipe).

## Layout do teclado (confirmado)

```
              col 3         col a         col 4
lin 6         [  1  ]       [  2  ]       [  3  ]
lin e         [  4  ]       [  5  ]       [  6  ]
lin 5         [  7  ]       [  8  ]       [  9  ]
lin f         [  OK ]       [  0  ]       [ CFG ]
```

`OK` = confirmar/enter, `CFG` = configuração/menu.

## Fiação (conector da tranca → ESP32-C6 Super Mini)

| Pino tranca | Função | GPIO | Sinal de controle | Função | GPIO |
|-------------|--------|------|-------------------|--------|------|
| `1` | GND    | GND  | tamper (simulado)  | saída — acorda o teclado | IO23 |
| `3` | Coluna | IO16 | botão de cadastro  | saída (pulso; é um TOGGLE) | IO22 |
| `4` | Coluna | IO17 | sensor de lingueta | entrada (ALTO = trancada) | IO21 |
| `a` | Coluna | IO20 | botão de comando   | entrada (ativo-baixo) | IO9 |
| `5` | Linha  | IO18 | | | |
| `6` | Linha  | IO19 | | | |
| `e` | Linha  | IO1  | | | |
| `f` | Linha  | IO2  | | | |

> ⚠️ Nunca ligue os rails de 5–6 V (`c`/`d`) em `3V3` ou em GPIOs. O tamper real
> chega a ~3.86 V — por isso é *simulado* pelo ESP, não lido. Detalhes e tensões
> em [HARDWARE.md](HARDWARE.md).

## Arquitetura (resumo)

Cada recurso tem um dono único (uma task); o resto fala com ele por fila,
notification ou event group — nada de polling.

- **Componente `tranca`** (`components/tranca/`): API pública em `tranca.h`;
  `lock_api.c` (fila + task `tranca`, sequências do manual), teclado
  (`lock_keyboard_controller.c`), sensor (`lock_sensor.c`), tempos ajustáveis
  (`lock_params.c`), sink de eventos (`lock_events.c`), autoteste.
- **Aplicação** (`main/`): `nvs_controller` (persistência: tempos, senha do
  admin, provisão Wi‑Fi/MQTT), `monitor_controller` (eventos → ring buffer + log
  + publicador remoto), `console_cmds` (REPL USB), `ble_console_controller`
  (mesmo console via BLE/NUS), `wifi_controller` (STA + SNTP),
  `cmd_verify` (anti-replay dos comandos), `mqtt_agent` (agente MQTT).

Detalhamento de cada módulo, convenções e armadilhas: [CLAUDE.md](../../CLAUDE.md).

## Build / flash / monitor

```bash
. ~/.espressif/v6.0.2/esp-idf/export.sh
cd firmware
idf.py build
idf.py -p /dev/ttyACM0 flash monitor      # Ctrl+] sai do monitor
```

- Flash de **4 MB** com tabela própria (`partitions.csv`: app de 3 MB; NVS e
  `phy_init` nos offsets originais — o que está gravado sobrevive ao reflash).
- Dependências externas via component manager (`main/idf_component.yml`:
  `espressif/mqtt`, `espressif/cjson`; o IDF 6 não os embute). Precisa de internet
  no 1º build (baixa em `managed_components/`).
- O console vai pelo **USB Serial JTAG** (o UART0 é usado pela matriz).

## Console de comandos (USB e BLE)

Digite `help` para a lista completa. Principais:

```
estado                     porta trancada/destrancada (sensor) + teclado ocupado?
abrir [senha]  trancar     abre/tranca, confirmado pelo sensor
abrir-sil <s>  abrir-anti <s>
travauto <on|off> <senha>  volume <+N|-N>
admin-senha <s>            informa ao firmware a senha ATUAL do admin (nao muda a tranca)
admin-set <nova>           altera a senha do admin na tranca        (porta aberta)
user-add <s> | visit-add <s> | user-del <1-4> | visit-del <1-4> | user-del-all | visit-del-all
selftest <admin> | reset <admin>   DESTRUTIVOS (apagam usuarios/visitantes; porta aberta)
tempo [nome] [ms|default]  tempos das sequencias (persistem no NVS)
eventos                    ultimos eventos (acoes locais e do ESP)
sniff-cap [seg]            captura da varredura da matriz (fase B1)
ble-forget                 apaga bonds BLE antigos
reboot                     reinicia (aplica provisao nova)
```

Provisão do agente remoto (persistem no NVS; exigem `reboot`):

```
wifi <ssid> [senha]                              rede Wi-Fi 2,4 GHz
mqtt-broker <host> [porta=1883]                  broker
mqtt-cred <device_id> <mqtt_secret> <cmd_key>    credenciais do device (do back-end)
provisao                                         mostra o que esta configurado (sem segredos)
                                                 + estado rede / hora (SNTP) / MQTT
hmac-test                                        autoteste do anti-replay vs. o back-end
```

> Os comandos aparecem no terminal — a senha digitada fica visível. Adequado à
> bancada; para produção, desligue o REPL USB (`CONFIG_TRANCA_CONSOLE_ENABLED`).

### Console BLE

O mesmo console via BLE (Nordic UART Service, nome `tranca-fr10`), para apps de
"serial bluetooth". **Sem PIN**: a autenticação é na aplicação — a **primeira
linha digitada é a senha do admin**; 5 erros derrubam a conexão. Se o celular
quiser cifrar, o pareamento é Just Works (transparente). Trade-off: sem MITM, um
sniffer BLE próximo pode capturar a senha. *(Ainda não validado no celular.)*

## Agente MQTT (controle remoto)

Com Wi‑Fi, broker e credenciais provisionados, o ESP:

1. conecta ao Wi‑Fi e **sincroniza a hora por SNTP** (pré-requisito abaixo);
2. conecta ao broker com `username = device_id` / `password = mqtt_secret`
   (o broker autentica pelo hook HTTP do back-end e restringe a
   `tranca/{device_id}/#`);
3. assina `tranca/{id}/set` e **só então** anuncia `avail = online` (retained,
   com LWT `offline`) — "online" significa "pronto para comandos";
4. publica `state` (`LOCKED`/`UNLOCKED`, retained, a cada mudança do sensor) e
   `evt` (JSON dos eventos);
5. executa um comando de `set` **somente** se o envelope
   `{"cmd","ts","nonce","sig"}` passar em `cmd_verify`: HMAC-SHA256 com a
   `cmd_key` (via PSA Crypto), `ts` dentro de ±30 s e `nonce` nunca visto.
   Sem hora sincronizada, recusa (fail-closed). Recusas viram eventos.

Um broker ou banco comprometido **não abre a porta**: não tem a `cmd_key`.

Validado na bancada de ponta a ponta (2026-09-05): `POST /lock` → LOCKED em
1,5 s; `POST /unlock` → UNLOCKED em 2,5 s, com o sensor confirmando. O Wi‑Fi
roda sem power-save (`WIFI_PS_NONE`): com BLE ativo, o modem-sleep derrubava o
MQTT. Hoje o transporte é MQTT em claro na LAN de desenvolvimento (1883); em
produção o broker fica atrás do Traefik em 8883/TLS (pendente no ESP: CA).

## Próximos passos

- [x] Mapear a matriz e confirmar cada tecla; injetar teclas e tampa (abrir/fechar).
- [x] Feedback real pelo sensor de lingueta; console de comandos completo.
- [x] Tempos e senha do admin no NVS; console BLE (auth por senha do admin).
- [x] Wi‑Fi + SNTP + agente MQTT com comandos assinados (anti-replay) — e2e ok.
- [ ] Consumir `cfg/set` (senhas, tempos, reset), assinado como o `set`.
- [ ] Validar o console BLE no celular.
- [ ] TLS no MQTT (8883 + CA no ESP) — **junto com a subida na VPS**: o
      certificado vem do Traefik/ACME num domínio real, não dá para validar na
      bancada. O bundle de CAs já está ligado no `sdkconfig`.
- [ ] Fase B (sniff da matriz / bloqueio preemptivo) — precisa do teclado físico.
- [ ] Ler o buzzer (`b`) como 2º oráculo (erros/alarmes; testar `travauto`/`volume`).
