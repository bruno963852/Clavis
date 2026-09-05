/*
 * nvs_controller.h - persistencia da configuracao da aplicacao no NVS.
 *
 * Dono unico do NVS (namespace "tranca"). Persiste os overrides dos tempos das
 * sequencias (tranca_tempo_*) e a senha do admin (via callback registrado no
 * componente tranca). A senha do admin tambem autentica o console BLE.
 * Credenciais de Wi-Fi entram aqui nas proximas fases.
 */
#ifndef NVS_CONTROLLER_H
#define NVS_CONTROLLER_H

#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#include "tranca.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Inicializa a particao NVS e aplica os tempos salvos (os demais ficam no
 * default do componente). Chamar uma vez no boot, antes de usar a tranca. */
void nvs_controller_init(void);

/* Aplica o novo valor na tranca e persiste no NVS.
 * ESP_ERR_INVALID_ARG se o id/valor for rejeitado por tranca_tempo_set. */
esp_err_t nvs_controller_tempo_salvar(tranca_tempo_id_t id, uint32_t ms);

/* Volta um tempo (ou todos) ao default: apaga a chave do NVS e reaplica. */
esp_err_t nvs_controller_tempo_restaurar(tranca_tempo_id_t id);
esp_err_t nvs_controller_tempos_restaurar_todos(void);

/* --- Provisao do agente remoto (Wi-Fi + MQTT) ---------------------------
 * Strings no NVS. Os `salvar` validam tamanhos (ESP_ERR_INVALID_ARG) e fazem
 * commit; os `get` copiam para os buffers e devolvem false se nao ha provisao.
 * Segredos (senha Wi-Fi, segredo MQTT, cmd_key) nunca sao impressos aqui. */
esp_err_t nvs_controller_wifi_salvar(const char *ssid, const char *senha);
bool      nvs_controller_wifi_get(char *ssid, size_t ssid_sz, char *senha, size_t senha_sz);

esp_err_t nvs_controller_mqtt_broker_salvar(const char *host, uint16_t porta);
bool      nvs_controller_mqtt_broker_get(char *host, size_t host_sz, uint16_t *porta);

/* device_id + segredo MQTT (autenticacao no broker) + cmd_key (HMAC dos comandos),
 * os tres exibidos 1x pelo back-end ao cadastrar a tranca (POST /devices). */
esp_err_t nvs_controller_mqtt_cred_salvar(const char *device_id, const char *segredo,
                                          const char *cmd_key);
bool      nvs_controller_mqtt_cred_get(char *device_id, size_t id_sz,
                                       char *segredo, size_t seg_sz,
                                       char *cmd_key, size_t key_sz);


#ifdef __cplusplus
}
#endif

#endif /* NVS_CONTROLLER_H */
