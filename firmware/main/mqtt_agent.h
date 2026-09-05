/*
 * mqtt_agent.h - agente MQTT: liga a tranca ao back-end (fase remota).
 *
 * Conecta ao broker com as credenciais do device (NVS), publica
 * tranca/{id}/avail (LWT) | state (retained) | evt (JSON) e executa os comandos
 * de tranca/{id}/set SOMENTE apos cmd_verify (HMAC + timestamp + nonce). Sem
 * provisao no NVS (mqtt-broker / mqtt-cred / wifi) fica dormente. Registra-se
 * como publicador do monitor. Contrato de topicos: ARCHITECTURE.md.
 */
#ifndef MQTT_AGENT_H
#define MQTT_AGENT_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Sobe a task "mqttag" (espera Wi-Fi, conecta ao broker, consome comandos).
 * Chamar depois de wifi_start(), monitor_init() e tranca_init(). */
void mqtt_agent_start(void);

/* true enquanto a sessao MQTT esta estabelecida. */
bool mqtt_agent_conectado(void);

#ifdef __cplusplus
}
#endif

#endif /* MQTT_AGENT_H */
