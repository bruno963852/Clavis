/*
 * wifi_controller.h - estacao Wi-Fi + sincronizacao de hora (SNTP).
 *
 * Le SSID/senha do NVS (nvs_controller_wifi_get); sem provisao, wifi_start()
 * so avisa e retorna - o resto do firmware segue normal. Reconecta sozinho em
 * queda. Ao obter IP inicia o SNTP: a hora certa e PRE-REQUISITO do anti-replay
 * do agente MQTT (janela de timestamp), por isso e exposta aqui.
 */
#ifndef WIFI_CONTROLLER_H
#define WIFI_CONTROLLER_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Sobe netif, event loop e a estacao Wi-Fi com as credenciais do NVS.
 * Idempotente. Sem provisao no NVS nao faz nada (rede dormente). */
void wifi_start(void);

/* true se wifi_start() efetivamente subiu a estacao (havia provisao). */
bool wifi_iniciado(void);

/* true enquanto a estacao tem IP. */
bool wifi_conectado(void);

/* true depois que o SNTP acertou o relogio (time() confiavel). */
bool wifi_hora_sincronizada(void);

/* Bloqueia a task chamadora (sem polling) ate ter IP ou estourar timeout_ms
 * (0 = espera para sempre). false se nao havia Wi-Fi provisionado. */
bool wifi_esperar_ip(uint32_t timeout_ms);

/* Bloqueia ate o SNTP acertar o relogio ou estourar timeout_ms (0 = para
 * sempre). true se sincronizou. O agente MQTT espera isto ANTES de anunciar
 * `online`: sem hora certa o cmd_verify recusaria todo comando (fail-closed),
 * entao anunciar antes so geraria recusas. */
bool wifi_esperar_hora(uint32_t timeout_ms);

/* RSSI atual do AP em dBm, ou 0 se nao conectado. */
int wifi_rssi(void);

#ifdef __cplusplus
}
#endif

#endif /* WIFI_CONTROLLER_H */
