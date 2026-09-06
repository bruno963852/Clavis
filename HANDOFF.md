# Retomada — canal `cfg` (gestão de senhas pela web)

Estado em **2026-09-06**, sessão interrompida por limite de uso. Este arquivo é
temporário: quando a fase fechar, o conteúdo migra para
[CLAUDE.md](CLAUDE.md) / [WEB.md](web/docs/WEB.md) e ele pode ser apagado.

## Onde paramos

A fase do **canal `cfg`** (configurar a fechadura pelo dashboard: senhas de
usuário/visitante, travamento, volume, tempos e reset) está **implementada de
ponta a ponta e validada na tranca real**, faltando **dois defeitos conhecidos**
(abaixo) e o acabamento.

Decisão anterior mantida: **TLS no MQTT ficou para a subida na VPS**.

### O que já está provado no hardware

| Verificação | Resultado |
|---|---|
| `hmac-test` no ESP (HMAC + lógica anti-replay + decifra AES-GCM) | passa, repetível |
| Decifra do vetor gerado pelo `signing.py` | bate byte a byte |
| AAD trocado (criptograma movido de operação) | recusado |
| `cfg` de tempo (API → EMQX → ESP → NVS → `cfg/res`) | **1,5 s** |
| `user-del-all` na fechadura real | **13,6 s**, senha apagada deixa de abrir |
| `user-add` com 6 dígitos → senha **abre a porta física** | confirmado |
| Senha de 4 dígitos recusada pelo firmware, sem acionar teclado | 0,5 s |
| Senha de 4 dígitos recusada pela API | HTTP 422 |
| Testes do backend | 58 passando |

### Descoberta importante do hardware (custou tempo, não perder)

**A FR10 exige senha de EXATAMENTE 6 dígitos no cadastro.** Com 4 dígitos ela
executa a sequência inteira, aceita as teclas, não reclama e **não grava**. Como
o cadastro não tem oráculo, o firmware "acha" que deu certo. O `selftest` do
projeto sempre usou 6 dígitos (`gera_senha`), por isso passava enquanto o
cadastro de 4 dígitos falhava em silêncio. A senha de fábrica do admin (`1234`)
tem 4 dígitos e continua **abrindo** — o limite vale para cadastrar senha nova,
não para digitar uma existente.

Já tratado: validação de 6 dígitos no `cfg_handler.c`, no `schemas.py` e nos
formulários do front.

## Os dois defeitos a corrigir primeiro

### 1. Evento `evt` do cfg sai com JSON inválido (firmware)

Em `firmware/main/mqtt_agent.c`, o resumo do cfg embute a resposta `res` (que já
é JSON, com aspas) dentro de um campo string de outro JSON, sem escapar:

```c
snprintf(json, sizeof json,
         "{\"tipo\":\"COMANDO_CFG\",\"origem\":\"mqtt\",\"detalhe\":\"%s: %.100s\"}",
         ok ? "executado" : "falhou", res);
```

Resultado no banco: o backend não consegue fazer o parse e grava
`tipo: "raw"` com o texto cru. Não afeta o `cfg/res` (esse chega correto e vira
`CFG_OK`/`CFG_FALHOU`), então é só ruído na auditoria — mas é um evento inútil.

**Correção sugerida:** não repetir a resposta no `evt`. Publicar só o resumo com
campos próprios, por exemplo extraindo o `op` no `cfg_handler` e devolvendo-o ao
agente, ou simplesmente `"detalhe":"executado"` / `"falhou"`. O detalhe completo
já vai no `cfg/res`.

### 2. Toast de confirmação não aparece na interface (front-end)

`web/frontend/src/components/devices/useCfgAction.ts` lê os eventos com
`qc.getQueryData(...)` **no corpo do componente**. Isso não assina o cache do
TanStack Query, então a chegada do `CFG_OK` pelo WebSocket não dispara o efeito
que mostra o aviso. O comando é enviado e executado corretamente (confirmado na
auditoria), mas a tela fica esperando até o tempo limite.

**Correção sugerida:** trocar por `useEvents(pk)` (o hook de `useQuery`, que
assina o cache) e usar `data` como dependência do efeito.

Teste que reproduz: `scratchpad/pw/cfg_ui_test.mjs` (falha esperando o toast).

## O que falta

1. Corrigir os dois defeitos acima e repetir `pw/cfg_ui_test.mjs`.
2. **Limpar a fechadura**: ficou uma senha de usuário `482197` cadastrada no
   último teste. Apagar com `user-del-all` (pelo dashboard ou pelo
   `scratchpad/cfg_e2e.py`).
3. Operações do `cfg` ainda **não exercitadas na tranca**: `visit-add`,
   `user-del`/`visit-del` por posição, `travauto`, `volume`, `admin-set`,
   `reset`. As três últimas são arriscadas: `admin-set` tem risco de lockout
   (o firmware passa a achar que a senha é a nova mesmo se a fechadura recusar)
   e `reset` é destrutivo e demorado.
4. Documentar a fase em `CLAUDE.md`, `web/docs/WEB.md`, `firmware/docs/FIRMWARE.md`
   e `ARCHITECTURE.md` (incluindo a regra dos 6 dígitos e o formato do envelope
   do cfg). **Ainda não feito.**
5. Decidir sobre a UI de **tempos**: o `cfg` suporta (`tempo` e `tempo-default`,
   testados), mas não há tela — hoje é pelo console. O texto antigo que prometia
   tempos na tela foi removido.
6. Opcional: comando `mqtt-forget` no console (hoje, sem broker, o ESP fica
   reconectando para sempre).

## Desenho do canal `cfg` (para retomar o raciocínio)

Mesmo envelope assinado do `set`. O que muda é o conteúdo de `cmd`: em vez de
`"UNLOCK"`, ele carrega **o JSON da operação como string**.

```
tranca/{id}/cfg/set
{"cmd":"{\"op\":\"user-add\",\"iv\":\"…\",\"enc\":\"…\"}",
 "ts":…, "nonce":"…", "sig":"…"}

tranca/{id}/cfg/res
{"op":"user-add","ok":true,"detalhe":"sequencia de cadastro executada"}
```

- **Por que a string aninhada:** assinar um único texto evita canonicalização de
  JSON (os dois lados teriam de serializar idênticos, byte a byte, para o HMAC
  bater). O firmware assina exatamente os bytes que recebeu e só depois faz o
  parse. Efeito colateral: `cmd_verify` serve aos dois tópicos sem alteração, só
  com buffer maior (`CMD_VERIFY_PAYLOAD_MAX`).
- **Senha cifrada:** só `user-add`, `visit-add` e `admin-set` transmitem segredo.
  Vão em `iv`/`enc` com **AES-256-GCM**, chave =
  `HMAC-SHA256(cmd_key, "clavis-cfg-v1")`, AAD = nome da operação (impede mover
  o criptograma para outra operação). Sem TLS no broker, é isso que impede a rede
  e o próprio broker de lerem a senha que abre a porta.
- **As demais operações não transmitem segredo:** a senha do admin já vive no NVS
  do ESP (`tranca_abrir_admin`, `tranca_travamento_auto_admin`).
- **`ok` não significa "gravou".** Significa "a sequência foi executada". A FR10
  não confirma cadastro; só abrir/trancar têm oráculo (sensor IO21).

## Arquivos desta fase

**Firmware:** `main/cfg_handler.c/.h` (novo), `main/cmd_verify.c/.h` (decifra +
`hmac_raw` + vetor de teste da cifra + nonces por execução no selftest),
`main/mqtt_agent.c` (assina `cfg/set` junto com `set` num único
`subscribe_multiple`, executa e responde), `components/tranca/…` (as funções de
cadastro/config passaram de `void` para `bool`; nova
`tranca_travamento_auto_admin`), `main/CMakeLists.txt`.

**Backend:** `app/signing.py` (`cfg_key`, `encrypt_secret`, `decrypt_secret`,
`sign_cfg`), `app/schemas.py` (`CfgOp`, `CfgCommand` com validação por operação),
`app/api/commands.py` (endpoint tipado e assinado), `app/mqtt.py`
(`publish_cfg_raw` e tradução do `cfg/res` em `CFG_OK`/`CFG_FALHOU`),
`tests/test_cfg.py` (novo) e `tests/test_commands.py`.

**Front-end:** `components/devices/useCfgAction.ts`, `PasswordsCard.tsx`,
`MaintenanceCard.tsx` (novos), `pages/DeviceDetailPage.tsx`, `api/hooks.ts`,
`api/types.ts`.

## Como levantar a bancada de novo

O scratchpad da sessão é temporário e **vai sumir**; o que importa dele está
resumido aqui.

```bash
# EMQX (container que ficou de pé; se sumir, subir com o web/emqx/emqx.conf,
# lembrando que o x-hook-token tem de bater com MQTT_HOOK_TOKEN)
docker start emqx-valid

# backend (SQLite de bancada; use um .env com estes valores)
cd web/backend && .venv/bin/uvicorn app.main:app --host 0.0.0.0 --port 8000
#   MQTT_HOOK_TOKEN=valida-token-xyz   (igual ao do emqx-valid.conf)
#   MQTT_HOST=127.0.0.1  MQTT_USERNAME=backend-svc  MQTT_PASSWORD=<qualquer>
#   ADMIN_USERNAME=admin ADMIN_PASSWORD=admin123

cd web/frontend && npm run dev     # http://localhost:5173
```

Tranca de bancada: `tranca-fr10-e2e`, pk **1**, Wi‑Fi `brisa-2287805`, broker
`192.168.0.4:1883`, admin da fechadura **1234**, porta **aberta**.

> A senha do Wi‑Fi passou pelo chat e está em claro no NVS. Trocar quando puder.

Armadilha reincidente: **`pkill -f '[u]vicorn …'` mata o próprio shell** quando a
mesma linha de comando também inicia o uvicorn. Matar por PID.
