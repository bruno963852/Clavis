/*
 * buttons_controller.c - botoes fisicos da aplicacao.
 *
 * Botao de comando do usuario (IO1, ativo em baixo): qualquer borda acorda a
 * task "botao" por notification; o debounce e feito em nivel de task. Um aperto
 * ALTERNA abrir/trancar conforme o estado real do sensor de lingueta. A chamada
 * a API da tranca bloqueia ate a operacao concluir (fila da task "tranca").
 */

#include "buttons_controller.h"

#include <assert.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_err.h"
#include "tranca.h"
#include "monitor_controller.h"

#define GPIO_BTN       1        /* botao de comando (ativo em baixo; era IO9 no C6) */
#define DEBOUNCE_MS    30
#define SENHA_ABRIR    "1234"   /* senha usada pelo demo para abrir  */
#define BTN_TASK_PRIO  5

static TaskHandle_t s_btn_task;

/* ISR de qualquer borda do IO1: so acorda a task "botao" (debounce e leitura
 * de nivel ficam em contexto de task). */
static void IRAM_ATTR btn_isr(void *arg)
{
    BaseType_t hp = pdFALSE;
    vTaskNotifyGiveFromISR(s_btn_task, &hp);
    portYIELD_FROM_ISR(hp);
}

/* Task "botao": dorme em notification ate uma borda, assenta (debounce) e, se
 * o botao esta mesmo pressionado, alterna abrir/trancar conforme o estado REAL
 * do sensor. Depois espera SOLTAR (tambem com debounce) para 1 aperto = 1
 * comando, mesmo que o usuario segure o botao. */
static void botao_task(void *arg)
{
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);        /* alguma borda      */
        vTaskDelay(pdMS_TO_TICKS(DEBOUNCE_MS));         /* assenta           */
        ulTaskNotifyTake(pdTRUE, 0);                    /* descarta o bounce */
        if (gpio_get_level(GPIO_BTN) != 0) continue;    /* era ruido/soltura */

        monitor_evento(TRANCA_EV_BOTAO, TRANCA_ORIG_BOTAO, 0);
        if (tranca_esta_trancada()) tranca_abrir(SENHA_ABRIR);
        else                        tranca_trancar();

        /* espera SOLTAR (com debounce) para nao repetir o comando */
        do {
            ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
            vTaskDelay(pdMS_TO_TICKS(DEBOUNCE_MS));
            ulTaskNotifyTake(pdTRUE, 0);
        } while (gpio_get_level(GPIO_BTN) == 0);
    }
}

/* Configura o IO1 (pull-up interno, ativo em baixo) e sobe a task "botao".
 * Requer tranca_init() antes: o servico de ISR por pino ja fica instalado. */
void buttons_init(void)
{
    gpio_config_t btn_cfg = {
        .pin_bit_mask = (1ULL << GPIO_BTN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    gpio_config(&btn_cfg);

    BaseType_t r = xTaskCreate(botao_task, "botao", 3072, NULL,
                               BTN_TASK_PRIO, &s_btn_task);
    assert(r == pdPASS);

    /* servico de ISR ja instalado pelo tranca_init() */
    ESP_ERROR_CHECK(gpio_isr_handler_add(GPIO_BTN, btn_isr, NULL));
}
