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

/* HMAC-SHA256 cru (32 bytes). Base do hex e da derivacao da chave do cfg. Em
 * qualquer falha o mac fica ZERADO - o chamador entao compara/decifra com uma
 * chave errada e falha (fail-closed), nunca aceita por omissao. */
static void hmac_raw(const char *key, const char *msg, size_t msg_len, unsigned char out[32])
{
    memset(out, 0, 32);
    size_t mac_len = 0;
    if (psa_crypto_init() != PSA_SUCCESS) return;
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_HMAC);
    psa_set_key_algorithm(&attr, PSA_ALG_HMAC(PSA_ALG_SHA_256));
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_SIGN_MESSAGE);
    mbedtls_svc_key_id_t kid = MBEDTLS_SVC_KEY_ID_INIT;
    if (psa_import_key(&attr, (const uint8_t *)key, strlen(key), &kid) == PSA_SUCCESS) {
        psa_mac_compute(kid, PSA_ALG_HMAC(PSA_ALG_SHA_256),
                        (const uint8_t *)msg, msg_len, out, 32, &mac_len);
        psa_destroy_key(kid);
    }
    psa_reset_key_attributes(&attr);
}

/* mbedTLS 4 / TF-PSA-Crypto: a API legada (mbedtls_md_hmac) nao existe mais; o
 * HMAC vai pela PSA Crypto (ver hmac_raw). A chave e a STRING (bytes ASCII),
 * exatamente como no signing.py. */
void cmd_verify_hmac_hex(const char *key, const char *msg, size_t msg_len, char out[65])
{
    unsigned char mac[32];
    hmac_raw(key, msg, msg_len, mac);
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out[2 * i]     = hex[mac[i] >> 4];
        out[2 * i + 1] = hex[mac[i] & 0x0f];
    }
    out[64] = 0;
}

/* Converte hex (2 chars por byte) para bytes. Retorna o numero de bytes, ou -1
 * se o texto nao for hex valido ou nao couber em `out`. */
static int de_hex(const char *hex, unsigned char *out, size_t out_sz)
{
    size_t n = strlen(hex);
    if (n % 2 || n / 2 > out_sz) return -1;
    for (size_t i = 0; i < n; i += 2) {
        int hi = -1, lo = -1;
        for (int k = 0; k < 2; k++) {
            char c = hex[i + k];
            int v = (c >= '0' && c <= '9') ? c - '0'
                  : (c >= 'a' && c <= 'f') ? c - 'a' + 10
                  : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
            if (v < 0) return -1;
            if (k == 0) hi = v; else lo = v;
        }
        out[i / 2] = (unsigned char)((hi << 4) | lo);
    }
    return (int)(n / 2);
}

bool cmd_verify_decifrar(const char *cmd_key, const char *iv_hex, const char *enc_hex,
                         const char *aad, char *out, size_t out_sz, const char **motivo)
{
    const char *m = "";
    bool ok = false;

    /* Chave do canal cfg DERIVADA da cmd_key: nunca usar a mesma chave para
     * assinar e cifrar. Igual ao _cfg_key() do signing.py. */
    unsigned char chave[32];
    hmac_raw(cmd_key, CMD_VERIFY_CFG_INFO, strlen(CMD_VERIFY_CFG_INFO), chave);

    unsigned char iv[12], ct[CMD_VERIFY_SEGREDO_MAX + 16];
    int iv_len = de_hex(iv_hex, iv, sizeof iv);
    int ct_len = de_hex(enc_hex, ct, sizeof ct);
    if (iv_len != (int)sizeof iv) { m = "iv invalido"; goto fim; }
    if (ct_len < 16)              { m = "cifrado invalido"; goto fim; }   /* < tag do GCM */

    if (psa_crypto_init() != PSA_SUCCESS) { m = "psa indisponivel"; goto fim; }
    psa_key_attributes_t attr = PSA_KEY_ATTRIBUTES_INIT;
    psa_set_key_type(&attr, PSA_KEY_TYPE_AES);
    psa_set_key_algorithm(&attr, PSA_ALG_GCM);
    psa_set_key_usage_flags(&attr, PSA_KEY_USAGE_DECRYPT);
    mbedtls_svc_key_id_t kid = MBEDTLS_SVC_KEY_ID_INIT;
    if (psa_import_key(&attr, chave, sizeof chave, &kid) != PSA_SUCCESS) {
        psa_reset_key_attributes(&attr);
        m = "falha ao importar chave"; goto fim;
    }
    size_t n = 0;
    /* O GCM autentica: chave errada, texto adulterado ou AAD (a operacao)
     * trocado -> erro aqui, nada e devolvido. */
    psa_status_t st = psa_aead_decrypt(kid, PSA_ALG_GCM, iv, (size_t)iv_len,
                                       (const uint8_t *)aad, strlen(aad),
                                       ct, (size_t)ct_len,
                                       (uint8_t *)out, out_sz - 1, &n);
    psa_destroy_key(kid);
    psa_reset_key_attributes(&attr);
    if (st != PSA_SUCCESS) { m = "decifra falhou (chave/dados)"; goto fim; }

    out[n] = 0;
    if (n == 0 || strlen(out) != n) { m = "segredo vazio ou com byte nulo"; goto fim; }
    ok = true;

fim:
    /* nao deixa a chave derivada na pilha */
    memset(chave, 0, sizeof chave);
    if (!ok && out_sz) out[0] = 0;
    if (motivo) *motivo = m;
    return ok;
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

    /* (b) logica, com hora injetada (independe do SNTP).
     *
     * Os nonces levam o numero da execucao: o cache de nonces e global e
     * sobrevive entre chamadas, entao nonces fixos fariam o 2o `hmac-test` do
     * mesmo boot falhar em "envelope valido aceito" com "nonce repetido" - o
     * anti-replay funcionando, mas parecendo um defeito. */
    static unsigned execucao;
    execucao++;
    char n[4][16];
    for (int i = 0; i < 4; i++) snprintf(n[i], sizeof n[i], "n%d-%u", i + 1, execucao);

    const long long AGORA = 1800000000LL;   /* um instante "sincronizado" qualquer */
    char env[256], cmd[CMD_VERIFY_CMD_MAX];
    const char *mot = "";
    bool logica = true;
#define CHECA(cond, nome) do { bool c_ = (cond); \
        printf("[cmd_verify] (b) %-36s %s%s%s\n", nome, c_ ? "OK" : "FALHOU", c_ ? "" : " -> ", c_ ? "" : mot); \
        logica = logica && c_; } while (0)

    montar_env(env, sizeof env, KEY, "dev-x", "UNLOCK", AGORA, n[0]);
    CHECA(cmd_verify_em("dev-x", KEY, env, strlen(env), (time_t)AGORA, cmd, sizeof cmd, &mot)
              && strcmp(cmd, "UNLOCK") == 0, "envelope valido aceito");
    CHECA(!cmd_verify_em("dev-x", KEY, env, strlen(env), (time_t)AGORA, cmd, sizeof cmd, &mot)
              && strcmp(mot, "nonce repetido (replay)") == 0, "replay do mesmo nonce recusado");
    montar_env(env, sizeof env, KEY, "dev-x", "UNLOCK", AGORA, n[1]);
    CHECA(!cmd_verify_em("dev-x", KEY, env, strlen(env), (time_t)(AGORA + 31), cmd, sizeof cmd, &mot)
              && strcmp(mot, "timestamp fora da janela") == 0, "ts fora da janela recusado");
    montar_env(env, sizeof env, KEY, "dev-x", "UNLOCK", AGORA, n[2]);
    env[strlen(env) - 3] ^= 1;   /* adultera o ultimo char da assinatura */
    CHECA(!cmd_verify_em("dev-x", KEY, env, strlen(env), (time_t)AGORA, cmd, sizeof cmd, &mot)
              && strcmp(mot, "assinatura invalida") == 0, "assinatura adulterada recusada");
    montar_env(env, sizeof env, KEY, "dev-x", "UNLOCK", AGORA, n[3]);
    CHECA(!cmd_verify_em("dev-OUTRO", KEY, env, strlen(env), (time_t)AGORA, cmd, sizeof cmd, &mot)
              && strcmp(mot, "assinatura invalida") == 0, "assinatura de outro device recusada");
    CHECA(!cmd_verify_em("dev-x", KEY, env, strlen(env), (time_t)1000, cmd, sizeof cmd, &mot)
              && strcmp(mot, "relogio nao sincronizado") == 0, "relogio nao sincronizado recusa");
#undef CHECA

    /* (c) cifra do cfg: vetor gerado pelo signing.py (encrypt_secret com IV
     * fixo). Se falhar, a derivacao da chave ou o formato divergiu do Python. */
    static const char *IV  = "000102030405060708090a0b";
    static const char *ENC = "4abe9fbe22b8c475daa6b394f0cb7ab12bb542c6";
    char segredo[CMD_VERIFY_SEGREDO_MAX];
    const char *mc = "";
    bool cifra = cmd_verify_decifrar(KEY, IV, ENC, "user-add", segredo, sizeof segredo, &mc)
                 && strcmp(segredo, "4821") == 0;
    printf("[cmd_verify] (c) decifra vs signing.py: %s (obtido \"%s\"%s%s)\n",
           cifra ? "OK" : "FALHOU", cifra ? segredo : "", cifra ? "" : " motivo: ", cifra ? "" : mc);
    /* a tag do GCM tem de rejeitar AAD trocado (criptograma movido de operacao) */
    bool cifra_aad = !cmd_verify_decifrar(KEY, IV, ENC, "visit-add", segredo, sizeof segredo, &mc);
    printf("[cmd_verify] (c) AAD trocado recusado:  %s\n", cifra_aad ? "OK" : "FALHOU");

    bool ok = interop && logica && cifra && cifra_aad;
    printf("[cmd_verify] selftest: %s\n", ok ? "OK" : "FALHOU");
    return ok;
}
