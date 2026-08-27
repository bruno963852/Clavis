# Tranca FR10 + ESP32-C6 — contexto do projeto

Projeto DIY/educacional: controlar e configurar a **própria** fechadura Intelbras
FR10 por um ESP32-C6 Super Mini ligado ao conector interno do teclado. A tranca
continua funcionando normalmente pelo teclado físico **e** passa a funcionar de
forma remota/automatizada pelo ESP. Docs por submódulo: firmware em
`firmware/docs/` ([FIRMWARE.md](firmware/docs/FIRMWARE.md),
[API.md](firmware/docs/API.md), [HARDWARE.md](firmware/docs/HARDWARE.md)); web em
`web/docs/` ([WEB.md](web/docs/WEB.md),
[DESIGN_SYSTEM.md](web/docs/DESIGN_SYSTEM.md)); sistema na raiz
([ARCHITECTURE.md](ARCHITECTURE.md)). Ver também [README.md](README.md).

**Monorepo:** `firmware/` (ESP-IDF) e `web/` (broker MQTT + FastAPI + front-end +
Traefik, em Docker). Todo o firmware descrito abaixo vive em `firmware/`.

## Como o ESP controla a tranca

Espelhamento ("mirror"): para apertar a tecla `(linha, coluna)`, a linha vira
saída e acompanha o nível da coluna — reproduz o curto da tecla física. No
repouso tudo fica em entrada (alta impedância), então o teclado físico não é
perturbado. `OK` = tecla ✓ (confirmar), `CFG` = tecla ⚙️ (menu).

## Pinos (ESP32-C6)

Matriz: colunas `3`→IO16, `a`→IO20, `4`→IO17; linhas `6`→IO19, `e`→IO1,
`5`→IO18, `f`→IO2. GND = pino 1. Detalhes/tensões em [HARDWARE.md](firmware/docs/HARDWARE.md).

Sinais de controle:
- **IO23** — tamper/tampa do teclado (saída): "acorda" o teclado para aceitar teclas.
- **IO22** — botão de cadastro (saída, pulso): entra/sai do modo de cadastro. **É um TOGGLE.**
- **IO21** — sensor de lingueta (entrada): **nível ALTO = porta trancada.** Feedback real de estado.
- **IO9** — botão físico de comando (entrada, ativo-baixo): alterna abrir/trancar.

## Estrutura do firmware (em `firmware/`)

- `components/tranca/` — componente com a API da fechadura.
  - `include/tranca.h` — API pública (estável; console/selftest/MQTT só usam ela).
  - `lock_api.c` — gerência de comandos: fila + task `tranca` (dona do teclado) +
    sequências do manual (`op_*`). Não toca GPIO. API pública = wrappers que
    enfileiram e bloqueiam num semáforo até o resultado.
  - `lock_keyboard_controller.c/.h` — teclado físico: matriz (espelhamento por
    ISR de borda + timer one-shot + task notification), tamper IO23, botão de
    cadastro IO22. Header interno (prefixo `kbd_`).
  - `lock_sensor.c/.h` — sensor de lingueta IO21: ISR + task `sensor` (debounce,
    log de transições) + `sensor_aguardar_estado()`. Implementa
    `tranca_esta_trancada()`.
  - `lock_params.c` — tempos das sequências ajustáveis em runtime
    (`tranca_tempo_*`): tabela default validado + valor atual. O componente NÃO
    conhece NVS; `tranca_tempo_nome()` é a chave usada pela aplicação.
  - `tranca_selftest.c` — `tranca_selftest()` (autoteste pelo sensor IO21).
- `main/` — aplicação.
  - `main.c` — só inicializa e orquestra (nada de lógica).
  - `buttons_controller.c/.h` — botões da aplicação: IO9 por ISR + debounce em
    task `botao`; novos botões entram aqui.
  - `nvs_controller.c/.h` — dono único do NVS (namespace `tranca`): carrega os
    tempos salvos no boot e persiste alterações; senha admin/credenciais entram
    aqui depois.
  - `console_cmds.c/.h` — comandos do esp_console (compilados se console USB
    OU BLE); `console_registrar_comandos()` é compartilhado, o REPL USB fica
    atrás de `CONFIG_TRANCA_CONSOLE_ENABLED`.
  - `ble_console_controller.c/.h` — o MESMO console via BLE/NUS (task `blecon`):
    RX write → linhas → `esp_console_run()`; saída via tee `funopen` no stdout
    global (picolibc não tem stdout por task) → notify TX fatiado por MTU.
    Segurança: bonding + Secure Connections + passkey estática
    (`CONFIG_TRANCA_BLE_PASSKEY`); escrita exige link cifrado+autenticado.
  - `Kconfig.projbuild` — `CONFIG_TRANCA_CONSOLE_ENABLED`,
    `CONFIG_TRANCA_BLE_CONSOLE` (default y) e `CONFIG_TRANCA_BLE_PASSKEY`.

## Diretrizes de código (seguir SEMPRE — pedido do Bruno)

- **Nada de busy-wait/polling**: use as primitivas do FreeRTOS — ISR de GPIO,
  task notifications, timers de software (one-shot + notify), filas, semáforos.
  `vTaskDelay` só para pacing sem requisito de latência (gaps entre teclas,
  settles, debounce), nunca como espera por evento.
- **Uma responsabilidade por arquivo/controller**, nomes de arquivo em inglês
  (`*_controller.c`, `lock_*.c`). Cada recurso de hardware tem um dono único
  (uma task); outros contextos falam com ele por fila/notification, não por
  acesso direto.
- **main.c é só orquestração** — inicializa módulos e retorna. Lógica de
  botão/sensor/teclado vive nos respectivos controllers.
- **Headers internos ao lado do .c** (privados ao componente); só `tranca.h` em
  `include/` é público. API pública estável — refactors internos não podem
  quebrar console/selftest/futuro MQTT.
- Atuar como especialista em firmware/ESP32/FreeRTOS: prioridades de task
  explícitas, ISRs mínimas (`IRAM_ATTR`, `*FromISR`, `portYIELD_FROM_ISR`),
  `assert`/`ESP_ERROR_CHECK` em criação de recursos, comentários explicando o
  "porquê" (em português, sem acentos no código).
- **Documentação ampla e obrigatória**: TODO arquivo `.c`/`.h` começa com um
  cabeçalho explicando a responsabilidade e o desenho do módulo; TODA função
  (incluindo `static`, ISRs e tasks) tem docstring de bloco `/* ... */` logo
  acima, cobrindo o papel, o contrato (parâmetros/retorno quando não óbvios)
  e o contexto de execução (em qual task roda, se bloqueia, se é ISR).
  Referenciar a seção do manual da FR10 quando a função implementa uma
  sequência dele. Em português, sem acentos, focando o porquê — não parafrasear
  o código.

API (ver tranca.h): `tranca_init`, `tranca_set_senha_admin`, `tranca_esta_trancada`,
`tranca_abrir`/`_silenciosa`/`_antifurto` e `tranca_trancar` (retornam bool
confirmado pelo sensor), `tranca_travamento_auto`, `tranca_volume`,
`tranca_set_admin`, `tranca_cadastrar_usuario`/`_visitante`,
`tranca_apagar_usuario`/`_visitante`/`_usuarios_todos`/`_visitantes_todos`,
`tranca_selftest`.

## Build / flash / testar

ESP-IDF v6.0.2 em `~/.espressif/v6.0.2/esp-idf`.

```bash
. ~/.espressif/v6.0.2/esp-idf/export.sh
cd firmware
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

Console = REPL pelo **USB Serial JTAG** (comandos digitados no próprio monitor;
`help` lista tudo). O console primário foi trocado de UART0 para USB Serial JTAG
no `sdkconfig` (+ `sdkconfig.defaults`), porque o UART0 (GPIO16/17) é usado pela
matriz. Comandos: `estado`, `abrir [senha]`, `trancar`, `abrir-sil`, `abrir-anti`,
`travauto <on|off> <senha>`, `volume <+N|-N>`, `admin-senha`, `admin-set`,
`user-add`, `visit-add`, `user-del <1-4>`, `visit-del <1-4>`, `user-del-all`,
`visit-del-all`, `selftest <senha_admin>`, `tempo [nome] [ms|default]` (tempos
das sequências; persistem no NVS; `tempo default` restaura todos).

## Fatos importantes / armadilhas (não esquecer)

- **O teclado NÃO tem LEDs** nesta unidade. Ignore o "o teclado acende" do manual;
  não é sintoma de nada. Feedback observável = **buzzer** (áudio) + **sensor IO21**.
- **Botão de cadastro (IO22) é um TOGGLE**: 1 aperto entra no modo cadastro
  (bipe), outro aperto sai (bipe diferente). O modo **também expira sozinho por
  timeout** ("alguns segundos"). Isso torna a saída via botão frágil (a paridade
  dessincroniza com o timeout).
- **Espelhamento por INTERRUPÇÃO** (não busy-loop): `press_key` instala ISR de
  borda (ANYEDGE) na coluna que copia o nível para a linha; a duração do toque é
  timer one-shot do FreeRTOS + task notification. Sem janelas cegas (o busy-loop
  antigo com `vTaskDelay(1)` congelava a linha ~10 ms e holds de 5 s eram lidos
  como toque curto → exclusão em grupo não registrava) e sem problema de watchdog.
- **Arquitetura de tasks**: task `tranca` (dona única do teclado, consome fila de
  comandos; API pública só enfileira e espera resultado por semáforo), task
  `sensor` (ISR IO21 + debounce, loga transições e acorda `aguardar_estado` — sem
  polling), task `botao` no main.c (ISR IO9 + debounce), REPL do esp_console em
  task própria. O mutex antigo foi substituído pela serialização da fila.
- **Cadastrar usuário = dígito `1`** no menu de cadastro (0=admin, 1=usuário,
  4=visitante). O `3` é só no menu de EXCLUSÃO (3=usuário, 6=visitante). Era um
  erro de transcrição no API.md/firmware que fazia `user-add` não gravar.
- **Fluxos de cadastro precisam do tamper (IO23) levantado** antes das teclas da
  matriz: o botão IO22 funciona com o teclado dormindo, mas as teclas não.
  `cadastro_prefixo()` faz `acordar_teclado()` primeiro.
- **`volume` não usa argtable** (o argtable trata `-2` como opção e falha); lê
  `argv` direto, então `volume -2`/`volume +3` funcionam.
- **`admin-senha` NÃO muda a senha na tranca** — só informa ao firmware qual
  digitar. Deve refletir a senha real do admin antes de qualquer cadastro.
- Senhas do admin ficam em `g_senha_admin` (default "1234") — **TODO: mover para
  NVS**. Nada de senha em produção no código.
- Cadastro/exclusão exigem **porta fisicamente aberta**. Erro de 5 senhas
  seguidas suspende o teclado por 1 min (manual §11.5).
- `selftest` é **DESTRUTIVO** (apaga usuários/visitantes) e usa o sensor IO21
  como oráculo; gate por argumento de senha + avisos.

## ESTADO ATUAL (retomar aqui)

**SELFTEST 100% PASS (2026-08-26)** — operação básica, cadastro de usuário,
visitante de ponta a ponta (abre 1x, recusa 2x) e exclusão em grupo, tudo
confirmado pelo sensor IO21, já na arquitetura de tasks + espelhamento por ISR.

Causas raiz encontradas no caminho (todas corrigidas), para referência:
1. Tamper IO23 não era levantado nos fluxos de cadastro/exclusão.
2. Dígito de menu errado no cadastro de usuário (3→1).
3. Holds quebrados pelas janelas do busy-loop de espelhamento (→ ISR).
4. ✓ extra após o hold da exclusão (exclusão NÃO tem ✓ final; a individual
   tem um ✓ ÚNICO) + margem de hold curta demais: a tranca só conta o hold
   depois que a varredura/debounce dela detecta a tecla. Valores validados:
   `hold_cfg_5s=7000`, `hold_cfg_3s=4500`, `menu_settle=400`,
   `exclusao_beeps=2500`. **Não "otimizar" esses tempos para baixo.** Os tempos
   agora são configuráveis em runtime (`tempo` no console, persistem no NVS);
   os defaults em `lock_params.c` são esses valores validados.

Não cobertos pelo selftest (limitações conhecidas): `admin-set` (risco de
lockout), `travauto`/`volume` (sem oráculo — precisa ler o buzzer),
exclusões individuais `user-del <pos>`/`visit-del <pos>` (nunca exercitadas).

**NVS iniciado (2026-08-26):** os tempos das sequências já persistem no NVS
(`lock_params.c` + `nvs_controller.c` + comando `tempo`).

**Console BLE implementado (2026-08-26, AINDA NÃO testado no hardware):**
`ble_console_controller.c` — NUS sobre NimBLE, anuncia como `tranca-fr10`,
passkey default 123456 (TROCAR; TODO: mover para NVS). Testar com Serial
Bluetooth Terminal / nRF Connect. Detalhes de design: stdout global do picolibc
exigiu tee via `funopen` com demux por task; `esp_console_init` duplicado
retorna `ESP_ERR_INVALID_STATE` (tolerado); bonds persistem no NVS.

**Próximo passo:** flashar e testar o console BLE; senha admin + passkey no
NVS; depois Wi-Fi/provisionamento → agente MQTT, reusando `tranca.h`.

## Roadmap (fora do escopo atual)

- Mover senhas para NVS (configurável sem recompilar).
- Ler o pino do buzzer (`b`, com divisor pelos >5 V) como 2º oráculo — permite
  testar `travauto`/`volume` e detectar erros/alarmes.
- Transporte remoto + dashboard: **decisão = dashboard CUSTOMIZADO numa VPS**
  (broker MQTT + FastAPI + front-end React + Traefik/TLS, em Docker). Stack e
  plano em [WEB.md](web/docs/WEB.md); arquitetura de sistema em
  [ARCHITECTURE.md](ARCHITECTURE.md). Fases no firmware: NVS → Wi-Fi/
  provisionamento → agente MQTT/TLS reusando `tranca.h`. Pré-condição: fechar o
  cadastro pelo IO22. (Home Assistant/ThingsBoard ficaram como alternativas.)
- Ajustes finos de help por comando (ver plano já discutido; o `help` nativo do
  esp_console já lista tudo e faz `help <cmd>`).
