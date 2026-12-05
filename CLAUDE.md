# Tranca FR10 + ESP32-S3 — contexto do projeto

Projeto DIY/educacional: controlar e configurar a **própria** fechadura Intelbras
FR10 por um ESP32-S3 Super Mini (antes ESP32-C6 Super Mini, até 2026-10-05)
ligado ao conector interno do teclado. A tranca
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

## Pinos (ESP32-S3 Super Mini — migrado do C6 em 2026-10-05)

Matriz: colunas `3`→IO4, `a`→IO5, `4`→IO6; linhas `6`→IO7, `e`→IO8,
`5`→IO9, `f`→IO10. GND = pino 1. Detalhes/tensões em [HARDWARE.md](firmware/docs/HARDWARE.md).

Sinais de controle:
- **IO13** — tamper/tampa do teclado (saída, **com divisor de tensão**: o pino 2
  da tranca chega a 3,86 V): "acorda" o teclado para aceitar teclas.
- **IO12** — botão de cadastro (saída, pulso, pull-down 10k): entra/sai do modo de cadastro. **É um TOGGLE.**
- **IO11** — sensor de lingueta (entrada): **nível ALTO = porta trancada.** Feedback real de estado.
- **IO1** — botão físico de comando (entrada, ativo-baixo): alterna abrir/trancar.

Por que esses GPIOs: o S3 não tem GPIO22–25; matriz toda < 32 (a ISR de
espelhamento usa `GPIO_IN_REG`/`GPIO_OUT_W1TS_REG` de 32 bits); nada em
strapping (0, 3, 45, 46); 19/20 = USB nativo (console); GPIO2/3 reservados ao
ADC1 (buzzer futuro). Alvo do IDF: `esp32s3` (toolchain Xtensa instalada por
`install.sh esp32s3`). **As notas históricas abaixo citam os pinos do C6**
(IO23 = tamper → hoje IO13; IO22 = cadastro → IO12; IO21 = sensor → IO11;
IO9 = botão → IO1; UART0 era IO16/17 → hoje livre em 43/44).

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
  - `lock_events.c` — sink de eventos do componente: `tranca_emitir()` (interno)
    entrega ao callback registrado por `tranca_eventos_registrar()`. Mantém a
    direção de dependência (o componente não conhece o monitor da aplicação).
  - **Arbitragem** (no `lock_keyboard_controller`): estado usuário×ESP. A matriz
    tem dois donos; `kbd_ocupado()` bloqueia a API enquanto o usuário opera +
    cooldown (`CONFIG_TRANCA_COOLDOWN_MS`). `kbd_esp_inicio/_fim` marcam ações do
    ESP para o sensor atribuir a origem. Detecção preemptiva por matriz/tamper =
    Fase B/tamper (ver plano/roadmap).
  - `tranca_selftest.c` — `tranca_selftest()` (autoteste pelo sensor IO21).
- `main/` — aplicação.
  - `main.c` — só inicializa e orquestra (nada de lógica).
  - `buttons_controller.c/.h` — botões da aplicação: IO9 por ISR + debounce em
    task `botao`; novos botões entram aqui.
  - `nvs_controller.c/.h` — dono único do NVS (namespace `tranca`): tempos das
    sequências, senha do admin (via callback do componente) e a **provisão do
    agente remoto** — Wi‑Fi (`wifi_ssid`/`wifi_pass`), broker (`mqtt_host`/
    `mqtt_port`) e credenciais do device (`mqtt_devid`/`mqtt_secret`/`cmd_key`).
  - `monitor_controller.c/.h` — task `monitor`: consome os eventos do componente
    (via sink) + da aplicação (botão), guarda num ring buffer e loga (console USB
    + BLE). `monitor_publicador_registrar()` é o gancho do agente MQTT (o monitor
    não conhece MQTT; o agente se registra); expõe `monitor_nome_tipo/origem`.
    Registra o sink em `monitor_init()`, chamado ANTES de `tranca_init()`.
  - `console_cmds.c/.h` — comandos do esp_console (compilados se console USB
    OU BLE); `console_registrar_comandos()` é compartilhado, o REPL USB fica
    atrás de `CONFIG_TRANCA_CONSOLE_ENABLED`.
  - `ble_console_controller.c/.h` — o MESMO console via BLE/NUS (task `blecon`):
    RX write → linhas → `esp_console_run()`; saída via tee `funopen` no stdout
    global (picolibc não tem stdout por task) → notify TX fatiado por MTU.
    Segurança: **sem PIN** (apps de serial BLE não disparam bonding; se o celular
    cifrar, é Just Works). Autenticação na aplicação: a **1ª linha digitada é a
    senha do admin** (`tranca_senha_admin_confere`); 5 erros derrubam a conexão.
    `ble-forget` apaga bonds antigos. **Ainda não validado no celular.**
  - `wifi_controller.c/.h` — estação Wi‑Fi (credenciais do NVS) + **SNTP**:
    handlers do esp_event sinalizam um event group (`wifi_esperar_ip`/
    `wifi_esperar_hora`), reconexão por `esp_timer` one-shot, **`WIFI_PS_NONE`**
    (coex com BLE). Dormente sem provisão.
  - `cmd_verify.c/.h` — verificação anti-replay dos comandos MQTT (espelho de
    `web/backend/app/signing.py`): HMAC-SHA256 via **PSA Crypto** (mbedTLS 4),
    janela de `ts` ±30 s, cache de nonce (32), recusa relógio não sincronizado.
    `cmd_verify_selftest()` (comando `hmac-test`) confere o vetor do Python.
  - `mqtt_agent.c/.h` — agente MQTT (task `mqttag`, esp-mqtt): conecta com as
    credenciais do device, publica `tranca/{id}/avail|state|evt` e executa `set`
    **só após `cmd_verify`**. O handler do cliente só ENFILEIRA; a task verifica
    e chama `tranca_abrir_admin()`/`tranca_trancar()` (bloqueantes). Espera SNTP
    e anuncia `online` **só no SUBSCRIBED**. Registra-se como publicador do
    monitor. Dormente sem provisão.
  - `partitions.csv` + `idf_component.yml` — flash **4 MB** com app de 3 MB
    (NVS/phy nos offsets originais) e dependências do component manager
    (`espressif/mqtt`, `espressif/cjson` — o IDF 6 não embute mais esses).
  - `Kconfig.projbuild` — `CONFIG_TRANCA_CONSOLE_ENABLED`, `CONFIG_TRANCA_BLE_CONSOLE`,
    `CONFIG_TRANCA_COOLDOWN_MS`, `CONFIG_TRANCA_MATRIX_SNIFF`,
    `CONFIG_TRANCA_TAMPER_IN_ENABLED` e `CONFIG_TRANCA_MQTT_AGENT` (default y).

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
`tranca_reset` (estado inicial: admin 1234 + zero usuários/visitantes),
`tranca_selftest`.

## Build / flash / testar

ESP-IDF v6.0.2 em `~/.espressif/v6.0.2/esp-idf`.

```bash
. ~/.espressif/v6.0.2/esp-idf/export.sh
cd firmware
idf.py build
idf.py -p /dev/ttyACM0 flash monitor
```

Flash configurada para **4 MB** com tabela própria (`partitions.csv`, app de 3 MB;
NVS e `phy_init` nos offsets originais → nada gravado se perde). Dependências
externas via component manager (`main/idf_component.yml` → `dependencies.lock`,
baixadas em `managed_components/` no 1º build; precisa de internet).

Comando `eventos` lista o ring buffer do monitor (ações locais e do ESP, com
origem e timestamp); `estado` também informa se o teclado está OCUPADO (usuário
operando → API recusa comandos); `sniff-cap [seg]` captura bordas cruas da
matriz para caracterizar a varredura (fase B1). Console = REPL pelo
**USB Serial JTAG** (comandos digitados no próprio monitor;
`help` lista tudo). O console primário foi trocado de UART0 para USB Serial JTAG
no `sdkconfig` (+ `sdkconfig.defaults`) — no C6 porque o UART0 (GPIO16/17)
era usado pela matriz; no S3 o USB nativo é GPIO19/20 e o UART0 fica livre. Comandos: `estado`, `abrir [senha]`, `trancar`, `abrir-sil`, `abrir-anti`,
`travauto <on|off> <senha>`, `volume <+N|-N>`, `admin-senha`, `admin-set`,
`user-add`, `visit-add`, `user-del <1-4>`, `visit-del <1-4>`, `user-del-all`,
`visit-del-all`, `selftest <senha_admin>`, `reset <senha_admin>` (estado
inicial: admin 1234 + apaga usuários/visitantes), `tempo [nome] [ms|default]`
(tempos das sequências; persistem no NVS; `tempo default` restaura todos),
`reboot` (reinicia), e a provisão do agente remoto — `wifi <ssid> [senha]`,
`mqtt-broker <host> [porta]`, `mqtt-cred <device_id> <mqtt_secret> <cmd_key>`
(os três exibidos 1x pelo back-end ao cadastrar a tranca), `provisao` (mostra a
provisão SEM segredos + estado rede/hora/MQTT) e `hmac-test` (autoteste do
anti-replay). Tudo persiste no NVS; provisão nova exige `reboot`. A senha do
admin (`admin-senha`/`admin-set`) persiste no NVS e também autentica o console BLE.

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
- **IO23 (tamper/tampa) é OBRIGATÓRIO para a FR10 aceitar QUALQUER tecla** —
  confirmado na bancada (2026-09-05). O `acordar_teclado()` (que dirige IO23)
  desperta a fechadura; **sem IO23 ligado**, as teclas injetadas são aceitas só
  de forma intermitente (sintoma clássico: `abrir` falha na 1ª tentativa e vai na
  2ª — foi diagnosticado errado como problema de alimentação até se descobrir o
  fio de IO23 solto). Vale para abrir/trancar **e** cadastro. O botão IO22
  funciona com o teclado dormindo, mas as teclas da matriz não; por isso
  `cadastro_prefixo()` faz `acordar_teclado()` primeiro. **1º suspeito de
  digitação instável = fiação do IO23, não a energia.**
- **`volume` não usa argtable** (o argtable trata `-2` como opção e falha); lê
  `argv` direto, então `volume -2`/`volume +3` funcionam.
- **`admin-senha` NÃO muda a senha na tranca** — só informa ao firmware qual
  digitar. Deve refletir a senha real do admin antes de qualquer cadastro.
- A senha do admin vive em `g_senha_admin` (fallback de fábrica "1234") e agora
  **persiste no NVS**: `nvs_controller` carrega a salva no boot e registra o
  callback `tranca_senha_admin_persistir_registrar` — o componente avisa a cada
  mudança (`tranca_set_senha_admin`) e a aplicação grava. Nada de senha real em
  produção no código. NVS não é cifrado por default (senha admin em claro): OK
  para o escopo DIY; endurecer depois (NVS encryption / flash encryption).
- Cadastro/exclusão exigem **porta fisicamente aberta**. Se o sensor indicar
  trancada, `cadastro_prefixo()` **abre automaticamente** com a senha do admin
  antes do fluxo (e aborta se a abertura falhar); manter a porta aberta de
  fato continua com o usuário. Erro de 5 senhas seguidas suspende o teclado
  por 1 min (manual §11.5).
- `selftest` é **DESTRUTIVO** (apaga usuários/visitantes) e usa o sensor IO21
  como oráculo; gate por argumento de senha + avisos.
- **IDF 6 moveu componentes para o registry**: `mqtt` (esp-mqtt) e `json` (cJSON)
  NÃO existem mais como componentes internos — vêm de `main/idf_component.yml`
  (`espressif/mqtt`, `espressif/cjson`); **não** liste `mqtt` em `REQUIRES` (o
  manager injeta). O IDF 6 usa **mbedTLS 4 / TF-PSA-Crypto**: `mbedtls_md_hmac` e
  os helpers legados sumiram — HMAC é via **PSA** (`psa_mac_compute`).
- **Flash é 4 MB** (o header dizia 2 MB): com Wi‑Fi + MQTT + BLE o app foi a
  ~1,45 MB e não cabe na partição single-app de 1 MB → `partitions.csv` (app
  3 MB). NVS/`phy_init` ficaram nos mesmos offsets, então senha admin, tempos e
  bonds sobrevivem ao reflash.
- **EMQX + hooks HTTP têm latência de recuperação**: se o backend estiver fora
  quando o EMQX sobe (ou cair), o conector de authn fica DOWN e toda autenticação
  vira `not_authorized` até o health-check (~15 s) notar a volta — a ponte do
  backend e o ESP reconectam sozinhos depois. Não é bug: é `start_resource_failed
  econnrefused` → `alarm_is_deactivated` no log do EMQX.
- **USB Serial JTAG re-enumera após reset/flash**: espere ≥1–2 s antes de abrir
  `/dev/ttyACM0` por script, senão a leitura vem vazia. `pkill -f` num script casa
  com a própria linha de comando do shell — use `[u]vicorn` ou kill por PID.
- **`online` no MQTT significa "pronto para comandos"**: o agente só publica
  `avail=online` depois de (a) SNTP sincronizado e (b) `MQTT_EVENT_SUBSCRIBED`
  de `set`. Um cliente pode mandar comando assim que vir `online`, sem folga.
- **Wi‑Fi power-save + BLE derruba o MQTT**: com o modem-sleep padrão e o BLE
  anunciando, o PINGRESP atrasa além do `network_timeout` e o esp-mqtt cai
  ~26 s após conectar (e fica reconectando). `esp_wifi_set_ps(WIFI_PS_NONE)`
  resolve; custo = corrente contínua do Wi‑Fi (ok no rail da tranca).
- **O 1º SUBSCRIBE pode levar ~10 s**: observado SUBACK 10,17 s após o
  SUBSCRIBE logo pós-CONNACK, enquanto do host o mesmo subscribe leva 1 ms —
  é o esp-mqtt reenviando, após `network_timeout_ms` (10 s), um SUBSCRIBE cujo
  ack se perdeu no instante da conexão (provável coex Wi‑Fi/BLE). Sem perda (o
  gate do `online` cobre); só latência boot→online. Knob:
  `esp_mqtt_client_config_t.network.timeout_ms` (ex.: 4000).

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

**Senha admin no NVS (2026-08-31, validado na bancada):** `nvs_controller` carrega
a senha admin (chave `senha_admin`) no boot e persiste mudanças via callback
registrado no componente (`tranca_senha_admin_persistir_registrar`; registrar
DEPOIS da carga p/ não regravar o valor lido). Confirmado pelo log de boot
`[nvs] senha do admin carregada do NVS` após hard reset. (A passkey BLE foi
removida junto com o pareamento — ver abaixo.)

**Console BLE (2026-09-05, modelo atual, NÃO validado no celular):** o
pareamento com PIN foi **removido** — o Serial Bluetooth Terminal não dispara
bonding e o SM estourava timeout (`enc_change status=13`). Modelo atual: link
sem PIN (Just Works se o celular quiser cifrar; `REPEAT_PAIRING` re-pareia
sozinho) e **autenticação = senha do admin digitada como 1ª linha**; 5 erros
derrubam. `ble-forget` limpa bonds antigos. Falta o teste no celular (conectar,
digitar `1234`, rodar `estado`). Trade-off documentado: sem MITM, um sniffer BLE
próximo pode capturar a senha.

**Agente MQTT + Wi‑Fi (2026-09-05) — VALIDADO DE PONTA A PONTA NA TRANCA REAL:**
`wifi_controller` (STA + SNTP), `cmd_verify` (anti-replay), `mqtt_agent`
(esp-mqtt), provisão no NVS e comandos de console. Cadeia completa provada:
dashboard/API → backend assina (HMAC+nonce+ts) → EMQX (auth do device pelo hook
+ ACL) → ESP recebe → `cmd_verify` aceita → motor da FR10 → sensor IO21 → ESP
publica `state` → backend atualiza. Medido: `POST /lock` → LOCKED em **1,5 s**;
`POST /unlock` → UNLOCKED em **2,5 s**; verificação HMAC no ESP em 7 ms;
auditoria: `COMANDO_TRANCAR(dashboard)` → `OPERACAO/TRANCADA(esp)` →
`COMANDO_MQTT "LOCK CONFIRMADO"`. Validações intermediárias: build 1,45 MB, boot
dormente sem provisão, `hmac-test` = Python byte a byte, provisão gravada/lida,
cadeia host sem o ESP. Hardenings feitos e verificados: (1) o agente **espera o
SNTP** antes de subir o cliente (sem hora o `cmd_verify` recusaria tudo — na
prática sincroniza ~330 ms após o IP); (2) **`online` só é anunciado no
`MQTT_EVENT_SUBSCRIBED`** (antes do SUBACK a assinatura não existe no broker e
um comando se perde — um teste com comando imediato provou a perda e, após o
fix, a entrega); (3) **`WIFI_PS_NONE`**: com BLE ativo o modem-sleep atrasava o
PINGRESP e o MQTT caía ~26 s após conectar; sem PS, estável. Linhas
`[wifi]`/`[mqtt]` com carimbo de uptime `[%8.3f]`. Pendências: TLS no MQTT
(8883 + CA; hoje dev em 1883 sem TLS); assinar o `cfg`; console BLE no celular.

**Monitoramento — Fase A (2026-08-27, NÃO testado no hardware):** task `monitor`
+ barramento de eventos (`lock_events.c` + `monitor_controller.c`) + arbitragem
usuário×ESP (`kbd_ocupado`/cooldown no `lock_keyboard_controller`). Fontes ligadas:
sensor (transições com origem ESP×teclado), botão, e ações do ESP. Comando
`eventos`. **Monitoramento — Fase B (2026-08-27, NÃO testado no hardware):** sniffing da
matriz implementado atrás de `CONFIG_TRANCA_MATRIX_SNIFF` (default n).
- **B1 — captura**: `sniff-cap [seg]` (sempre disponível) arma ANYEDGE em todas
  as colunas/linhas, grava `(gpio, nível, tempo)` e despeja no console. Rodar na
  bancada, ESP ocioso, para **caracterizar o waveform** (ainda desconhecido) e
  **validar/ajustar** o modelo de decodificação antes de confiar em B2.
- **B2 — decodificador**: ISR de borda nas LINHAS (baixo custo em repouso) →
  task `sniff` decodifica `(linha,coluna)` via KEYMAP, deduplica e emite
  `TRANCA_EV_TECLA`. Alimenta o bloqueio **preemptivo** (a ISR seta `s_bloqueio`
  na hora) e a **colisão** (atividade durante injeção → `press_key` para de
  injetar → op reporta `TRANCA_ABORTADA`, dorme e espera o menu da FR10 expirar;
  usuário tem prioridade). O sniff da linha dirigida é suspenso durante cada
  `press_key` para não autodisparar. **Modelo (polaridade/limiares/dedup) é o
  documentado no HARDWARE.md e precisa de ajuste após a captura B1.**

Fica pendente (plano em `~/.claude/plans/transient-herding-finch.md`):
- **Fase C**: registro de senhas por hash+salt no NVS → detectar uso da senha de
  visitante e removê-la do registro do ESP.
- **Tamper** (`CONFIG_TRANCA_TAMPER_IN_ENABLED`, default n): gancho pronto; ligar
  só após religar o pino 2 com divisor/Schottky.

**Front-end (fase 6 web, 2026-09-05) — VALIDADO NO BROWSER COM A TRANCA REAL:**
SPA React/TS/Vite/Tailwind em `web/frontend` (login, dashboard, detalhe, conta;
tempo real por WebSocket direto no cache; abrir/trancar só "conclui" quando o
sensor confirma). Teste Playwright headless contra o backend da bancada: trancar
confirmado em 1,3 s, abrir em 2,3 s, sem erros de console. Detalhes em
[WEB.md](web/docs/WEB.md). Pendente no front (depende de backend/firmware):
gestão de senhas/tempos/reset via `cfg`; códigos de recuperação.

**Próximo passo:** o sistema está fechado de ponta a ponta na bancada. Ordem
**decidida pelo Bruno (2026-09-05)** — o **TLS no MQTT fica para o FIM**, junto
com a subida na VPS (não dá para testar antes: o certificado vem do Traefik/ACME
num domínio real; hoje é 1883 em claro na LAN de dev, aceitável só na bancada):
(1) **canal `cfg` no firmware** (gestão de senhas/tempos/reset pela UI —
próximo); (2) validar o **console BLE no celular** (senha = admin); (3) Fase B
(sniff) quando o teclado físico voltar; Fase C; (4) **VPS: TLS 8883 + CA no ESP,
Postgres, rate-limit, backups** (fase 7 web) — tudo junto, quando for subir.

> **Confidencialidade do `cfg` sem TLS:** `user-add`/`visit-add`/`admin-set`
> levam uma senha NOVA no payload; sem TLS ela trafega em claro no broker. As
> demais operações não precisam transmitir segredo — a senha do admin já está no
> NVS do ESP (`tranca_abrir_admin()` é o precedente), então exclusões, tempos,
> `travauto`, `volume`, `reset` e `selftest` usam a senha guardada e o payload
> não carrega nada sigiloso. Decidir isso ANTES de implementar o `cfg`.
Provisionar uma tranca: no backend `POST /devices` (devolve `device_id`,
`mqtt_secret`, `cmd_key` uma vez) e no ESP `wifi`, `mqtt-broker`, `mqtt-cred`,
`reboot`.

## Roadmap (fora do escopo atual)

- ~~Mover senhas para NVS.~~ Feito: senha admin + provisão Wi‑Fi/MQTT
  (2026-09-05). Falta NVS cifrado (escopo DIY).
- Ler o pino do buzzer (`b`, com divisor pelos >5 V) como 2º oráculo — permite
  testar `travauto`/`volume` e detectar erros/alarmes.
- Transporte remoto + dashboard: **decisão = dashboard CUSTOMIZADO numa VPS**
  (broker MQTT + FastAPI + front-end React + Traefik/TLS, em Docker). Stack e
  plano em [WEB.md](web/docs/WEB.md); arquitetura em [ARCHITECTURE.md](ARCHITECTURE.md).
  Firmware: NVS ✅ → Wi‑Fi/provisão ✅ → agente MQTT ✅ (sem TLS ainda) → **TLS
  8883 + CA** pendente. Web: fases 2–6 ✅ (back-end + front-end); fase 7
  (endurecimento) pendente.
- Ajustes finos de help por comando (ver plano já discutido; o `help` nativo do
  esp_console já lista tudo e faz `help <cmd>`).
