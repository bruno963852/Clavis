# Tranca Intelbras FR10 — ESP32 Man-in-the-Middle

Projeto DIY/educacional para modificar a **própria fechadura** e habilitar
abertura via Bluetooth através de um ESP32 conectado ao conector interno do
teclado.

## Conector do teclado (12 pinos)

O conector recebe o cabo que vem da parte externa da tranca (onde fica o
teclado). Possui 12 pinos em duas fileiras:

```
  Fileira de cima:   1   2   3   4   5   6
  Fileira de baixo:  c   b   a   f   e   d
```

## Matriz do teclado

Inferida por continuidade e **confirmada pela medição de tensão** (ver seção
abaixo): as linhas ficam em ~3.23 V (pull-up) e as colunas em 0 V no repouso.

| Função  | Pinos (ordem)              | Tensão em repouso |
|---------|----------------------------|-------------------|
| Colunas | `3`, `a`, `4` (esq → dir)  | 0 V               |
| Linhas  | `6`, `e`, `5`, `f` (cima → baixo) | ~3.23 V     |

Matriz **3×4** = 12 teclas, consistente com teclado telefônico padrão
(1-9, *, 0, #).

```
              col 3         col a         col 4
             (IO16)        (IO20)        (IO17)
lin 6 (IO19)  [  1  ]       [  2  ]       [  3  ]
lin e (IO1)   [  4  ]       [  5  ]       [  6  ]
lin 5 (IO18)  [  7  ]       [  8  ]       [  9  ]
lin f (IO2)   [  ✅ ]       [  0  ]       [  ⚙️ ]
```

Teclas especiais da FR10: `✅` = confirmar/enter, `⚙️` = configuração/menu
(no lugar do `*` e `#` de um teclado telefônico comum).

> **CONFIRMADO** (2026-08-25) pelo firmware decodificador: as 12 teclas foram
> lidas e bateram 100% com este layout. Mecanismo: colunas em 0 no repouso,
> pulsadas para 1 na varredura; com tecla pressionada a linha acompanha o nível
> da coluna da tecla — a correlação linha×coluna nos pulsos identifica a tecla.

## Tensões medidas (em relação ao GND)

Teclado ligado, em repouso, salvo indicação em contrário:

| Pino | Tensão | Interpretação |
|------|--------|---------------|
| `1`  | 0 V    | **GND** (confirmado por continuidade) |
| `2`  | 0 V (tampa fechada) / 3.86 V (tampa aberta) | **Tamper switch** do teclado |
| `3`  | 0 V    | Coluna da matriz |
| `4`  | 0 V    | Coluna da matriz |
| `5`  | 3.23 V | Linha da matriz |
| `6`  | 3.23 V | Linha da matriz |
| `a`  | 0 V    | Coluna da matriz |
| `b`  | 0 V; pulso >5 V ao abrir a tampa | Provável **buzzer/piezo** |
| `c`  | 6.2 V (cai um pouco ao abrir a tampa) | **Alimentação principal (VCC ~6 V)** |
| `d`  | 5.86 V | **Alimentação secundária (~5.9 V)** |
| `e`  | 3.24 V | Linha da matriz |
| `f`  | 3.23 V | Linha da matriz |

### Conclusões desta rodada

- **Matriz confirmada:** as 4 linhas (`6`, `e`, `5`, `f`) estão todas em ~3.23 V
  (pull-up) e as 3 colunas (`3`, `a`, `4`) em 0 V — exatamente o padrão de uma
  matriz varrida, coerente com o teste de continuidade.
- **`2` = tamper:** sobe para 3.86 V quando a tampa do teclado é aberta —
  detecção de violação. Bom saber para não disparar alarme durante a montagem.
- **`b` = buzzer:** repouso em 0 V, pulso >5 V num evento (abrir a tampa).
- **`c` e `d` = alimentação** (~6 V e ~5.9 V). `c` cai sob carga → rail principal.
- **`1` = GND** (confirmado por continuidade).

## Alimentação do ESP32 (ESP32-C6 Super Mini)

A placa usada é uma **ESP32-C6 Super Mini**. O pino `5V` dela aceita entrada de
**3.3 V a 6 V** (entrada do LDO de bordo, em paralelo com o VBUS do USB).

- Alimentar pelo rail **`d` (5.86 V) → pino `5V`**: OK, dentro da faixa (mas
  perto do teto).
- Rail **`c` (6.2 V)**: **acima do limite de 6 V do LDO** — não usar direto;
  se quiser usar `c`, colocar um step-down (buck) para 5 V.
- **Nunca** ligar 5–6 V no pino `3V3` ou em GPIOs (máx 3.3 V → queima o chip).
- Compartilhar **GND** (pino `1`) entre tranca e ESP32 — obrigatório.
- Ao gravar via USB, não ligar USB + alimentação externa juntos sem diodo de
  proteção (Schottky em série).
- Os rails foram medidos sem carga; o ESP32-C6 com rádio puxa picos >300 mA.
  Medir `d` com o ESP ligado/rádio ativo para ver se a tensão afunda; se a fonte
  da tranca não aguentar, alimentar o ESP por fonte própria e compartilhar só o
  GND.

## Ligações ESP32-C6 Super Mini ↔ conector da tranca

Mapa de fiação atual:

| Pino tranca | Função | GPIO ESP32-C6 | Obs |
|-------------|--------|---------------|-----|
| `1` | GND    | GND         | —   |
| `2` | Tamper | (não ligado) | desconectado (3.86 V > máx do GPIO) |
| `3` | Coluna | IO16        | U0TXD (UART0) |
| `4` | Coluna | IO17        | U0RXD (UART0) |
| `5` | Linha  | IO18        | ok  |
| `6` | Linha  | IO19        | ok  |
| `a` | Coluna | IO20        | ok  |
| `e` | Linha  | IO1         | ok  |
| `f` | Linha  | IO2         | ok  |

Sinais de controle adicionados pelo ESP (não fazem parte da matriz):

| Sinal | Função | GPIO ESP32-C6 | Obs |
|-------|--------|---------------|-----|
| Tamper/tampa do teclado (simulado) | Acorda/acende o teclado | IO23 | saída, dirigido em 3.3 V (resistor série ~1k). **Obrigatório para qualquer digitação** (ver Notas) |
| Botão de cadastro (compartimento de pilhas) | Entra em modo de cadastro / acende o teclado | IO22 | saída (pulso) simula o aperto |
| **Sensor de lingueta (feedback real)** | **Nível ALTO quando a lingueta está totalmente fechada (porta trancada)** | **IO21** | **entrada**; permite detectar trancada × destrancada |
| Botão físico de comando (protótipo) | Aciona abrir/fechar | IO9 | entrada, ativo em baixo |

Alimentação: rail `d` (5.86 V) → pino `5V` da Super Mini (ver seção acima).

**Notas:**
- Nenhum pino de strapping do C6 (GPIO4,5,8,9,15) é usado — bom. O IO15 (LED de
  status desta placa) também está livre.
- `3`→IO16 e `4`→IO17 são o **UART0** (U0TXD/U0RXD) do chip. Como o console vai
  pelo USB nativo (GPIO12/13), costuma funcionar; mas o ROM usa esse UART no
  boot. Se a coluna nesses pinos ficar instável, trocar para outro GPIO livre.
- **IO23 (tamper/tampa) é OBRIGATÓRIO para a FR10 aceitar teclas** — confirmado
  na bancada (2026-09-05). Com IO23 desligado, o `acordar_teclado()` não desperta
  a fechadura e as teclas injetadas são aceitas só de forma intermitente (sintoma
  típico: `abrir` falha na 1ª tentativa e vai na 2ª). Vale para **todos** os
  fluxos (abrir/trancar/cadastro), não só cadastro. Se as digitações ficarem
  instáveis, o 1º suspeito é a fiação do IO23 (não a alimentação).
- **Tamper de ENTRADA (pino 2) está desconectado.** Para religar, usar resistor
  em série (~1k–10k) por causa dos 3.86 V. (Não confundir com o IO23, que é a
  SAÍDA que simula a tampa.)
- Header da Super Mini expõe GPIO 0,1,2,3,4,5,6,7,8,9,12,13,14,15,18,19,20,21,
  22,23. (Confirmar no silk da sua placa se IO16/IO17 estão presentes — variam
  entre versões.)

## Próximos passos

- [x] Medir tensão em cada pino para distinguir linhas de colunas.
- [x] Confirmar `1` como GND por continuidade.
- [ ] Confirmar a associação de cada tecla individual por continuidade.
- [ ] Verificar qual família é varrida (colunas dirigidas x linhas lidas) com
      osciloscópio/lógica, para saber onde e como injetar.
- [ ] Definir o ponto de injeção do ESP32 na matriz (curto linha↔coluna).

## Caracterização da varredura para o sniffing (a preencher — fase B1)

O firmware tem o comando de console **`sniff-cap [seg]`** que captura as bordas
cruas de todas as colunas/linhas e despeja `(gpio, nível, tempo_us)`. Rodar com
o ESP ocioso, digitar teclas conhecidas no teclado físico e colar os achados
aqui: taxa de varredura, largura do pulso de coluna, e a polaridade real de
"linha acompanha a coluda da tecla" (o decodificador em `lock_keyboard_controller.c`
assume o modelo verbal desta doc — ajustar `SNIFF_DEDUP_MS` e a lógica de
identificação de coluna conforme o que a captura mostrar). Só depois disso ligar
`CONFIG_TRANCA_MATRIX_SNIFF`.
