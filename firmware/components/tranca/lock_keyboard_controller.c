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
 * Mapa (conector -> GPIO): GND=1
 *   colunas: 3->IO16   a->IO20   4->IO17
 *   linhas : 6->IO19   e->IO1    5->IO18   f->IO2
 *   tamper/tampa do teclado -> IO23   (acorda o teclado)
 *   botao de cadastro       -> IO22   (modo cadastro; tambem acende o teclado)
 *
 * ATENCAO ELETRICA: IO23 e IO22 sao dirigidos em 3.3 V. Use resistor serie
 * (~1k) e garanta que nao ha curto contra os niveis reais da tranca. Teste
 * SEMPRE com a porta ABERTA.
 */

#include "lock_keyboard_controller.h"
#include "tranca.h"   /* tranca_tempo_get */

#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/timers.h"
#include "driver/gpio.h"
#include "esp_timer.h"
#include "soc/soc.h"
#include "soc/gpio_reg.h"

/* --- Matriz --- */
#define G_COL3 16
#define G_COLA 20
#define G_COL4 17
#define G_ROW6 19
#define G_ROWE 1
#define G_ROW5 18
#define G_ROWF 2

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
#define GPIO_TAMPER   23    /* tamper/tampa do teclado (saida)           */
#define GPIO_CADASTRO 22    /* botao de cadastro (saida, pulso)          */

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

/* Pressiona/segura uma tecla por 'ms'.
 * A linha vira saida e ACOMPANHA a coluna por interrupcao de borda - o
 * espelhamento nao tem janelas (o bug antigo: ceder CPU congelava a linha por
 * ~10 ms e a varredura do teclado lia o hold como tecla solta). A task fica
 * BLOQUEADA (zero CPU) ate o timer one-shot notificar o fim do toque. */
static void press_key(tecla_t k, uint32_t ms)
{
    const int rgpio = ROW_GPIO[k.r];
    const int cgpio = COL_GPIO[k.c];

    printf("[%8.3f]   tecla '%s'  (linha IO%d x coluna IO%d)  %ums\n",
           t_now(), KEYMAP[k.r][k.c], rgpio, cgpio, (unsigned)ms);

    s_mirror_row_mask = 1u << rgpio;
    s_mirror_col_mask = 1u << cgpio;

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
}
