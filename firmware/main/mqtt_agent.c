/*
 * mqtt_agent.c - agente MQTT: liga a tranca ao back-end (fase remota).
 *
 * Papel: (1) conectar ao broker com as credenciais do device (NVS); (2) publicar
 * tranca/{id}/avail (online/offline retained + LWT), /state (LOCKED|UNLOCKED,
 * retained, a cada mudanca do sensor) e /evt (JSON dos eventos do monitor);
 * (3) executar os comandos de tranca/{id}/set SOMENTE apos cmd_verify (HMAC +
 * timestamp + nonce). Contrato de topicos/payloads: ARCHITECTURE.md.
 *
 * Desenho: o handler do esp-mqtt (task do cliente) NAO executa comandos - so
 * copia o payload de `set` para uma fila; a task "mqttag" e quem verifica e
 * chama a API da tranca (que BLOQUEIA ate o sensor confirmar) - um comando lento
 * nunca trava o cliente MQTT. Os eventos do monitor chegam pelo publicador
 * registrado (task monitor) e sao apenas ENFILEIRADOS no cliente
 * (esp_mqtt_client_enqueue), sem bloquear o monitor. Reconexao ao broker e do
 * proprio esp-mqtt. Sem provisao no NVS o agente fica dormente.
 */

#include "mqtt_agent.h"
#include "nvs_controller.h"
#include "wifi_controller.h"
#include "cmd_verify.h"
#include "cfg_handler.h"
#include "monitor_controller.h"
#include "tranca.h"

#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "mqtt_client.h"
#include "esp_app_desc.h"
#include "esp_timer.h"

#define BASE_TOPIC  "tranca"
#define TASK_PRIO   4      /* abaixo de tranca(10)/sensor(11); acima do monitor(3) */
#define TASK_STACK  8192   /* cJSON + HMAC + printf                                */
#define SET_MAX     640    /* envelope do cfg (payload ~320 B escapado) + folga    */
#define SET_QUEUE   4
#define RES_MAX     192    /* resposta do cfg/res                                  */

/* De qual topico veio a mensagem: decide quem executa (comando de porta x
 * operacao de configuracao) e se ha resposta a publicar. */
typedef enum { MSG_SET, MSG_CFG } msg_tipo_t;

typedef struct { msg_tipo_t tipo; int len; char payload[SET_MAX]; } set_msg_t;

static esp_mqtt_client_handle_t s_cli;
static volatile bool            s_conectado;
static QueueHandle_t            s_set_q;

static char     s_devid[64], s_secret[64], s_cmdkey[80], s_host[64];
static uint16_t s_port;
static char     t_avail[96], t_state[96], t_evt[96], t_set[96], t_cfg_set[96], t_cfg_res[96];

/* Tempo desde o boot (s), so para os logs. */
static inline double up(void) { return esp_timer_get_time() / 1e6; }

bool mqtt_agent_conectado(void) { return s_conectado; }

/* Enfileira um JSON em /evt sem bloquear (chamavel de qualquer task). */
static void enfileirar_evt(const char *json)
{
    if (s_cli && s_conectado)
        esp_mqtt_client_enqueue(s_cli, t_evt, json, 0, 1, 0, true);
}

/* Publica o estado atual do sensor em /state (retained), sem bloquear. */
static void publicar_estado(void)
{
    if (!s_cli || !s_conectado) return;
    const char *st = tranca_esta_trancada() ? "LOCKED" : "UNLOCKED";
    esp_mqtt_client_enqueue(s_cli, t_state, st, 0, 1, 1, true);
}

/* Publicador registrado no monitor (roda na task monitor): traduz o evento do
 * componente para o JSON que o backend consome (tipo/origem/detalhe + rssi) e
 * so ENFILEIRA. Mudanca do sensor tambem atualiza /state. */
static void publicador(const tranca_evento_t *ev)
{
    if (!s_conectado) return;
    if (ev->tipo == TRANCA_EV_TRANCADA || ev->tipo == TRANCA_EV_DESTRANCADA)
        publicar_estado();
    char json[192];
    snprintf(json, sizeof json,
             "{\"tipo\":\"%s\",\"origem\":\"%s\",\"detalhe\":%ld,\"rssi\":%d}",
             monitor_nome_tipo(ev->tipo), monitor_nome_origem(ev->origem),
             (long)ev->detalhe, wifi_rssi());
    enfileirar_evt(json);
}

/* Handler de eventos do esp-mqtt (task do cliente; nao bloqueia). */
static void mqtt_evt(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    esp_mqtt_event_handle_t e = data;
    switch ((esp_mqtt_event_id_t)id) {
    case MQTT_EVENT_CONNECTED: {
        s_conectado = true;
        printf("[%8.3f] [mqtt] conectado a %s:%u como '%s'; assinando set e cfg/set...\n",
               up(), s_host, (unsigned)s_port, s_devid);
        /* `online` so e anunciado no SUBSCRIBED: ate o SUBACK a assinatura nao
         * existe no broker e um comando publicado nesse intervalo se perderia.
         * Os dois topicos vao num UNICO SUBSCRIBE (subscribe_multiple) para
         * continuar havendo um unico SUBACK - assim o gate do `online` segue
         * simples, sem contar confirmacoes. */
        const esp_mqtt_topic_t topicos[] = {
            { .filter = t_set,     .qos = 1 },
            { .filter = t_cfg_set, .qos = 1 },
        };
        esp_mqtt_client_subscribe_multiple(s_cli, topicos,
                                           sizeof topicos / sizeof topicos[0]);
        break;
    }
    case MQTT_EVENT_SUBSCRIBED: {
        /* assinatura de `set` confirmada pelo broker: AGORA estamos prontos para
         * receber comandos -> anuncia online (retained), estado e evento ONLINE.
         * Para o backend, "online" passa a significar "aceita comandos". */
        printf("[%8.3f] [mqtt] assinado %s -> anunciando online (pronto p/ comandos)\n", up(), t_set);
        esp_mqtt_client_publish(s_cli, t_avail, "online", 0, 1, 1);
        publicar_estado();
        char json[160];
        snprintf(json, sizeof json,
                 "{\"tipo\":\"ONLINE\",\"origem\":\"esp\",\"fw\":\"%s\",\"rssi\":%d}",
                 esp_app_get_description()->version, wifi_rssi());
        enfileirar_evt(json);
        break;
    }
    case MQTT_EVENT_DISCONNECTED:
        s_conectado = false;
        printf("[%8.3f] [mqtt] desconectado do broker (o cliente reconecta sozinho)\n", up());
        break;
    case MQTT_EVENT_DATA: {
        /* so mensagens inteiras (os envelopes cabem num fragmento) */
        if (e->current_data_offset != 0 || e->data_len != e->total_data_len) break;
        bool eh_set = e->topic_len == (int)strlen(t_set) &&
                      strncmp(e->topic, t_set, e->topic_len) == 0;
        bool eh_cfg = e->topic_len == (int)strlen(t_cfg_set) &&
                      strncmp(e->topic, t_cfg_set, e->topic_len) == 0;
        if (!eh_set && !eh_cfg) break;
        printf("[%8.3f] [mqtt] %s recebido (%d B)\n", up(), eh_set ? "set" : "cfg/set", e->data_len);
        set_msg_t m;
        m.tipo = eh_set ? MSG_SET : MSG_CFG;
        m.len = e->data_len < SET_MAX - 1 ? e->data_len : SET_MAX - 1;
        memcpy(m.payload, e->data, m.len);
        m.payload[m.len] = 0;
        if (xQueueSend(s_set_q, &m, 0) != pdTRUE)
            printf("[mqtt] fila de comandos cheia; comando descartado\n");
        break;
    }
    case MQTT_EVENT_ERROR:
        if (e->error_handle)
            printf("[%8.3f] [mqtt] erro: tipo=%d sock_errno=%d connack=%d\n", up(),
                   (int)e->error_handle->error_type,
                   e->error_handle->esp_transport_sock_errno,
                   (int)e->error_handle->connect_return_code);
        break;
    default:
        break;
    }
}

/* Task "mqttag": espera rede, sobe o cliente e consome a fila de comandos. Cada
 * comando passa por cmd_verify; recusas viram evento (auditoria) e NUNCA acionam
 * a tranca. A execucao (tranca_*) bloqueia ate o sensor confirmar - por isso e
 * aqui, e nao no handler do cliente. */
static void agente_task(void *arg)
{
    wifi_esperar_ip(0);   /* bloqueia (sem polling) ate a estacao ter IP */
    printf("[%8.3f] [mqtt] rede ok; aguardando hora (SNTP)...\n", up());

    /* So anuncia `online` com o relogio certo: cmd_verify recusa comandos sem
     * SNTP (fail-closed), entao conectar antes so geraria recusas e obrigaria o
     * cliente a "adivinhar" uma folga. Se o NTP nao responder (sem internet),
     * segue mesmo assim apos 20 s: estado/eventos ainda fluem e os comandos
     * ficam recusados ate a hora acertar. */
    if (wifi_esperar_hora(20000))
        printf("[%8.3f] [mqtt] hora sincronizada; iniciando cliente MQTT\n", up());
    else
        printf("[%8.3f] [mqtt] SNTP nao sincronizou em 20 s; conectando mesmo assim "
               "(comandos recusados ate a hora acertar)\n", up());

    char uri[100];
    snprintf(uri, sizeof uri, "mqtt://%s:%u", s_host, (unsigned)s_port);
    const esp_mqtt_client_config_t cfg = {
        .broker.address.uri = uri,
        .credentials.username = s_devid,
        .credentials.client_id = s_devid,
        .credentials.authentication.password = s_secret,
        .session.last_will = { .topic = t_avail, .msg = "offline", .msg_len = 7,
                               .qos = 1, .retain = 1 },
        .session.keepalive = 30,
    };
    s_cli = esp_mqtt_client_init(&cfg);   /* copia as strings da config */
    assert(s_cli != NULL);
    ESP_ERROR_CHECK(esp_mqtt_client_register_event(s_cli, ESP_EVENT_ANY_ID, mqtt_evt, NULL));
    ESP_ERROR_CHECK(esp_mqtt_client_start(s_cli));
    monitor_publicador_registrar(publicador);
    printf("[%8.3f] [mqtt] cliente iniciado -> %s\n", up(), uri);

    set_msg_t m;
    for (;;) {
        xQueueReceive(s_set_q, &m, portMAX_DELAY);
        /* o payload do cfg e o JSON da operacao COMO STRING dentro do campo
         * "cmd", entao o mesmo cmd_verify serve aos dois topicos - so o buffer
         * de saida muda de tamanho (ver cmd_verify.h). */
        char cmd[CMD_VERIFY_PAYLOAD_MAX];
        size_t cmd_sz = (m.tipo == MSG_SET) ? CMD_VERIFY_CMD_MAX : sizeof cmd;
        const char *motivo = "";
        char json[192];
        if (!cmd_verify(s_devid, s_cmdkey, m.payload, (size_t)m.len, cmd, cmd_sz, &motivo)) {
            printf("[%8.3f] [mqtt] %s RECUSADO: %s\n", up(),
                   m.tipo == MSG_SET ? "comando" : "cfg", motivo);
            snprintf(json, sizeof json,
                     "{\"tipo\":\"COMANDO_RECUSADO\",\"origem\":\"mqtt\",\"detalhe\":\"%.100s\"}", motivo);
            enfileirar_evt(json);
            /* o cfg tambem responde a recusa: quem mandou fica sabendo por que */
            if (m.tipo == MSG_CFG && s_cli && s_conectado) {
                char res[RES_MAX];
                snprintf(res, sizeof res,
                         "{\"op\":\"?\",\"ok\":false,\"detalhe\":\"recusado: %.100s\"}", motivo);
                esp_mqtt_client_enqueue(s_cli, t_cfg_res, res, 0, 1, 0, true);
            }
            continue;
        }

        if (m.tipo == MSG_CFG) {
            printf("[%8.3f] [mqtt] cfg verificado (HMAC+ts+nonce): %s\n", up(), cmd);
            char res[RES_MAX];
            bool ok = cfg_handler_executar(cmd, s_cmdkey, res, sizeof res);
            printf("[%8.3f] [mqtt] cfg %s -> %s\n", up(), ok ? "OK" : "FALHOU", res);
            if (s_cli && s_conectado)
                esp_mqtt_client_enqueue(s_cli, t_cfg_res, res, 0, 1, 0, true);
            /* No evento vai so um RESUMO: o payload do cfg tem ate
             * CMD_VERIFY_PAYLOAD_MAX bytes (e inclui o criptograma), grande
             * demais e ruidoso para o ring de eventos. O detalhe completo ja
             * foi para o cfg/res, que o backend audita. */
            snprintf(json, sizeof json,
                     "{\"tipo\":\"COMANDO_CFG\",\"origem\":\"mqtt\",\"detalhe\":\"%s: %.100s\"}",
                     ok ? "executado" : "falhou", res);
            enfileirar_evt(json);
            continue;
        }

        printf("[%8.3f] [mqtt] comando verificado (HMAC+ts+nonce): %s\n", up(), cmd);
        bool ok;
        if (strcmp(cmd, "UNLOCK") == 0)    ok = tranca_abrir_admin();
        else if (strcmp(cmd, "LOCK") == 0) ok = tranca_trancar();
        else {
            snprintf(json, sizeof json,
                     "{\"tipo\":\"COMANDO_RECUSADO\",\"origem\":\"mqtt\",\"detalhe\":\"cmd desconhecido: %.40s\"}", cmd);
            enfileirar_evt(json);
            continue;
        }
        snprintf(json, sizeof json,
                 "{\"tipo\":\"COMANDO_MQTT\",\"origem\":\"mqtt\",\"detalhe\":\"%.40s %s\"}",
                 cmd, ok ? "CONFIRMADO" : "FALHOU");
        enfileirar_evt(json);
        /* /state retained e atualizado pelo publicador quando o sensor muda */
    }
}

void mqtt_agent_start(void)
{
    if (!nvs_controller_mqtt_broker_get(s_host, sizeof s_host, &s_port) ||
        !nvs_controller_mqtt_cred_get(s_devid, sizeof s_devid, s_secret, sizeof s_secret,
                                      s_cmdkey, sizeof s_cmdkey)) {
        printf("[mqtt] sem provisao no NVS (mqtt-broker / mqtt-cred); agente dormente\n");
        return;
    }
    if (!wifi_iniciado()) {
        printf("[mqtt] Wi-Fi nao provisionado; agente dormente\n");
        return;
    }
    snprintf(t_avail, sizeof t_avail, BASE_TOPIC "/%s/avail", s_devid);
    snprintf(t_state, sizeof t_state, BASE_TOPIC "/%s/state", s_devid);
    snprintf(t_evt,   sizeof t_evt,   BASE_TOPIC "/%s/evt",   s_devid);
    snprintf(t_set,   sizeof t_set,   BASE_TOPIC "/%s/set",   s_devid);
    snprintf(t_cfg_set, sizeof t_cfg_set, BASE_TOPIC "/%s/cfg/set", s_devid);
    snprintf(t_cfg_res, sizeof t_cfg_res, BASE_TOPIC "/%s/cfg/res", s_devid);

    s_set_q = xQueueCreate(SET_QUEUE, sizeof(set_msg_t));
    assert(s_set_q != NULL);
    BaseType_t r = xTaskCreate(agente_task, "mqttag", TASK_STACK, NULL, TASK_PRIO, NULL);
    assert(r == pdPASS);
}
