/*
 * monitor_controller.c - task "monitor": coleta, loga e guarda os eventos locais.
 *
 * Arquitetura (mesmo padrao das outras tasks do projeto): uma fila FreeRTOS de
 * eventos + uma task consumidora unica. Produtores (o componente `tranca` via
 * sink, e a aplicacao via monitor_evento) so ENFILEIRAM (nao bloqueiam); a task
 * consome, grava no ring buffer em RAM e imprime uma linha por evento. O log sai
 * no stdout global -> aparece no console USB e e ecoado no BLE (tee do
 * ble_console_controller). monitor_publicar() e o gancho do futuro agente MQTT.
 *
 * O sink registrado no componente roda no contexto de quem emitiu; aqui ele so
 * copia o evento para a fila com timeout 0 (console nao e dado critico: se a
 * fila encher, perde-se o evento mais novo, nunca trava o produtor).
 */

#include "monitor_controller.h"

#include <stdio.h>
#include <assert.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "esp_timer.h"

#define MONITOR_TASK_PRIO   3      /* abaixo de sensor(11)/tranca(10)/botao(5) */
#define MONITOR_QUEUE_LEN   16
#define MONITOR_RING        64     /* ultimos eventos guardados em RAM         */

static QueueHandle_t     s_queue;
static TaskHandle_t      s_task;
static SemaphoreHandle_t s_ring_mux;

/* ring buffer circular dos ultimos eventos */
static tranca_evento_t s_ring[MONITOR_RING];
static int             s_ring_head;   /* proxima posicao a escrever */
static int             s_ring_count;  /* quantos validos (satura em MONITOR_RING) */

static const char *nome_tipo(tranca_evento_tipo_t t)
{
    switch (t) {
    case TRANCA_EV_TRANCADA:              return "TRANCADA";
    case TRANCA_EV_DESTRANCADA:           return "DESTRANCADA";
    case TRANCA_EV_BOTAO:                 return "BOTAO";
    case TRANCA_EV_USUARIO_INICIO:        return "USUARIO_INICIO";
    case TRANCA_EV_USUARIO_FIM:           return "USUARIO_FIM";
    case TRANCA_EV_TAMPA_ABERTA:          return "TAMPA_ABERTA";
    case TRANCA_EV_TAMPA_FECHADA:         return "TAMPA_FECHADA";
    case TRANCA_EV_TECLA:                 return "TECLA";
    case TRANCA_EV_SENHA_VISITANTE_USADA: return "SENHA_VISITANTE_USADA";
    case TRANCA_EV_COMANDO_RECUSADO:      return "COMANDO_RECUSADO";
    case TRANCA_EV_OPERACAO:              return "OPERACAO";
    }
    return "?";
}

static const char *nome_origem(tranca_origem_t o)
{
    switch (o) {
    case TRANCA_ORIG_ESP:          return "esp";
    case TRANCA_ORIG_TECLADO:      return "teclado";
    case TRANCA_ORIG_BOTAO:        return "botao";
    case TRANCA_ORIG_DESCONHECIDA: return "?";
    }
    return "?";
}

static void log_evento(const char *marcador, const tranca_evento_t *ev)
{
    printf("[%8.3f] [monitor]%s %s (%s) det=%ld\n",
           ev->t_us / 1e6, marcador, nome_tipo(ev->tipo),
           nome_origem(ev->origem), (long)ev->detalhe);
}

static monitor_publicador_t s_publicador;   /* agente MQTT, se registrado */

/* Gancho do agente remoto: repassa o evento ao publicador registrado (se
 * houver). Roda na task monitor; o publicador so enfileira. */
static void monitor_publicar(const tranca_evento_t *ev)
{
    monitor_publicador_t cb = s_publicador;
    if (cb) cb(ev);
}

void monitor_publicador_registrar(monitor_publicador_t cb) { s_publicador = cb; }

/* Exposicao dos nomes do log para o agente MQTT serializar eventos. */
const char *monitor_nome_tipo(tranca_evento_tipo_t t)  { return nome_tipo(t); }
const char *monitor_nome_origem(tranca_origem_t o)     { return nome_origem(o); }

static void ring_guardar(const tranca_evento_t *ev)
{
    xSemaphoreTake(s_ring_mux, portMAX_DELAY);
    s_ring[s_ring_head] = *ev;
    s_ring_head = (s_ring_head + 1) % MONITOR_RING;
    if (s_ring_count < MONITOR_RING) s_ring_count++;
    xSemaphoreGive(s_ring_mux);
}

static void monitor_task(void *arg)
{
    tranca_evento_t ev;
    for (;;) {
        xQueueReceive(s_queue, &ev, portMAX_DELAY);
        ring_guardar(&ev);
        log_evento("", &ev);
        monitor_publicar(&ev);
    }
}

/* Sink registrado no componente: roda no contexto do produtor, so enfileira. */
static void sink(const tranca_evento_t *ev)
{
    if (s_queue) xQueueSend(s_queue, ev, 0);
}

void monitor_evento(tranca_evento_tipo_t tipo, tranca_origem_t origem, int32_t detalhe)
{
    tranca_evento_t ev = {
        .tipo = tipo, .origem = origem, .detalhe = detalhe,
        .t_us = esp_timer_get_time(),
    };
    if (s_queue) xQueueSend(s_queue, &ev, 0);
}

void monitor_dump(void)
{
    xSemaphoreTake(s_ring_mux, portMAX_DELAY);
    int n = s_ring_count;
    int idx = (s_ring_head - n + MONITOR_RING) % MONITOR_RING;  /* mais antigo */
    printf(">> eventos (%d):\n", n);
    for (int i = 0; i < n; i++) {
        const tranca_evento_t *ev = &s_ring[idx];
        printf("   [%10.3f] %-22s %-8s det=%ld\n",
               ev->t_us / 1e6, nome_tipo(ev->tipo),
               nome_origem(ev->origem), (long)ev->detalhe);
        idx = (idx + 1) % MONITOR_RING;
    }
    xSemaphoreGive(s_ring_mux);
}

void monitor_init(void)
{
    if (s_queue == NULL) {
        s_queue = xQueueCreate(MONITOR_QUEUE_LEN, sizeof(tranca_evento_t));
        assert(s_queue != NULL);
    }
    if (s_ring_mux == NULL) {
        s_ring_mux = xSemaphoreCreateMutex();
        assert(s_ring_mux != NULL);
    }
    if (s_task == NULL) {
        BaseType_t r = xTaskCreate(monitor_task, "monitor", 3072, NULL,
                                   MONITOR_TASK_PRIO, &s_task);
        assert(r == pdPASS);
    }
    tranca_eventos_registrar(sink);   /* a partir daqui o componente publica aqui */
}
