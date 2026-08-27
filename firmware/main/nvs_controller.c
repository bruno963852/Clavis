/*
 * nvs_controller.c - persistencia da configuracao da aplicacao no NVS.
 *
 * Separacao de responsabilidades: o componente `tranca` conhece os parametros
 * e seus defaults (lock_params.c), mas nao conhece NVS; este modulo conhece o
 * NVS, mas nenhum default - so aplica overrides salvos e apaga chaves para
 * "restaurar". A chave de cada tempo e o proprio tranca_tempo_nome() (<= 15
 * caracteres, limite do NVS).
 *
 * O handle fica aberto do init em diante: a API do NVS e thread-safe, entao
 * console (e futuramente BLE/MQTT) podem salvar sem coordenar entre si.
 */

#include "nvs_controller.h"

#include <stdio.h>
#include "esp_err.h"
#include "nvs.h"
#include "nvs_flash.h"

#define NVS_NAMESPACE "tranca"

static nvs_handle_t s_nvs;
static bool s_pronto;

/* Inicializa a particao NVS e aplica os tempos salvos (ver nvs_controller.h).
 * Chamar antes de qualquer sequencia da tranca - e antes do BLE, que guarda a
 * calibracao de PHY e os bonds no mesmo NVS. */
void nvs_controller_init(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        /* particao cheia de paginas orfas ou de versao antiga: unico remedio e
         * apagar e recomecar (perde os overrides salvos, volta aos defaults) */
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);
    ESP_ERROR_CHECK(nvs_open(NVS_NAMESPACE, NVS_READWRITE, &s_nvs));
    s_pronto = true;

    /* aplica os overrides salvos; quem nao tem chave fica no default */
    for (int i = 0; i < TRANCA_TEMPO_COUNT; i++) {
        tranca_tempo_id_t id = (tranca_tempo_id_t)i;
        uint32_t ms;
        if (nvs_get_u32(s_nvs, tranca_tempo_nome(id), &ms) != ESP_OK) continue;
        if (tranca_tempo_set(id, ms)) {
            printf("[nvs] tempo %s = %u ms (default %u)\n", tranca_tempo_nome(id),
                   (unsigned)ms, (unsigned)tranca_tempo_default(id));
        } else {
            printf("[nvs] tempo %s salvo com valor invalido (%u ms) - mantendo default\n",
                   tranca_tempo_nome(id), (unsigned)ms);
        }
    }
}

/* Aplica o valor na tranca (com a validacao dela) e, so se aceito, persiste.
 * Assim o NVS nunca guarda um valor que o componente rejeitaria no boot. */
esp_err_t nvs_controller_tempo_salvar(tranca_tempo_id_t id, uint32_t ms)
{
    if (!s_pronto) return ESP_ERR_INVALID_STATE;
    if (!tranca_tempo_set(id, ms)) return ESP_ERR_INVALID_ARG;

    esp_err_t err = nvs_set_u32(s_nvs, tranca_tempo_nome(id), ms);
    if (err == ESP_OK) err = nvs_commit(s_nvs);
    return err;
}

/* Volta UM tempo ao default: reaplica o default em RAM e apaga a chave do NVS
 * ("sem chave" = default, entao um firmware novo com outro default vale). */
esp_err_t nvs_controller_tempo_restaurar(tranca_tempo_id_t id)
{
    if (!s_pronto) return ESP_ERR_INVALID_STATE;
    if (!tranca_tempo_set(id, tranca_tempo_default(id))) return ESP_ERR_INVALID_ARG;

    esp_err_t err = nvs_erase_key(s_nvs, tranca_tempo_nome(id));
    if (err == ESP_ERR_NVS_NOT_FOUND) return ESP_OK;   /* ja estava no default */
    if (err == ESP_OK) err = nvs_commit(s_nvs);
    return err;
}

/* Restaura todos os tempos, continuando mesmo se algum falhar; devolve o
 * ultimo erro encontrado (ESP_OK se todos passaram). */
esp_err_t nvs_controller_tempos_restaurar_todos(void)
{
    esp_err_t pior = ESP_OK;
    for (int i = 0; i < TRANCA_TEMPO_COUNT; i++) {
        esp_err_t err = nvs_controller_tempo_restaurar((tranca_tempo_id_t)i);
        if (err != ESP_OK) pior = err;
    }
    return pior;
}
