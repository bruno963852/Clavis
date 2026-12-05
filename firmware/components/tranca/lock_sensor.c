/*
 * lock_sensor.c - sensor de lingueta da FR10 (IO11).
 *
 * Nivel ALTO = porta trancada (feedback real de estado). Qualquer borda gera
 * interrupcao; a task "sensor" faz o debounce, loga a transicao e acorda a task
 * que estiver aguardando confirmacao (sensor_aguardar_estado).
 */

#include "lock_sensor.h"
#include "tranca.h"
#include "lock_events.h"
#include "lock_keyboard_controller.h"   /* kbd_esp_atuando / kbd_usuario_atividade */

#include <stdio.h>
#include <assert.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_timer.h"

#define GPIO_SENSOR         11   /* sensor de lingueta (entrada; era IO21 no C6) */
#define SENSOR_TRANCADA     1    /* nivel ALTO no IO11 = lingueta fechada */
#define SENSOR_DEBOUNCE_MS  tranca_tempo_get(TRANCA_TEMPO_SENSOR_DEBOUNCE)
#define SENSOR_TASK_PRIO    11

static TaskHandle_t          s_sensor_task;
static volatile TaskHandle_t s_sensor_waiter;   /* quem espera transicao */

/* Tempo desde o boot em segundos, so para os logs (mesmo formato do teclado). */
static inline double t_now(void) { return esp_timer_get_time() / 1e6; }

/* Leitura instantanea do sensor (API publica, tranca.h). Nao ha debounce aqui:
 * o nivel do GPIO ja e o estado fisico da lingueta; o debounce da task so
 * filtra o LOG e o acordar de quem espera transicao. */
bool tranca_esta_trancada(void)
{
    return gpio_get_level(GPIO_SENSOR) == SENSOR_TRANCADA;
}

/* ISR de QUALQUER borda do IO11: apenas acorda a task "sensor", que faz o
 * debounce e decide se houve transicao real. Minima de proposito (IRAM). */
static void IRAM_ATTR sensor_isr(void *arg)
{
    BaseType_t hp = pdFALSE;
    vTaskNotifyGiveFromISR(s_sensor_task, &hp);
    portYIELD_FROM_ISR(hp);
}

/* Task "sensor": dorme em notification ate uma borda, espera o contato
 * assentar (debounce), descarta as notificacoes acumuladas pelo bounce e so
 * entao compara com o estado anterior. Toda transicao REAL e logada e acorda a
 * task que estiver bloqueada em sensor_aguardar_estado(). */
static void sensor_task(void *arg)
{
    bool estado = tranca_esta_trancada();
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);        /* alguma borda      */
        vTaskDelay(pdMS_TO_TICKS(SENSOR_DEBOUNCE_MS));  /* assenta           */
        ulTaskNotifyTake(pdTRUE, 0);                    /* descarta o bounce */
        bool agora = tranca_esta_trancada();
        if (agora == estado) continue;
        estado = agora;
        printf("[%8.3f] [sensor] %s\n", t_now(), agora ? "TRANCADA" : "DESTRANCADA");

        /* atribuicao: se o ESP esta no meio de uma operacao, a transicao e dele;
         * caso contrario foi acao fisica local (teclado/manual) - e ai tambem
         * arma o cooldown do arbitro (bloqueia a API por uma janela de guarda) */
        tranca_origem_t origem = kbd_esp_atuando() ? TRANCA_ORIG_ESP : TRANCA_ORIG_TECLADO;
        tranca_emitir(agora ? TRANCA_EV_TRANCADA : TRANCA_EV_DESTRANCADA, origem, 0);
        if (origem == TRANCA_ORIG_TECLADO)
            kbd_usuario_atividade(TRANCA_ORIG_TECLADO);

        TaskHandle_t w = s_sensor_waiter;
        if (w) xTaskNotifyGive(w);
    }
}

/* Bloqueia a task chamadora ate o sensor atingir o estado pedido ou o timeout
 * estourar (ver lock_sensor.h). Implementacao: registra-se como "waiter" e
 * dorme em task notification; a task "sensor" notifica a cada transicao real.
 * O laco recalcula o tempo restante porque transicoes no estado ERRADO tambem
 * acordam o waiter. Suporta UM waiter por vez (suficiente: so a task "tranca"
 * confirma operacoes). */
bool sensor_aguardar_estado(bool trancada, uint32_t timeout_ms)
{
    if (tranca_esta_trancada() == trancada) return true;

    s_sensor_waiter = xTaskGetCurrentTaskHandle();
    int64_t fim = esp_timer_get_time() + (int64_t)timeout_ms * 1000;
    while (tranca_esta_trancada() != trancada) {
        int64_t resta_us = fim - esp_timer_get_time();
        if (resta_us <= 0) break;
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(resta_us / 1000) + 1);
    }
    s_sensor_waiter = NULL;
    return tranca_esta_trancada() == trancada;
}

/* Configura o IO11 como entrada com interrupcao de borda e sobe a task
 * "sensor". Idempotente (task/ISR so na 1a chamada). Requer o servico de ISR
 * por pino ja instalado (kbd_init faz isso). */
void sensor_init(void)
{
    gpio_config_t sensor_cfg = {
        .pin_bit_mask = (1ULL << GPIO_SENSOR),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_ANYEDGE,
    };
    gpio_config(&sensor_cfg);

    if (s_sensor_task == NULL) {
        BaseType_t r = xTaskCreate(sensor_task, "sensor", 3072, NULL,
                                   SENSOR_TASK_PRIO, &s_sensor_task);
        assert(r == pdPASS);
        ESP_ERROR_CHECK(gpio_isr_handler_add(GPIO_SENSOR, sensor_isr, NULL));
    }
}
