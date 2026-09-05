/*
 * cmd_verify.c - verificacao anti-replay dos comandos MQTT (fase 5, lado ESP).
 *
 * Espelho de web/backend/app/signing.py (a REFERENCIA do formato). O backend
 * publica em tranca/{id}/set:
 *   {"cmd": "UNLOCK", "ts": <unix>, "nonce": "<hex>", "sig": "<hmac_sha256_hex>"}
 * com sig = HMAC-SHA256(cmd_key, "device_id\ncmd\nts\nnonce"). Aceitar SO se:
 *   1. JSON e campos validos;
 *   2. relogio sincronizado (sem SNTP time() esta em 1970 -> recusa: fail-closed);
 *   3. |agora - ts| <= CMD_VERIFY_JANELA_S (frescor);
 *   4. nonce nao visto (cache circular; so precisa cobrir a janela);
 *   5. HMAC confere (comparacao em tempo constante).
 * O device_id no canonico amarra a assinatura A ESTA tranca. O nonce so e
 * registrado DEPOIS de a assinatura conferir (um atacante nao "queima" nonces
 * mandando lixo). HMAC via PSA Crypto (mbedTLS 4, ja no IDF); JSON via cJSON.
 */

#include "cmd_verify.h"

#include <stdio.h>
#include <string.h>
#include "cJSON.h"
#include "psa/crypto.h"   /* HMAC via PSA (mbedTLS 4: nao ha mais mbedtls_md_hmac) */

#define NONCE_MAX    40            /* nonce do backend = 32 hex; folga           */
#define NONCE_CACHE  32            /* nonces recentes (cobre a janela de sobra)  */
#define HORA_MINIMA  1700000000LL  /* ~nov/2023: abaixo disso o relogio nao foi acertado */

static char s_nonces[NONCE_CACHE][NONCE_MAX];
static int  s_nonce_head;

void cmd_verify_hmac_hex(const char *key, const char *msg, size_t msg_len, char out[65])
{
    /* mbedTLS 4 / TF-PSA-Crypto: a API legada (mbedtls_md_hmac) nao existe mais;
     * o HMAC vai pela PSA Crypto. psa_crypto_init() e idempotente. Em qualquer
     * falha o mac fica zerado -> a comparacao com a assinatura recebida falha
     * (fail-closed). A chave e a STRING (bytes ASCII), igual ao signing.py. */
    unsigned char mac[32] = { 0 };
    size_t mac_len = 0;
    if (psa_crypto_init() == PSA_SUCCESS) {
        psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
        psa_set_key_type(&attr, PSA_KEY_TYPE_HMAC);
        psa_set_key_algorithm(&attr, PSA_ALG_HMAC(PSA_ALG_SHA_256));
        psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_MESSAGE);
        mbedtls_svc_key_id_t kid = MBEDTLS_SVC_KEY_ID_INIT;
        if (psa_import_key(&attr, (const uint8_t *)key, strlen(key), &kid) == PSA_SUCCESS) {
            psa_mac_compute(kid, PSA_ALG_HMAC(PSA_ALG_SHA_256),
                            (const uint8_t *)msg, msg_len, mac, sizeof mac, &mac_len);
            psa_destroy_key(kid);
        }
        psa_reset_key_attributes(&attr);
    }
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out[2 * i]     = hex[mac[i] >> 4];
        out[2 * i + 1] = hex[mac[i] & 0x0f];
    }
    out[64] = 0;
}

/* Comparacao em tempo constante: nao vaza por timing quantos chars bateram. */
static bool iguais_ct(const char *a, const char *b)
{
    size_t la = strlen(a), lb = strlen(b);
    if (la != lb) return false;
    unsigned d = 0;
    for (size_t i = 0; i < la; i++) d |= (unsigned)(a[i] ^ b[i]);
    return d == 0;
}

/* true se o nonce esta no cache de recentes (= replay). */
static bool nonce_visto(const char *n)
{
    for (int i = 0; i < NONCE_CACHE; i++)
        if (s_nonces[i][0] && strcmp(s_nonces[i], n) == 0) return true;
    return false;
}

/* Guarda o nonce no anel (o mais antigo e sobrescrito). */
static void nonce_registrar(const char *n)
{
    strncpy(s_nonces[s_nonce_head], n, NONCE_MAX - 1);
    s_nonces[s_nonce_head][NONCE_MAX - 1] = 0;
    s_nonce_head = (s_nonce_head + 1) % NONCE_CACHE;
}

bool cmd_verify_em(const char *device_id, const char *cmd_key,
                   const char *json, size_t len, time_t agora,
                   char *cmd_out, size_t cmd_sz, const char **motivo)
{
    const char *m = "";
    bool ok = false;

    cJSON *root = cJSON_ParseWithLength(json, len);
    if (!root) { m = "json invalido"; goto fim; }

    const cJSON *jcmd   = cJSON_GetObjectItemCaseSensitive(root, "cmd");
    const cJSON *jts    = cJSON_GetObjectItemCaseSensitive(root, "ts");
    const cJSON *jnonce = cJSON_GetObjectItemCaseSensitive(root, "nonce");
    const cJSON *jsig   = cJSON_GetObjectItemCaseSensitive(root, "sig");
    if (!cJSON_IsString(jcmd) || !cJSON_IsNumber(jts) ||
        !cJSON_IsString(jnonce) || !cJSON_IsString(jsig)) {
        m = "campos faltando/invalidos"; goto fim;
    }
    const char *cmd = jcmd->valuestring, *nonce = jnonce->valuestring, *sig = jsig->valuestring;
    long long ts = (long long)jts->valuedouble;
    if (strlen(cmd) == 0 || strlen(cmd) >= cmd_sz ||
        strlen(nonce) == 0 || strlen(nonce) >= NONCE_MAX || strlen(sig) != 64) {
        m = "tamanhos invalidos"; goto fim;
    }
    if ((long long)agora < HORA_MINIMA) { m = "relogio nao sincronizado"; goto fim; }
    long long delta = (long long)agora - ts;
    if (delta < 0) delta = -delta;
    if (delta > CMD_VERIFY_JANELA_S) { m = "timestamp fora da janela"; goto fim; }
    if (nonce_visto(nonce)) { m = "nonce repetido (replay)"; goto fim; }

    /* canonico IDENTICO ao signing.py: device_id\ncmd\nts\nnonce */
    char canon[256];
    int n = snprintf(canon, sizeof canon, "%s\n%s\n%lld\n%s", device_id, cmd, ts, nonce);
    if (n < 0 || n >= (int)sizeof canon) { m = "canonico grande demais"; goto fim; }
    char esperado[65];
    cmd_verify_hmac_hex(cmd_key, canon, (size_t)n, esperado);
    if (!iguais_ct(esperado, sig)) { m = "assinatura invalida"; goto fim; }

    nonce_registrar(nonce);   /* so apos conferir: atacante nao queima nonces */
    strncpy(cmd_out, cmd, cmd_sz - 1);
    cmd_out[cmd_sz - 1] = 0;
    ok = true;

fim:
    if (root) cJSON_Delete(root);
    if (motivo) *motivo = m;
    return ok;
}

bool cmd_verify(const char *device_id, const char *cmd_key,
                const char *json, size_t len,
                char *cmd_out, size_t cmd_sz, const char **motivo)
{
    return cmd_verify_em(device_id, cmd_key, json, len, time(NULL), cmd_out, cmd_sz, motivo);
}

/* Monta um envelope assinado (para o autoteste): mesma conta que o backend faz. */
static int montar_env(char *env, size_t sz, const char *key, const char *dev,
                      const char *cmd, long long ts, const char *nonce)
{
    char canon[160], sig[65];
    int n = snprintf(canon, sizeof canon, "%s\n%s\n%lld\n%s", dev, cmd, ts, nonce);
    cmd_verify_hmac_hex(key, canon, (size_t)n, sig);
    return snprintf(env, sz, "{\"cmd\":\"%s\",\"ts\":%lld,\"nonce\":\"%s\",\"sig\":\"%s\"}",
                    cmd, ts, nonce, sig);
}

bool cmd_verify_selftest(void)
{
    /* (a) interoperabilidade: vetor calculado no host com o signing.py. Se falhar,
     * o formato canonico divergiu entre C e Python. */
    static const char *KEY = "chave-teste";
    static const char *MSG = "tranca-fr10-a1b2\nUNLOCK\n1000\nabc";
    /* hmac.new(b"chave-teste", b"tranca-fr10-a1b2\nUNLOCK\n1000\nabc", sha256) */
    static const char *ESPERADO = "830651cfd3d71c9201f456bafcb2d3cdc6f5db56af40d1564e70938192649254";
    char hex[65];
    cmd_verify_hmac_hex(KEY, MSG, strlen(MSG), hex);
    bool interop = strcmp(hex, ESPERADO) == 0;
    printf("[cmd_verify] (a) HMAC vs signing.py: %s\n    obtido   %s\n    esperado %s\n",
           interop ? "OK" : "FALHOU", hex, ESPERADO);

    /* (b) logica, com hora injetada (independe do SNTP) */
    const long long AGORA = 1800000000LL;   /* um instante "sincronizado" qualquer */
    char env[256], cmd[CMD_VERIFY_CMD_MAX];
    const char *mot = "";
    bool logica = true;
#define CHECA(cond, nome) do { bool c_ = (cond); \
        printf("[cmd_verify] (b) %-36s %s%s%s\n", nome, c_ ? "OK" : "FALHOU", c_ ? "" : " -> ", c_ ? "" : mot); \
        logica = logica && c_; } while (0)

    montar_env(env, sizeof env, KEY, "dev-x", "UNLOCK", AGORA, "n1");
    CHECA(cmd_verify_em("dev-x", KEY, env, strlen(env), (time_t)AGORA, cmd, sizeof cmd, &mot)
              && strcmp(cmd, "UNLOCK") == 0, "envelope valido aceito");
    CHECA(!cmd_verify_em("dev-x", KEY, env, strlen(env), (time_t)AGORA, cmd, sizeof cmd, &mot)
              && strcmp(mot, "nonce repetido (replay)") == 0, "replay do mesmo nonce recusado");
    montar_env(env, sizeof env, KEY, "dev-x", "UNLOCK", AGORA, "n2");
    CHECA(!cmd_verify_em("dev-x", KEY, env, strlen(env), (time_t)(AGORA + 31), cmd, sizeof cmd, &mot)
              && strcmp(mot, "timestamp fora da janela") == 0, "ts fora da janela recusado");
    montar_env(env, sizeof env, KEY, "dev-x", "UNLOCK", AGORA, "n3");
    env[strlen(env) - 3] ^= 1;   /* adultera o ultimo char da assinatura */
    CHECA(!cmd_verify_em("dev-x", KEY, env, strlen(env), (time_t)AGORA, cmd, sizeof cmd, &mot)
              && strcmp(mot, "assinatura invalida") == 0, "assinatura adulterada recusada");
    montar_env(env, sizeof env, KEY, "dev-x", "UNLOCK", AGORA, "n4");
    CHECA(!cmd_verify_em("dev-OUTRO", KEY, env, strlen(env), (time_t)AGORA, cmd, sizeof cmd, &mot)
              && strcmp(mot, "assinatura invalida") == 0, "assinatura de outro device recusada");
    CHECA(!cmd_verify_em("dev-x", KEY, env, strlen(env), (time_t)1000, cmd, sizeof cmd, &mot)
              && strcmp(mot, "relogio nao sincronizado") == 0, "relogio nao sincronizado recusa");
#undef CHECA

    bool ok = interop && logica;
    printf("[cmd_verify] selftest: %s\n", ok ? "OK" : "FALHOU");
    return ok;
}
