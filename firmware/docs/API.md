# Plano da API de controle da tranca FR10 via ESP32-C6

Objetivo: expor **todas as funções da fechadura que são acionáveis pelo teclado,
pela tampa do teclado (tamper/sensor) e pelo botão de cadastro** como uma API
limpa no firmware, pronta para ser chamada localmente (botão físico) e,
futuramente, de forma remota (Bluetooth / Wi-Fi).

Tudo aqui é derivado do [manual da FR10](Manual_Guia_FR_10_01-26_site_0.pdf)
e do mapeamento de hardware já confirmado em [HARDWARE.md](HARDWARE.md).

## 1. Recursos de hardware disponíveis ao ESP

| Recurso | Como o ESP atua | Pino |
|---------|-----------------|------|
| Matriz do teclado (12 teclas) | Espelha linha↔coluna (simula o aperto) | IO16/17/20 (col), IO1/2/18/19 (lin) |
| **Acordar o teclado** (tampa deslizante / sensor) | Saída dirigida em 3.3 V (`HIGH` = teclado aceso) | IO23 |
| **Botão de cadastro** (compartimento de pilhas) | Pulso curto (simula o aperto) — acende o teclado e entra em modo de cadastro | **IO22** |
| Botão físico de comando (protótipo) | Entrada ativo-baixo | IO9 |

Mapa de símbolos do manual → nossas teclas:

- **`✓`** (confirmar/enter) = tecla **`OK`** (linha f × col 3).
- **`⚙️`** (configuração/menu) = tecla **`CFG`** (linha f × col 4).

> **Observação importante sobre "acordar o teclado":** o teclado só aceita
> entrada quando está aceso. Ele acende ao (a) subir a tampa do teclado — que o
> ESP simula no IO23 — **ou** (b) apertar o botão de cadastro (IO22). Portanto,
> nas operações de cadastro não é obrigatório dirigir o IO23: o próprio pulso no
> botão de cadastro já acende o teclado. Nas operações normais (abrir/trancar),
> usa-se o IO23. Após ~20 s de teclado aberto e ocioso, é preciso pressionar
> `OK` antes de digitar a senha (regra do manual, item 8.1).

## 2. Arquitetura em camadas

```
┌─────────────────────────────────────────────┐
│  Camada 3 — Transporte remoto (futuro)        │  BLE GATT / HTTP / MQTT
│  recebe comandos, autentica, chama a Camada 2 │
├─────────────────────────────────────────────┤
│  Camada 2 — API de alto nível (este plano)    │  tranca_abrir(), tranca_cadastrar_usuario()...
│  as "funções da tranca" = sequências do manual│
├─────────────────────────────────────────────┤
│  Camada 1 — Primitivas (HAL)                  │  press_key(), hold_key(), acordar_teclado(),
│  o que já existe no main.c, generalizado      │  pulso_cadastro(), digitar_senha()
├─────────────────────────────────────────────┤
│  Camada 0 — GPIO / matriz                      │  espelhamento linha↔coluna
└─────────────────────────────────────────────┘
```

## 3. Camada 1 — Primitivas (HAL)

Generalizar o que já existe em [main.c](../main/main.c):

```c
void  acordar_teclado(void);              // IO23 HIGH (sobe a tampa) + settle
void  dormir_teclado(void);               // IO23 LOW
void  pulso_cadastro(void);               // pulso curto no IO22 (acende teclado + modo cadastro)

void  press_key(tecla_t k, uint32_t ms);  // já existe: pressiona 1 tecla
void  hold_key (tecla_t k, uint32_t ms);  // segurar (p/ CFG 3s / 5s) — mesmo que press_key com ms grande
void  press_ok(void);                     // atalho: tecla OK
void  press_cfg(void);                    // atalho: tecla CFG

// Digita uma string "1234" tecla a tecla ('0'-'9' + 'O'=OK 'C'=CFG)
void  digitar(const char *seq);
```

`tecla_t` e o `KEYMAP` já existem. `digitar()` traduz caracteres em pares
`(linha, coluna)` e chama `press_key`, com `KEY_GAP_MS` entre teclas.

## 4. Camada 2 — Catálogo completo de funções (a "API")

Cada função abaixo é uma sequência determinística de primitivas. Legenda:
`[acordar]` = acordar_teclado; `[cadastro]` = pulso_cadastro; `SA` = senha do
administrador; `OK`/`CFG` = teclas; `hold CFG Ns` = segurar CFG por N segundos.

### 4.1. Operação (abrir / trancar) — usa o teclado e o IO23

| Função | Assinatura proposta | Sequência (manual §8) |
|--------|--------------------|-----------------------|
| Abrir por senha | `tranca_abrir(senha)` | `[acordar]` → digitar `senha` → `OK` |
| Abrir **silenciosa** | `tranca_abrir_silenciosa(senha)` | `[acordar]` → `CFG` (1×) → `senha` → `OK` |
| Abrir **antifurto** (dígitos aleatórios) | `tranca_abrir_antifurto(senha)` | `[acordar]` → `random+senha` (ou `senha+random`) → `OK`, total ≤ 21 dígitos |
| **Trancar** a porta | `tranca_trancar()` | `[acordar]` → `CFG` (trava com travamento auto ligado ou desligado) |

### 4.2. Configuração via teclado — senha + segurar CFG (manual §7.2 / §7.3)

Prefixo comum: `[acordar]` → digitar `senha` (admin **ou** usuário) →
`hold CFG 3s` (até o bipe).

| Função | Assinatura | Sufixo após o prefixo |
|--------|-----------|------------------------|
| Ativar travamento automático | `tranca_travamento_auto(true, senha)` | `OK` → `4` |
| Desativar travamento automático | `tranca_travamento_auto(false, senha)` | `OK` → `7` |
| Aumentar volume | `tranca_volume(+1, senha)` | tecla `3` → `OK` |
| Diminuir volume | `tranca_volume(-1, senha)` | tecla `6` → `OK` |

### 4.3. Cadastro de senhas — usa o botão de cadastro IO22 (manual §7.1)

Prefixo comum: `[cadastro]` → digitar `SA` → `OK`.
(Requer a **porta aberta**; a senha padrão de fábrica é `1234`.)

| Função | Assinatura | Sufixo após o prefixo |
|--------|-----------|------------------------|
| Alterar senha do administrador | `tranca_set_admin(nova)` | `0` → `nova` → `OK` → `nova` → `OK` |
| Cadastrar senha de usuário | `tranca_cadastrar_usuario(nova)` | `1` → `nova` → `OK` → `nova` → `OK` |
| Cadastrar senha de visitante (uso único) | `tranca_cadastrar_visitante(nova)` | `4` → `nova` → `OK` → `nova` → `OK` |

> Usuário e visitante têm **4 posições** cada, preenchidas por ordem de cadastro.
> Para cadastrar várias de uma vez, repetir o passo `nova → OK → nova → OK` antes
> do teclado apagar (na 4ª o teclado apaga sozinho).

### 4.4. Exclusão de senhas — botão de cadastro IO22 (manual §7.1)

Prefixo comum: `[cadastro]` → digitar `SA` → `OK`. (Porta aberta. Só usuário e
visitante podem ser apagados; admin só pode ser **alterado**.)

| Função | Assinatura | Sufixo após o prefixo |
|--------|-----------|------------------------|
| Apagar 1 senha de usuário | `tranca_apagar_usuario(pos)` | `3` → `pos` (1–4) → `OK` |
| Apagar 1 senha de visitante | `tranca_apagar_visitante(pos)` | `6` → `pos` (1–4) → `OK` |
| Apagar **todas** as senhas de usuário | `tranca_apagar_usuarios_todos()` | `3` → `hold CFG 5s` |
| Apagar **todas** as senhas de visitante | `tranca_apagar_visitantes_todos()` | `6` → `hold CFG 5s` |

## 5. Funções NÃO alcançáveis pela fiação atual (limitações)

Estas dependem do **botão de fechamento/abertura / manopla do lado interno**
(item 1/2 da unidade interna), que hoje **não está ligado** ao ESP:

- **8.3 Abrir pela unidade interna** (botão interno ou manopla).
- **8.5 Fechar/trancar pela unidade interna**.
- **8.6 Função "Não perturbe"** (segurar o botão interno por 3 s) — bloqueia a
  abertura pelo lado externo.

Também fora de alcance por serem físicas:

- **9.1 Reset de fábrica** — exige contato com a central Intelbras.
- **10 Acesso de emergência** — bateria 9 V nos terminais externos.

> **Opcional (fase futura):** ligar um GPIO livre do ESP ao botão interno de
> fechamento/abertura habilitaria 8.3 / 8.5 / 8.6 pela API. Fica registrado como
> ampliação de escopo.

## 5.1. Feedback real de estado — sensor de lingueta (IO21)

Descoberto um pino que fica em **nível ALTO quando a lingueta está totalmente
fechada** (porta trancada), ligado ao **IO21** (entrada). Com isso o firmware
**mede** o estado da porta em vez de apenas inferir:

- `bool tranca_esta_trancada(void)` — lê o IO21.
- Confirmar o resultado das operações: após `tranca_abrir()`, o IO21 deve cair;
  após `tranca_trancar()`, deve subir. Se não mudar no tempo esperado, a operação
  falhou (senha errada, teclado bloqueado, etc.) e a API pode reportar erro.
- Base para um evento/callback de "porta trancada/destrancada" e para expor o
  estado no console e, futuramente, por BLE/Wi-Fi.

## 6. Estado que o firmware precisa guardar (NVS)

Para operar sozinho/remotamente, o ESP precisa **conhecer as senhas** que vai
digitar (a tranca não expõe nada; a única forma de comandá-la é digitando):

- `senha_admin` — obrigatória para todos os fluxos de cadastro/exclusão.
- Senhas de usuário/visitante que o ESP for cadastrar/usar.
- Estado atual (trancada/destrancada) — agora **lido de verdade** pelo sensor de
  lingueta no IO21 (ver §5.1), não mais só inferido.

Guardar em **NVS** (namespace criptografado, de preferência). Nunca commitar
senhas no código.

## 7. Camada 3 — Transporte remoto (fase futura)

Expor a Camada 2 como comandos. Cada comando = 1 função da API.

- **Opção A — Bluetooth LE (GATT):** um serviço com uma característica de
  comando (write) recebendo `{ "cmd": "abrir", "senha": "..." }` e uma de
  notificação de status. Baixo consumo, casa com "abrir pelo celular".
- **Opção B — Wi-Fi:** servidor HTTP REST (`POST /abrir`, `POST /trancar`,
  `POST /cadastrar/usuario`…) e/ou MQTT para integração com automação
  residencial (Home Assistant).

Requisitos transversais: **autenticação** (token/pareamento), fila de comandos
(as sequências são bloqueantes e levam segundos), e log.

## 8. Feedback / confirmação

A tranca não devolve estado elétrico útil ao ESP, mas o **buzzer (pino `b`)**
emite padrões de bipe por evento (sucesso, erro, pilha fraca). Uma fase futura
pode **ler o pino `b`** (via GPIO, com divisor por causa dos >5 V) para
confirmar se cada operação teve sucesso, em vez de operar "às cegas".

Alarmes do manual úteis de reconhecer pelo buzzer:
- Pilhas fracas (3 bipes), tentativas malsucedidas (**5 erros → inativa 1 min**),
  lingueta bloqueada, arrombamento, alta temperatura.

> **Cuidado:** o item 11.5 suspende o teclado por 1 minuto após 5 senhas erradas
> consecutivas. A API deve tratar isso (não martelar senhas erradas) e, no
> futuro, detectar via buzzer.

## 9. Roadmap de implementação

1. [x] **Camada 1** — primitivas no componente `tranca` (`acordar_teclado`,
   `pulso_cadastro` no IO22, `hold_key`, `digitar`).
2. [x] **Camada 2** — todas as funções das seções 4.1–4.4.
3. [x] **Feedback real** — sensor de lingueta no IO21; `abrir`/`trancar` confirmam
   pelo sensor; mutex serializa botão + console (seção 5.1).
4. [x] **Console** — REPL pelo USB Serial JTAG expõe toda a API no monitor
   (`main/console_cmds.c`). Testar cada função com a **porta aberta**.
5. [ ] **NVS** para armazenar as senhas (seção 6).
6. [ ] **Transporte remoto** (BLE primeiro; Wi-Fi/MQTT depois) — seção 7.
7. [ ] **(Opcional)** Leitura do buzzer para confirmação (seção 8) e fiação do
   botão interno para 8.3/8.5/8.6 (seção 5).

## 10. Riscos e cuidados

- Testar **sempre com a porta aberta** (o manual exige isso para cadastro; evita
  se trancar para fora).
- Respeitar o limite de **5 tentativas** (§11.5) e o timeout de 20 s do teclado.
- Segurar CFG por 3 s vs 5 s são funções diferentes — cronometrar com precisão.
- IO22 (cadastro) e IO23 (tamper) dirigidos em 3.3 V; conferir que não há curto
  contra os níveis reais da tranca (resistor série ~1k recomendado).
