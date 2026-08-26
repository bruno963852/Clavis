# Tranca FR10 + ESP32-C6 — Controle e automação

Firmware ESP-IDF que **controla e configura** a fechadura Intelbras FR10 através
de um ESP32-C6 ligado ao conector interno do teclado. O ESP fica em paralelo com
o teclado físico e simula o pressionar das teclas (e a chave de tampa/tamper),
então a tranca continua funcionando **normalmente pelo teclado** e passa a
funcionar também de **forma remota / automatizada** pelo ESP.

Ou seja: nada do uso original se perde. Você ainda digita a senha na porta como
sempre; o ESP apenas acrescenta um segundo caminho de comando por cima disso.

## Como funciona

O ESP mantém todos os pinos da matriz em **entrada de alta impedância** no
repouso — nesse estado ele é invisível para a tranca e o teclado físico opera
sem interferência. Para "apertar" uma tecla `(linha, coluna)`, ele transforma a
linha em saída e faz ela **espelhar o nível da coluna**, reproduzindo exatamente
o curto que a tecla física faria. Terminada a tecla, o pino volta a entrada.

A chave de tampa (**tamper**) também é dirigida pelo ESP (`HIGH` = tampa aberta,
`LOW` = tampa fechada), dirigida em 3.3 V para não expor o GPIO aos ~3.86 V reais
da tampa aberta. Isso permite ao ESP replicar a sequência completa que um usuário
faria: abrir a tampa → digitar → fechar a tampa.

Sequências implementadas (ver [main.c](../main/main.c)):

- **ABRIR** — tampa aberta → digita a senha (`1234` + `OK`) → tampa fechada.
- **FECHAR** — tampa aberta → tecla `CFG` → tampa fechada.

O acionamento atual é por um botão físico no `IO9` (cada aperto alterna entre
abrir e fechar). Esse botão é o gancho para os próximos gatilhos remotos
(Bluetooth/Wi-Fi — ver [Próximos passos](#próximos-passos)).

## Layout do teclado (confirmado)

Matriz 3×4, mapeada e confirmada pelo firmware (detalhes e tensões em
[HARDWARE.md](HARDWARE.md)):

```
              col 3         col a         col 4
lin 6         [  1  ]       [  2  ]       [  3  ]
lin e         [  4  ]       [  5  ]       [  6  ]
lin 5         [  7  ]       [  8  ]       [  9  ]
lin f         [  OK ]       [  0  ]       [ CFG ]
```

`OK` = confirmar/enter, `CFG` = configuração/menu (posições do `*` e `#` num
teclado telefônico comum).

## Fiação (conector da tranca → ESP32-C6 Super Mini)

| Pino tranca | Função | GPIO | Pino tranca | Função | GPIO |
|-------------|--------|------|-------------|--------|------|
| `1` | GND    | GND  | `a` | Coluna | IO20 |
| `3` | Coluna | IO16 | `e` | Linha  | IO1  |
| `4` | Coluna | IO17 | `f` | Linha  | IO2  |
| `5` | Linha  | IO18 | tamper (simulado) | Saída | IO23 |
| `6` | Linha  | IO19 | botão de cadastro | Saída (pulso) | IO22 |
| —   | —      | —    | sensor de lingueta | Entrada (ALTO=trancada) | IO21 |
| —   | —      | —    | botão de comando | Entrada (ativo-baixo) | IO9 |

Alimentação: rail `d` (~5.86 V) → pino `5V` da Super Mini. Compartilhar **GND**
(pino `1`) entre a tranca e o ESP é obrigatório. Todos os detalhes elétricos,
tensões medidas e avisos estão em [HARDWARE.md](HARDWARE.md).

> ⚠️ **Nunca** ligue os rails de 5–6 V (`c`/`d`) em `3V3` ou em GPIOs (máx
> 3.3 V → queima o chip). O tamper real chega a ~3.86 V com a tampa aberta —
> por isso ele é *simulado* pelo ESP, não lido direto.

## Configuração da senha

A senha de abertura fica no array `SENHA` em [main.c](../main/main.c) (atualmente
`1,2,3,4,OK`). Edite-a como pares `(linha, coluna)` conforme o layout acima.

## Pré-requisitos

- ESP-IDF instalado e ambiente ativado (`. $HOME/esp/esp-idf/export.sh` ou
  equivalente).
- ESP32-C6 Super Mini ligada por USB.

## Build / flash / monitor

```bash
idf.py set-target esp32c6        # só na primeira vez
idf.py build
idf.py -p /dev/ttyACM0 flash monitor   # ajuste a porta (ttyACM0/ttyUSB0)
```

Para sair do monitor: `Ctrl+]`.

## Console de comandos (no monitor)

O firmware sobe um REPL pelo **USB Serial JTAG** — os comandos são digitados
dentro do próprio `idf.py monitor`. Digite `help` para a lista completa.
Principais:

```
estado                 # porta trancada/destrancada (lê o sensor IO21)
abrir [senha]          # abre (senha opcional, default 1234)
trancar                # tranca
abrir-sil <senha>      # abertura silenciosa
abrir-anti <senha>     # abertura com dígitos aleatórios
travauto <on|off> <senha>
volume <+N|-N>
admin-senha <senha>    # informa ao firmware a senha atual do admin
admin-set <nova>       # altera a senha do admin      (porta aberta)
user-add <senha> | visit-add <senha>                  (porta aberta)
user-del <1-4> | visit-del <1-4>                      (porta aberta)
user-del-all | visit-del-all                          (porta aberta)
```

`abrir`/`trancar` confirmam o resultado pelo **sensor de lingueta (IO21)**:
imprimem `CONFIRMADO` ou `FALHOU`. As operações são serializadas por mutex, então
o botão físico e o console nunca colidem.

> O console é o mesmo canal do monitor. Como os comandos ficam visíveis no
> terminal, a senha digitada aparece na tela — adequado para bancada, não para
> produção.

O console pode ser **desligado em tempo de compilação** (por segurança, em
builds de produção) via `idf.py menuconfig` → **Tranca FR10** → *Habilitar
console de comandos* (`CONFIG_TRANCA_CONSOLE_ENABLED`, default habilitado). Com
ele desligado, o firmware não sobe o REPL e ninguém com acesso à USB abre ou
reconfigura a fechadura pelo terminal — o botão físico e a API em código
continuam funcionando.

## Próximos passos

- [x] Mapear a matriz e confirmar cada tecla.
- [x] Injetar teclas e a chave de tampa pelo ESP (abrir/fechar).
- [x] Acionamento por botão físico (alterna abrir/fechar).
- [x] Feedback real de estado pelo sensor de lingueta (IO21).
- [x] Console de comandos no monitor (todas as funções da API).
- [ ] Gatilho remoto por **Bluetooth** (abrir/fechar pelo celular).
- [ ] Gatilho remoto por **Wi-Fi** (API HTTP / MQTT / integração com casa).
- [ ] Mover as senhas para **NVS** (configuráveis sem recompilar).
- [ ] Realimentar o estado do buzzer (`b`) para detectar erros/alarmes.
