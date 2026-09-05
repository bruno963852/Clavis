/*
 * wifi_controller.c - estacao Wi-Fi + sincronizacao de hora (SNTP).
 *
 * Le SSID/senha do NVS (nvs_controller); sem provisao, wifi_start() so avisa e
 * retorna - teclado, BLE e console seguem normais.
 *
 * Desenho sem polling: os handlers do esp_event (nao bloqueiam) sinalizam um
 * event group; quem precisa de rede espera nos bits (wifi_esperar_ip). Em queda,
 * a reconexao e agendada num esp_timer one-shot (backoff fixo) em vez de chamar
 * esp_wifi_connect() em laco. Ao obter IP inicia o SNTP (esp_netif_sntp); o
 * callback de sincronizacao seta o bit de hora - a hora certa e pre-requisito do
 * anti-replay do agente MQTT (janela de timestamp).
 */

#include "wifi_controller.h"
#include "nvs_controller.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>
#include <assert.h>
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"

#define BIT_IP        BIT0     /* estacao tem IP                     */
#define BIT_HORA      BIT1     /* SNTP acertou o relogio              */
#define RECONNECT_MS  5000     /* espera antes de tentar reconectar   */
#define SNTP_SERVIDOR "pool.ntp.org"

static EventGroupHandle_t s_eg;
static esp_timer_handle_t s_reconnect_timer;
static bool               s_iniciado;

/* Tempo desde o boot (s), so para os logs - mesmo formato do resto do firmware. */
static inline double up(void) { return esp_timer_get_time() / 1e6; }

/* Timer one-shot de reconexao (task do esp_timer): so pede a conexao. */
static void reconectar_cb(void *arg) { esp_wifi_connect(); }

/* Agenda uma nova tentativa daqui a RECONNECT_MS (reinicia se ja armado). */
static void agendar_reconexao(void)
{
    esp_timer_stop(s_reconnect_timer);
    esp_timer_start_once(s_reconnect_timer, (uint64_t)RECONNECT_MS * 1000);
}

/* Callback do SNTP ao acertar o relogio (task do SNTP/lwIP): seta o bit. */
static void hora_sincronizada_cb(struct timeval *tv)
{
    xEventGroupSetBits(s_eg, BIT_HORA);
    struct tm tm;
    gmtime_r(&tv->tv_sec, &tm);
    printf("[%8.3f] [wifi] hora sincronizada (SNTP): %04d-%02d-%02d %02d:%02d:%02d UTC\n",
           up(), tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
           tm.tm_hour, tm.tm_min, tm.tm_sec);
}

/* Inicia o SNTP uma unica vez (o servico ressincroniza sozinho depois). */
static void iniciar_sntp(void)
{
    static bool ja;
    if (ja) return;
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG(SNTP_SERVIDOR);
    cfg.sync_cb = hora_sincronizada_cb;
    if (esp_netif_sntp_init(&cfg) == ESP_OK) ja = true;
    else printf("[wifi] falha ao iniciar SNTP\n");
}

/* Handler de eventos Wi-Fi/IP (task do esp_event; nunca bloqueia). */
static void wifi_evt(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        xEventGroupClearBits(s_eg, BIT_IP);
        printf("[%8.3f] [wifi] desconectado (motivo %d); nova tentativa em %d ms\n",
               up(), d->reason, RECONNECT_MS);
        agendar_reconexao();
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *e = data;
        printf("[%8.3f] [wifi] conectado, IP " IPSTR "\n", up(), IP2STR(&e->ip_info.ip));
        xEventGroupSetBits(s_eg, BIT_IP);
        iniciar_sntp();
    }
}

void wifi_start(void)
{
    if (s_iniciado) return;

    char ssid[33], senha[65];
    if (!nvs_controller_wifi_get(ssid, sizeof ssid, senha, sizeof senha)) {
        printf("[wifi] sem provisao no NVS (use: wifi <ssid> [senha] e reboot); rede dormente\n");
        return;
    }

    s_eg = xEventGroupCreate();
    assert(s_eg != NULL);
    const esp_timer_create_args_t ta = { .callback = reconectar_cb, .name = "wifi_rec" };
    ESP_ERROR_CHECK(esp_timer_create(&ta, &s_reconnect_timer));

    ESP_ERROR_CHECK(esp_netif_init());
    esp_err_t e = esp_event_loop_create_default();
    assert(e == ESP_OK || e == ESP_ERR_INVALID_STATE);   /* pode ja existir */
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t icfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&icfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_evt, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_evt, NULL));

    wifi_config_t wc = { 0 };
    strncpy((char *)wc.sta.ssid, ssid, sizeof(wc.sta.ssid));
    strncpy((char *)wc.sta.password, senha, sizeof(wc.sta.password));
    /* limiar MINIMO de seguranca: WPA2 se ha senha; rede aberta se nao ha */
    wc.sta.threshold.authmode = senha[0] ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    /* Sem power-save: com BLE ativo (coexistencia), o modem-sleep padrao atrasa
     * respostas TCP e derruba o MQTT por timeout de ping/keepalive. O ESP e
     * alimentado pelo rail da tranca, entao a corrente extra e aceitavel; se um
     * dia for a pilha, reavaliar (WIFI_PS_MIN_MODEM + keepalive maior). */
    ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
    s_iniciado = true;
    printf("[%8.3f] [wifi] conectando a '%s'...\n", up(), ssid);
}

bool wifi_iniciado(void)          { return s_iniciado; }
bool wifi_conectado(void)         { return s_eg && (xEventGroupGetBits(s_eg) & BIT_IP); }
bool wifi_hora_sincronizada(void) { return s_eg && (xEventGroupGetBits(s_eg) & BIT_HORA); }

bool wifi_esperar_ip(uint32_t timeout_ms)
{
    if (!s_eg) return false;
    EventBits_t b = xEventGroupWaitBits(s_eg, BIT_IP, pdFALSE, pdTRUE,
                                        timeout_ms ? pdMS_TO_TICKS(timeout_ms) : portMAX_DELAY);
    return (b & BIT_IP) != 0;
}

bool wifi_esperar_hora(uint32_t timeout_ms)
{
    if (!s_eg) return false;
    EventBits_t b = xEventGroupWaitBits(s_eg, BIT_HORA, pdFALSE, pdTRUE,
                                        timeout_ms ? pdMS_TO_TICKS(timeout_ms) : portMAX_DELAY);
    return (b & BIT_HORA) != 0;
}

int wifi_rssi(void)
{
    wifi_ap_record_t ap;
    if (s_iniciado && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) return ap.rssi;
    return 0;
}
