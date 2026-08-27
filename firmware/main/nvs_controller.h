/*
 * nvs_controller.h - persistencia da configuracao da aplicacao no NVS.
 *
 * Dono unico do NVS (namespace "tranca"). Hoje persiste os overrides dos
 * tempos das sequencias (tranca_tempo_*); senha do admin e credenciais BLE/
 * Wi-Fi entram aqui nas proximas fases.
 */
#ifndef NVS_CONTROLLER_H
#define NVS_CONTROLLER_H

#include <stdint.h>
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

#ifdef __cplusplus
}
#endif

#endif /* NVS_CONTROLLER_H */
