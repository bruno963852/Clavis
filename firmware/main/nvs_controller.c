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
#include <string.h>
#include "esp_err.h"
#include "nvs.h"
#include "nvs_flash.h"

#define NVS_NAMESPACE "tranca"

/* Chaves (<= 15 caracteres, limite do NVS). Os tempos usam tranca_tempo_nome(). */
#define NVS_KEY_ADMIN "senha_admin"

static nvs_handle_t s_nvs;
static bool s_pronto;

/* Callback de persistencia da senha do admin: gravado no componente tranca
 * DEPOIS da carga do boot. Grava a nova senha no NVS. Nao imprime a senha
 * (segredo). Roda no contexto de quem alterou a senha (task tranca/console). */
static void admin_persist_cb(const char *senha)
{
    if (!s_pronto) return;
    esp_err_t err = nvs_set_str(s_nvs, NVS_KEY_ADMIN, senha);
    if (err == ESP_OK) err = nvs_commit(s_nvs);
    if (err != ESP_OK)
        printf("[nvs] falha ao salvar senha do admin: %s\n", esp_err_to_name(err));
}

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

    /* Senha do admin: carrega a salva (se houver) ANTES de registrar o callback,
     * para a propria carga nao regravar o valor lido. Sem chave = fica no default
     * de fabrica do componente. Nao imprime a senha (segredo). */
    char senha[13];
    size_t slen = sizeof(senha);
    if (nvs_get_str(s_nvs, NVS_KEY_ADMIN, senha, &slen) == ESP_OK) {
        tranca_set_senha_admin(senha);
        printf("[nvs] senha do admin carregada do NVS\n");
    }
    tranca_senha_admin_persistir_registrar(admin_persist_cb);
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

/* ===================================================================== */
/*  Provisao do agente remoto (Wi-Fi + MQTT) - ver nvs_controller.h       */
/* ===================================================================== */

#define NVS_KEY_WIFI_SSID  "wifi_ssid"
#define NVS_KEY_WIFI_PASS  "wifi_pass"
#define NVS_KEY_MQTT_HOST  "mqtt_host"
#define NVS_KEY_MQTT_PORT  "mqtt_port"
#define NVS_KEY_MQTT_DEVID "mqtt_devid"
#define NVS_KEY_MQTT_SEC   "mqtt_secret"
#define NVS_KEY_CMD_KEY    "cmd_key"

/* Le uma string do NVS; false se a chave nao existe ou o buffer e curto.
 * `vazio_ok` aceita string vazia (ex.: senha de rede aberta). */
static bool str_get(const char *key, char *out, size_t sz, bool vazio_ok)
{
    if (!s_pronto || !out || sz == 0) return false;
    out[0] = 0;
    size_t len = sz;
    if (nvs_get_str(s_nvs, key, out, &len) != ESP_OK) { out[0] = 0; return false; }
    return vazio_ok || out[0] != 0;
}

/* Valida o tamanho (min..max) de uma string de provisao. */
static bool tam_ok(const char *s, size_t min, size_t max)
{
    size_t n = s ? strlen(s) : 0;
    return n >= min && n <= max;
}

esp_err_t nvs_controller_wifi_salvar(const char *ssid, const char *senha)
{
    if (!s_pronto) return ESP_ERR_INVALID_STATE;
    const char *pw = senha ? senha : "";
    if (!tam_ok(ssid, 1, 32) || !tam_ok(pw, 0, 64)) return ESP_ERR_INVALID_ARG;
    esp_err_t e = nvs_set_str(s_nvs, NVS_KEY_WIFI_SSID, ssid);
    if (e == ESP_OK) e = nvs_set_str(s_nvs, NVS_KEY_WIFI_PASS, pw);
    if (e == ESP_OK) e = nvs_commit(s_nvs);
    return e;
}

bool nvs_controller_wifi_get(char *ssid, size_t ssid_sz, char *senha, size_t senha_sz)
{
    if (!str_get(NVS_KEY_WIFI_SSID, ssid, ssid_sz, false)) return false;
    str_get(NVS_KEY_WIFI_PASS, senha, senha_sz, true);   /* pode ser vazia (rede aberta) */
    return true;
}

esp_err_t nvs_controller_mqtt_broker_salvar(const char *host, uint16_t porta)
{
    if (!s_pronto) return ESP_ERR_INVALID_STATE;
    if (!tam_ok(host, 1, 63) || porta == 0) return ESP_ERR_INVALID_ARG;
    esp_err_t e = nvs_set_str(s_nvs, NVS_KEY_MQTT_HOST, host);
    if (e == ESP_OK) e = nvs_set_u16(s_nvs, NVS_KEY_MQTT_PORT, porta);
    if (e == ESP_OK) e = nvs_commit(s_nvs);
    return e;
}

bool nvs_controller_mqtt_broker_get(char *host, size_t host_sz, uint16_t *porta)
{
    if (!str_get(NVS_KEY_MQTT_HOST, host, host_sz, false)) return false;
    uint16_t p;
    if (nvs_get_u16(s_nvs, NVS_KEY_MQTT_PORT, &p) != ESP_OK || p == 0) p = 1883;
    if (porta) *porta = p;
    return true;
}

esp_err_t nvs_controller_mqtt_cred_salvar(const char *device_id, const char *segredo,
                                          const char *cmd_key)
{
    if (!s_pronto) return ESP_ERR_INVALID_STATE;
    if (!tam_ok(device_id, 1, 63) || !tam_ok(segredo, 1, 63) || !tam_ok(cmd_key, 1, 79))
        return ESP_ERR_INVALID_ARG;
    esp_err_t e = nvs_set_str(s_nvs, NVS_KEY_MQTT_DEVID, device_id);
    if (e == ESP_OK) e = nvs_set_str(s_nvs, NVS_KEY_MQTT_SEC, segredo);
    if (e == ESP_OK) e = nvs_set_str(s_nvs, NVS_KEY_CMD_KEY, cmd_key);
    if (e == ESP_OK) e = nvs_commit(s_nvs);
    return e;
}

bool nvs_controller_mqtt_cred_get(char *device_id, size_t id_sz, char *segredo, size_t seg_sz,
                                  char *cmd_key, size_t key_sz)
{
    return str_get(NVS_KEY_MQTT_DEVID, device_id, id_sz, false) &&
           str_get(NVS_KEY_MQTT_SEC, segredo, seg_sz, false) &&
           str_get(NVS_KEY_CMD_KEY, cmd_key, key_sz, false);
}
