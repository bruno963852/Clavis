/*
 * lock_sensor.c - sensor de lingueta da FR10 (IO21).
 *
 * Nivel ALTO = porta trancada (feedback real de estado). Qualquer borda gera
 * interrupcao; a task "sensor" faz o debounce, loga a transicao e acorda a task
 * que estiver aguardando confirmacao (sensor_aguardar_estado).
 */

#include "lock_sensor.h"
#include "tranca.h"

#include <stdio.h>
#include <assert.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_timer.h"

#define GPIO_SENSOR         21   /* sensor de lingueta (entrada)      */
#define SENSOR_TRANCADA     1    /* nivel ALTO no IO21 = lingueta fechada */
#define SENSOR_DEBOUNCE_MS  30   /* assentamento apos uma borda       */
#define SENSOR_TASK_PRIO    11

static TaskHandle_t          s_sensor_task;
static volatile TaskHandle_t s_sensor_waiter;   /* quem espera transicao */

static inline double t_now(void) { return esp_timer_get_time() / 1e6; }

bool tranca_esta_trancada(void)
{
    return gpio_get_level(GPIO_SENSOR) == SENSOR_TRANCADA;
}

static void IRAM_ATTR sensor_isr(void *arg)
{
    BaseType_t hp = pdFALSE;
    vTaskNotifyGiveFromISR(s_sensor_task, &hp);
    portYIELD_FROM_ISR(hp);
}

/* Debounce + log de transicoes + acorda quem espera confirmacao. */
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
        TaskHandle_t w = s_sensor_waiter;
        if (w) xTaskNotifyGive(w);
    }
}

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
