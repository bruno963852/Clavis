/*
 * lock_keyboard_controller.c - controle do teclado fisico da FR10.
 *
 * Mecanica das teclas ("mirror"): para apertar a tecla (linha, coluna), a linha
 * vira SAIDA e passa a acompanhar o nivel da coluna - exatamente o curto que a
 * tecla fisica faz. O acompanhamento e feito por INTERRUPCAO de borda na coluna
 * (latencia de poucos us, sem busy-wait); a duracao do toque e um timer one-shot
 * do FreeRTOS que notifica a task. Fora da injecao, tudo fica em ENTRADA
 * (passivo), entao o teclado fisico continua funcionando normalmente.
 *
 * Mapa (conector -> GPIO) na ESP32-S3 Super Mini: GND=1
 *   colunas: 3->IO4    a->IO5    4->IO6
 *   linhas : 6->IO7    e->IO8    5->IO9    f->IO10
 *   tamper/tampa do teclado -> IO13   (acorda o teclado; pino 2, com divisor)
 *   botao de cadastro       -> IO12   (modo cadastro; tambem acende o teclado)
 * (Na ESP32-C6 anterior: colunas IO16/IO20/IO17, linhas IO19/IO1/IO18/IO2,
 *  tamper IO23, cadastro IO22. O S3 nao tem GPIO22-25, por isso a repinagem.)
 *
 * Por que estes GPIOs: todos < 32 (o espelhamento por ISR usa GPIO_IN_REG /
 * GPIO_OUT_W1TS_REG de 32 bits, sem os registradores *1 dos pinos altos);
 * nenhum e strapping do S3 (0, 3, 45, 46); 19/20 sao o USB nativo (console);
 * 2 e 3 ficam reservados ao ADC1 para ler o buzzer no futuro.
 *
 * ATENCAO ELETRICA: IO13 e IO12 sao dirigidos em 3.3 V. O pino 2 da tranca
 * chega a 3.86 V com a tampa aberta, entao o tamper vai por divisor de tensao
 * (o resistor de cima, ~1k, faz o papel do serie quando o ESP dirige o pino).
 * Garanta que nao ha curto contra os niveis reais da tranca. Teste SEMPRE com
 * a porta ABERTA.
 */

#include "lock_keyboard_controller.h"
#include "tranca.h"   /* tranca_tempo_get */
#include "lock_events.h"
#include "sdkconfig.h"

#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "freertos/queue.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "soc/soc.h"
#include "soc/gpio_reg.h"

/* --- Matriz --- */
#define G_COL3 4
#define G_COLA 5
#define G_COL4 6
#define G_ROW6 7
#define G_ROWE 8
#define G_ROW5 9
#define G_ROWF 10

static const int COL_GPIO[3] = { G_COL3, G_COLA, G_COL4 };
static const int ROW_GPIO[4] = { G_ROW6, G_ROWE, G_ROW5, G_ROWF };

/* Teclado (linha x coluna) - CONFIRMADO. OK = ✓ (confirmar), CFG = ⚙️ (menu) */
static const char *KEYMAP[4][3] = {
    { "1",  "2", "3"   },   /* linha 6 */
    { "4",  "5", "6"   },   /* linha e */
    { "7",  "8", "9"   },   /* linha 5 */
    { "OK", "0", "CFG" },   /* linha f */
};

/* --- Pinos de controle --- */
#define GPIO_TAMPER   13    /* tamper/tampa do teclado (saida; divisor)  */
#define GPIO_CADASTRO 12    /* botao de cadastro (saida, pulso)          */

#define TAMPER_ABERTA   1   /* nivel para "tampa aberta" (teclado aceso) */
#define TAMPER_FECHADA  0   /* nivel para "tampa fechada"                */
#define CADASTRO_ATIVO  0   /* nivel que simula o botao pressionado *    */
/* * ajuste conforme a eletrica do botao: aqui assume-se que apertar = puxar a
 *   linha para GND. No repouso o pino fica em alta impedancia (entrada).      */

/* --- Tempos do teclado ---
 * Ajustaveis em runtime (defaults em lock_params.c). */
#define KEY_PRESS_MS         tranca_tempo_get(TRANCA_TEMPO_KEY_PRESS)
#define KEY_GAP_MS           tranca_tempo_get(TRANCA_TEMPO_KEY_GAP)
#define WAKE_SETTLE_MS       tranca_tempo_get(TRANCA_TEMPO_WAKE_SETTLE)
#define CADASTRO_PULSE_MS    tranca_tempo_get(TRANCA_TEMPO_CAD_PULSE)
#define CADASTRO_SETTLE_MS   tranca_tempo_get(TRANCA_TEMPO_CAD_SETTLE)

/* Uma tecla como par (linha, coluna). */
typedef struct { int r, c; } tecla_t;

static const tecla_t TECLA_OK  = { 3, 0 };   /* ✓  = linha f x col 3 */
static const tecla_t TECLA_CFG = { 3, 2 };   /* ⚙️ = linha f x col 4 */

/* --- Espelhamento por interrupcao --- */
static TimerHandle_t          s_key_timer;         /* one-shot: fim do toque  */
static volatile TaskHandle_t  s_key_waiter;        /* quem espera o timer     */
static volatile uint32_t      s_mirror_row_mask;   /* linha dirigida          */
static volatile uint32_t      s_mirror_col_mask;   /* coluna observada        */

/* Tempo desde o boot em segundos, so para os logs. */
static inline double t_now(void) { return esp_timer_get_time() / 1e6; }

/* ===================================================================== */
/*  Arbitragem usuario fisico x ESP                                       */
/* ===================================================================== */

#ifndef CONFIG_TRANCA_COOLDOWN_MS
#define CONFIG_TRANCA_COOLDOWN_MS 5000
#endif

/* Bloqueio PURAMENTE por deadline: kbd_ocupado() = (agora < s_bloqueio_ate_us).
 * Nao ha booleano de bloqueio para ficar "preso" - o bloqueio expira sozinho
 * pelo tempo. Cada atividade so empurra o deadline (a ISR de sniff pode fazer
 * isso centenas de vezes/s - operacao barata, sem tocar na fila do timer). O
 * timer periodico serve APENAS para emitir o evento FIM quando o deadline passa.
 * s_arb_mux protege a leitura/escrita do int64 contra leitura rasgada por ISR. */
#define ARB_CHECK_MS 300   /* intervalo do timer periodico que detecta o FIM    */

static portMUX_TYPE    s_arb_mux = portMUX_INITIALIZER_UNLOCKED;
static bool            s_usuario_ativo; /* emitiu USUARIO_INICIO (limpo no FIM); so task */
static volatile bool   s_esp_atuando;   /* ESP no meio de uma sequencia op_*          */
static volatile bool   s_colisao;       /* usuario mexeu DURANTE injecao do ESP        */
static int64_t         s_bloqueio_ate_us;/* instante-limite do bloqueio (deadline)     */
static TimerHandle_t   s_cooldown_timer; /* periodico: detecta o fim do deadline        */

bool kbd_ocupado(void)
{
    int64_t ate;
    taskENTER_CRITICAL(&s_arb_mux);
    ate = s_bloqueio_ate_us;
    taskEXIT_CRITICAL(&s_arb_mux);
    return esp_timer_get_time() < ate;
}

bool kbd_esp_atuando(void) { return s_esp_atuando; }
bool kbd_colisao(void)     { return s_colisao; }
void kbd_colisao_reset(void) { s_colisao = false; }

void kbd_esp_inicio(void) { s_esp_atuando = true; }
void kbd_esp_fim(void)    { s_esp_atuando = false; }

/* Empurra o deadline COOLDOWN_MS a frente (monotonico: so avanca). Chamavel de
 * task (helper abaixo) e de ISR (variante _isr). */
static void bloqueio_empurrar(int64_t agora)
{
    int64_t ate = agora + (int64_t)CONFIG_TRANCA_COOLDOWN_MS * 1000;
    taskENTER_CRITICAL(&s_arb_mux);
    if (ate > s_bloqueio_ate_us) s_bloqueio_ate_us = ate;
    taskEXIT_CRITICAL(&s_arb_mux);
}

/* Timer PERIODICO: enquanto houver atividade recente o deadline vai sendo
 * empurrado; quando ele passa, emite FIM e para o timer. Nao "libera" nada -
 * o bloqueio ja expirou por tempo (kbd_ocupado le o deadline direto). */
static void cooldown_cb(TimerHandle_t t)
{
    int64_t ate;
    taskENTER_CRITICAL(&s_arb_mux);
    ate = s_bloqueio_ate_us;
    taskEXIT_CRITICAL(&s_arb_mux);
    if (esp_timer_get_time() < ate) return;   /* ainda em atividade ou na guarda */

    s_usuario_ativo = false;
    xTimerStop(t, 0);
    printf("[%8.3f] [arbitro] usuario liberou o teclado (fim do cooldown)\n", t_now());
    tranca_emitir(TRANCA_EV_USUARIO_FIM, TRANCA_ORIG_TECLADO, 0);
}

/* Registra atividade fisica do usuario (contexto de TASK - sensor ou task sniff).
 * Empurra o deadline e, na 1a vez do burst, dispara o timer periodico (que
 * emitira o FIM) e emite USUARIO_INICIO. */
void kbd_usuario_atividade(tranca_origem_t origem)
{
    bloqueio_empurrar(esp_timer_get_time());

    bool primeiro;
    taskENTER_CRITICAL(&s_arb_mux);
    primeiro = !s_usuario_ativo;
    s_usuario_ativo = true;
    taskEXIT_CRITICAL(&s_arb_mux);

    if (primeiro) {
        if (s_cooldown_timer) {
            xTimerChangePeriod(s_cooldown_timer, pdMS_TO_TICKS(ARB_CHECK_MS), portMAX_DELAY);
            xTimerStart(s_cooldown_timer, portMAX_DELAY);
        }
        printf("[%8.3f] [arbitro] usuario operando o teclado - API bloqueada\n", t_now());
        tranca_emitir(TRANCA_EV_USUARIO_INICIO, origem, 0);
    }
}

/* Copia o nivel atual da coluna para a linha (nucleo do espelhamento).
 * Chamada pela ISR a cada borda da coluna - poucos ciclos de CPU. */
static void IRAM_ATTR mirror_apply(void)
{
    if (REG_READ(GPIO_IN_REG) & s_mirror_col_mask)
        REG_WRITE(GPIO_OUT_W1TS_REG, s_mirror_row_mask);
    else
        REG_WRITE(GPIO_OUT_W1TC_REG, s_mirror_row_mask);
}

/* ISR de borda da coluna observada: so reaplica o espelhamento. */
static void IRAM_ATTR mirror_isr(void *arg) { mirror_apply(); }

/* Timer one-shot: fim da duracao do toque -> acorda a task que segura a tecla. */
static void key_timer_cb(TimerHandle_t t)
{
    TaskHandle_t w = s_key_waiter;
    if (w) xTaskNotifyGive(w);
}

/* ===================================================================== */
/*  Sniffing da matriz (fase B)                                           */
/* ===================================================================== */

#ifndef CONFIG_TRANCA_MATRIX_SNIFF
#define CONFIG_TRANCA_MATRIX_SNIFF 0
#endif

/* Modelo de decodificacao (HARDWARE.md): a FR10 dirige as COLUNAS (pulsa 0->1 na
 * varredura) e le as LINHAS (repouso alto, pull-up). Numa tecla pressionada, a
 * LINHA acompanha o nivel da COLUNA daquela tecla. Estrategia: ISR de borda nas
 * LINHAS (so mexem quando ha tecla pressionada -> baixo custo em repouso); na
 * borda, le as colunas e a que estiver ALTA identifica a coluna da tecla.
 * ATENCAO: polaridade e limiares abaixo sao o modelo documentado e devem ser
 * VALIDADOS/ajustados com a captura B1 (kbd_captura) antes de confiar. */

/* mesma tecla dentro desta janela = mesmo aperto (dedup). Ajustar apos B1. */
#define SNIFF_DEDUP_MS 300

#if CONFIG_TRANCA_MATRIX_SNIFF

typedef struct { int8_t row; int8_t col; } sniff_hit_t;
static QueueHandle_t s_sniff_q;
static bool          s_sniff_armado;

/* ISR de borda de uma LINHA. arg = indice da linha. Minima (IRAM). */
static void IRAM_ATTR sniff_row_isr(void *arg)
{
    int row = (int)arg;
    if (s_esp_atuando) {           /* usuario mexeu durante injecao do ESP */
        s_colisao = true;
        return;                    /* nao decodifica: estado da matriz e do ESP */
    }
    /* bloqueio PREEMPTIVO imediato: empurra o deadline (kbd_ocupado le direto).
     * Nada de booleano que possa ficar preso se a fila abaixo encher. */
    int64_t ate = esp_timer_get_time() + (int64_t)CONFIG_TRANCA_COOLDOWN_MS * 1000;
    portENTER_CRITICAL_ISR(&s_arb_mux);
    if (ate > s_bloqueio_ate_us) s_bloqueio_ate_us = ate;
    portEXIT_CRITICAL_ISR(&s_arb_mux);

    uint32_t in = REG_READ(GPIO_IN_REG);
    int col = -1;
    for (int i = 0; i < 3; i++)
        if (in & (1u << COL_GPIO[i])) { col = i; break; }

    sniff_hit_t h = { (int8_t)row, (int8_t)col };
    BaseType_t hp = pdFALSE;
    xQueueSendFromISR(s_sniff_q, &h, &hp);
    portYIELD_FROM_ISR(hp);
}

/* Task "sniff": recebe as bordas cruas, contabiliza atividade do usuario
 * (arma cooldown + bloqueio), deduplica e emite a tecla decodificada. */
static void sniff_task(void *arg)
{
    sniff_hit_t h;
    int last_r = -1, last_c = -1;
    int64_t last_t = 0;
    for (;;) {
        xQueueReceive(s_sniff_q, &h, portMAX_DELAY);
        kbd_usuario_atividade(TRANCA_ORIG_TECLADO);   /* contexto de task */
        if (h.col < 0) continue;                      /* coluna nao resolvida */

        int64_t now = esp_timer_get_time();
        bool repetida = (h.row == last_r && h.col == last_c &&
                         (now - last_t) < (int64_t)SNIFF_DEDUP_MS * 1000);
        last_r = h.row; last_c = h.col; last_t = now;
        if (repetida) continue;

        const char *tecla = KEYMAP[h.row][h.col];
        printf("[%8.3f] [sniff] tecla fisica '%s' (linha %d x col %d)\n",
               t_now(), tecla, h.row, h.col);
        /* detalhe = row*3+col; a decodificacao de SEQUENCIA e o casamento por
         * hash (senha de visitante) entram na fase C */
        tranca_emitir(TRANCA_EV_TECLA, TRANCA_ORIG_TECLADO, h.row * 3 + h.col);
    }
}

/* Arma a ISR de sniff nas 4 linhas (repouso). */
static void sniff_arm(void)
{
    for (int r = 0; r < 4; r++) {
        gpio_isr_handler_add(ROW_GPIO[r], sniff_row_isr, (void *)r);
        gpio_set_intr_type(ROW_GPIO[r], GPIO_INTR_ANYEDGE);
    }
    s_sniff_armado = true;
}

/* Suspende/retoma o sniff de UMA linha durante a injecao (a linha dirigida como
 * saida se auto-dispararia). As outras linhas seguem armadas -> detectam colisao. */
static void sniff_row_suspend(int row)
{
    if (!s_sniff_armado) return;
    gpio_set_intr_type(ROW_GPIO[row], GPIO_INTR_DISABLE);
    gpio_isr_handler_remove(ROW_GPIO[row]);
}
static void sniff_row_resume(int row)
{
    if (!s_sniff_armado) return;
    gpio_isr_handler_add(ROW_GPIO[row], sniff_row_isr, (void *)row);
    gpio_set_intr_type(ROW_GPIO[row], GPIO_INTR_ANYEDGE);
}

static void sniff_init(void)
{
    s_sniff_q = xQueueCreate(32, sizeof(sniff_hit_t));
    assert(s_sniff_q != NULL);
    BaseType_t r = xTaskCreate(sniff_task, "sniff", 3072, NULL, 6, NULL);
    assert(r == pdPASS);
    sniff_arm();
    printf("[kbd] sniff da matriz ARMADO (fase B - modelo a validar com sniff-cap)\n");
}

#else  /* sniff desligado: injecao intocada, sem custo */
static inline void sniff_row_suspend(int row) { (void)row; }
static inline void sniff_row_resume(int row)  { (void)row; }
#endif  /* CONFIG_TRANCA_MATRIX_SNIFF */

/* Pressiona/segura uma tecla por 'ms'.
 * A linha vira saida e ACOMPANHA a coluna por interrupcao de borda - o
 * espelhamento nao tem janelas (o bug antigo: ceder CPU congelava a linha por
 * ~10 ms e a varredura do teclado lia o hold como tecla solta). A task fica
 * BLOQUEADA (zero CPU) ate o timer one-shot notificar o fim do toque. */
static void press_key(tecla_t k, uint32_t ms)
{
    if (s_colisao) return;   /* colisao ja detectada: nao injeta mais (aborta) */

    const int rgpio = ROW_GPIO[k.r];
    const int cgpio = COL_GPIO[k.c];

    printf("[%8.3f]   tecla '%s'  (linha IO%d x coluna IO%d)  %ums\n",
           t_now(), KEYMAP[k.r][k.c], rgpio, cgpio, (unsigned)ms);

    s_mirror_row_mask = 1u << rgpio;
    s_mirror_col_mask = 1u << cgpio;

    sniff_row_suspend(k.r);   /* a linha vira saida: desarma seu sniff p/ nao autodisparar */

    /* nivel inicial ANTES de virar saida, para nao injetar glitch */
    gpio_set_level(rgpio, gpio_get_level(cgpio));
    gpio_set_direction(rgpio, GPIO_MODE_OUTPUT);

    gpio_isr_handler_add(cgpio, mirror_isr, NULL);
    gpio_set_intr_type(cgpio, GPIO_INTR_ANYEDGE);
    mirror_apply();   /* ressincroniza borda perdida entre o set_level e o add */

    ulTaskNotifyTake(pdTRUE, 0);                 /* drena notificacao velha */
    s_key_waiter = xTaskGetCurrentTaskHandle();
    TickType_t ticks = pdMS_TO_TICKS(ms);
    xTimerChangePeriod(s_key_timer, ticks ? ticks : 1, portMAX_DELAY);
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);     /* dorme ate o fim do toque */
    s_key_waiter = NULL;

    gpio_set_intr_type(cgpio, GPIO_INTR_DISABLE);
    gpio_isr_handler_remove(cgpio);
    gpio_set_direction(rgpio, GPIO_MODE_INPUT);  /* solta a tecla */

    sniff_row_resume(k.r);    /* linha de volta a entrada: rearma o sniff dela */
}

/* Intervalo entre teclas (pacing): a varredura da tranca precisa ver a tecla
 * SOLTA entre dois toques para nao emendar as digitacoes. */
static void key_gap(void) { vTaskDelay(pdMS_TO_TICKS(KEY_GAP_MS)); }

/* Toque curto nas teclas especiais, ja com o intervalo padrao apos o toque. */
void kbd_press_ok(void)  { press_key(TECLA_OK,  KEY_PRESS_MS); key_gap(); }
void kbd_press_cfg(void) { press_key(TECLA_CFG, KEY_PRESS_MS); key_gap(); }

/* Segura ⚙️ por 'ms' (holds de 3 s / 5 s do manual - com folga, ver
 * lock_params.c): o mesmo press_key, so com duracao longa. */
void kbd_hold_cfg(uint32_t ms) { press_key(TECLA_CFG, ms); key_gap(); }

/* Localiza a tecla de um digito '0'..'9' no KEYMAP. Retorna true se achou. */
static bool find_digit(char ch, tecla_t *out)
{
    char s[2] = { ch, 0 };
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 3; c++)
            if (strcmp(KEYMAP[r][c], s) == 0) { out->r = r; out->c = c; return true; }
    return false;
}

/* Digita uma sequencia de digitos '0'..'9', um toque + intervalo por digito.
 * Caracteres que nao sao digitos sao ignorados em silencio. */
void kbd_digitar(const char *seq)
{
    for (const char *p = seq; *p; p++) {
        tecla_t k;
        if (find_digit(*p, &k)) {
            press_key(k, KEY_PRESS_MS);
            key_gap();
        }
    }
}

/* Acorda o teclado (simula subir a tampa do teclado). */
void kbd_acordar(void)
{
    gpio_set_level(GPIO_TAMPER, TAMPER_ABERTA);
    printf("[%8.3f] acordar teclado (tamper=%d)\n", t_now(), TAMPER_ABERTA);
    vTaskDelay(pdMS_TO_TICKS(WAKE_SETTLE_MS));
}

/* Dorme o teclado (simula fechar a tampa). Sem settle: nada depende de o
 * teclado estar dormindo "assentado". */
void kbd_dormir(void)
{
    gpio_set_level(GPIO_TAMPER, TAMPER_FECHADA);
    printf("[%8.3f] dormir teclado (tamper=%d)\n", t_now(), TAMPER_FECHADA);
}

/* Aperta o botao de cadastro (toggle: 1o aperto ENTRA no modo cadastro, 2o SAI).
 * Repouso = alta impedancia (entrada); pressionado = saida em CADASTRO_ATIVO. */
void kbd_toggle_cadastro(const char *acao)
{
    printf("[%8.3f] botao de cadastro - %s (pulso %ums)\n",
           t_now(), acao, (unsigned)CADASTRO_PULSE_MS);
    gpio_set_level(GPIO_CADASTRO, CADASTRO_ATIVO);
    gpio_set_direction(GPIO_CADASTRO, GPIO_MODE_OUTPUT);
    gpio_set_level(GPIO_CADASTRO, CADASTRO_ATIVO);
    vTaskDelay(pdMS_TO_TICKS(CADASTRO_PULSE_MS));
    gpio_set_direction(GPIO_CADASTRO, GPIO_MODE_INPUT);   /* solta o botao */
    vTaskDelay(pdMS_TO_TICKS(CADASTRO_SETTLE_MS));
}

/* Configura os GPIOs (matriz passiva em entrada, tamper em saida "fechada",
 * botao de cadastro em alta impedancia), instala o servico de ISR por pino
 * (compartilhado com sensor/botoes) e cria o timer one-shot do toque.
 * Idempotente. */
void kbd_init(void)
{
    /* matriz: tudo entrada (passivo) */
    uint64_t in_mask = 0;
    for (int c = 0; c < 3; c++) in_mask |= (1ULL << COL_GPIO[c]);
    for (int r = 0; r < 4; r++) in_mask |= (1ULL << ROW_GPIO[r]);
    gpio_config_t in_cfg = {
        .pin_bit_mask = in_mask,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&in_cfg);

    /* tamper: saida, comeca "fechada" (teclado dormindo) */
    gpio_config_t tamper_cfg = {
        .pin_bit_mask = (1ULL << GPIO_TAMPER),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&tamper_cfg);
    gpio_set_level(GPIO_TAMPER, TAMPER_FECHADA);

    /* cadastro: repouso em alta impedancia (entrada) - so vira saida no pulso */
    gpio_config_t cad_cfg = {
        .pin_bit_mask = (1ULL << GPIO_CADASTRO),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cad_cfg);

    /* servico de ISR por pino (compartilhado: sensor, botoes) */
    esp_err_t e = gpio_install_isr_service(0);
    assert(e == ESP_OK || e == ESP_ERR_INVALID_STATE);

    if (s_key_timer == NULL) {
        s_key_timer = xTimerCreate("tecla", 1, pdFALSE, NULL, key_timer_cb);
        assert(s_key_timer != NULL);
    }
    if (s_cooldown_timer == NULL) {
        /* PERIODICO (auto-reload): so roda durante atividade; para-se sozinho no
         * cooldown_cb quando o deadline passa. Periodo real definido no start. */
        s_cooldown_timer = xTimerCreate("cooldown", pdMS_TO_TICKS(ARB_CHECK_MS),
                                        pdTRUE, NULL, cooldown_cb);
        assert(s_cooldown_timer != NULL);
    }
#if CONFIG_TRANCA_MATRIX_SNIFF
    sniff_init();   /* arma o sniff da matriz (fase B) */
#endif
}

/* ===================================================================== */
/*  Captura de bordas para caracterizar a varredura (B1 - ferramenta)     */
/* ===================================================================== */

typedef struct { uint8_t gpio; uint8_t nivel; int64_t t_us; } cap_evt_t;
#define CAP_MAX 512
static cap_evt_t      s_cap[CAP_MAX];
static volatile int   s_cap_n;

/* ISR minima da captura: registra (gpio, nivel, tempo) de cada borda. */
static void IRAM_ATTR cap_isr(void *arg)
{
    int n = s_cap_n;
    if (n >= CAP_MAX) return;   /* buffer cheio: para de gravar */
    int g = (int)arg;
    s_cap[n].gpio = (uint8_t)g;
    s_cap[n].nivel = (REG_READ(GPIO_IN_REG) & (1u << g)) ? 1 : 0;
    s_cap[n].t_us = esp_timer_get_time();
    s_cap_n = n + 1;
}

void kbd_captura(int segundos)
{
    if (kbd_esp_atuando()) {
        printf(">> sniff-cap recusado: ESP operando o teclado (tente ocioso)\n");
        return;
    }
    if (segundos < 1) segundos = 3;
    if (segundos > 20) segundos = 20;

    /* arma ANYEDGE em TODAS as colunas e linhas (todas ja em INPUT no repouso) */
    s_cap_n = 0;
    for (int i = 0; i < 3; i++) {
        gpio_isr_handler_add(COL_GPIO[i], cap_isr, (void *)COL_GPIO[i]);
        gpio_set_intr_type(COL_GPIO[i], GPIO_INTR_ANYEDGE);
    }
    for (int r = 0; r < 4; r++) {
        gpio_isr_handler_add(ROW_GPIO[r], cap_isr, (void *)ROW_GPIO[r]);
        gpio_set_intr_type(ROW_GPIO[r], GPIO_INTR_ANYEDGE);
    }

    printf("\n>> CAPTURA %ds: DIGITE no teclado fisico AGORA (colunas IO%d/IO%d/IO%d, linhas IO%d/IO%d/IO%d/IO%d)\n",
           segundos, G_COL3, G_COLA, G_COL4, G_ROW6, G_ROWE, G_ROW5, G_ROWF);
    vTaskDelay(pdMS_TO_TICKS(segundos * 1000));

    /* desarma */
    for (int i = 0; i < 3; i++) {
        gpio_set_intr_type(COL_GPIO[i], GPIO_INTR_DISABLE);
        gpio_isr_handler_remove(COL_GPIO[i]);
    }
    for (int r = 0; r < 4; r++) {
        gpio_set_intr_type(ROW_GPIO[r], GPIO_INTR_DISABLE);
        gpio_isr_handler_remove(ROW_GPIO[r]);
    }

    int n = s_cap_n;
    printf(">> capturadas %d bordas%s:\n", n, n >= CAP_MAX ? " (BUFFER CHEIO - truncado)" : "");
    int64_t t0 = n > 0 ? s_cap[0].t_us : 0;
    for (int i = 0; i < n; i++)
        printf("   %8lld us  IO%-2d = %d\n",
               (long long)(s_cap[i].t_us - t0), s_cap[i].gpio, s_cap[i].nivel);
    printf(">> fim da captura\n");

#if CONFIG_TRANCA_MATRIX_SNIFF
    /* a captura removeu os handlers; rearma o sniff continuo das linhas */
    sniff_arm();
#endif
}
