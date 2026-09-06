/*
 * cfg_handler.c - executa as operacoes de configuracao recebidas por MQTT.
 *
 * O agente entrega aqui o payload JA VERIFICADO (assinatura, frescor e nonce
 * conferidos por cmd_verify). Este modulo so precisa: (1) fazer o parse do
 * JSON da operacao; (2) decifrar o segredo quando a operacao carrega uma senha
 * nova; (3) chamar a API publica da tranca; (4) montar a resposta do cfg/res.
 *
 * Por que a senha vem cifrada: `user-add`, `visit-add` e `admin-set` levam uma
 * senha NOVA, que abre a porta. Enquanto o broker roda sem TLS, um envelope
 * apenas assinado seria legivel por quem esta na rede e pelo proprio broker.
 * As demais operacoes nao transmitem segredo nenhum - a senha do admin ja vive
 * no NVS do ESP e o componente a usa internamente (tranca_*_admin).
 *
 * As operacoes que mexem no teclado bloqueiam por segundos; o chamador e a task
 * "mqttag", nunca o handler do cliente MQTT.
 */

#include "cfg_handler.h"
#include "cmd_verify.h"
#include "nvs_controller.h"
#include "tranca.h"

#include <stdio.h>
#include <string.h>
#include "cJSON.h"
#include "esp_err.h"

/* Resposta padronizada do cfg/res. `detalhe` explica o "porque" quando falha e
 * o "o que" quando da certo (a UI mostra direto). */
static bool responder(char *res, size_t res_sz, const char *op, bool ok, const char *detalhe)
{
    snprintf(res, res_sz, "{\"op\":\"%s\",\"ok\":%s,\"detalhe\":\"%s\"}",
             op, ok ? "true" : "false", detalhe);
    return ok;
}

/* Le um inteiro obrigatorio do payload. false se ausente, nao numerico ou fora
 * de [min,max] - a validacao acontece ANTES de qualquer coisa chegar ao teclado. */
static bool ler_int(const cJSON *root, const char *campo, int min, int max, int *out)
{
    const cJSON *j = cJSON_GetObjectItemCaseSensitive(root, campo);
    if (!cJSON_IsNumber(j)) return false;
    int v = j->valueint;
    if (v < min || v > max) return false;
    *out = v;
    return true;
}

/* Decifra a senha nova da operacao (campos iv/enc). O nome da operacao entra
 * como AAD, entao um criptograma nao pode ser movido de `user-add` para
 * `admin-set`. Sem os campos, ou com tag invalida, falha. */
static bool ler_senha(const cJSON *root, const char *op, const char *cmd_key,
                      char *out, size_t out_sz, const char **motivo)
{
    const cJSON *jiv  = cJSON_GetObjectItemCaseSensitive(root, "iv");
    const cJSON *jenc = cJSON_GetObjectItemCaseSensitive(root, "enc");
    if (!cJSON_IsString(jiv) || !cJSON_IsString(jenc)) {
        *motivo = "senha cifrada ausente";
        return false;
    }
    return cmd_verify_decifrar(cmd_key, jiv->valuestring, jenc->valuestring,
                               op, out, out_sz, motivo);
}

/* Senha de cadastro da FR10: EXATAMENTE 6 digitos.
 *
 * Confirmado na bancada (2026-09-05): cadastrar com 4 digitos executa a
 * sequencia inteira, a tranca aceita as teclas e nao reclama - mas NAO grava a
 * senha, e a senha nova nao abre a porta. Como o cadastro nao tem oraculo, o
 * firmware "acha" que deu certo. Por isso a validacao acontece AQUI, antes de
 * acionar o teclado, em vez de deixar a fechadura descartar em silencio.
 * (A senha de fabrica do admin, "1234", tem 4 digitos e continua ABRINDO - o
 * limite vale para o CADASTRO de senha nova, nao para digitar uma existente.
 * O selftest sempre usou 6 digitos, e por isso passava enquanto o cadastro de
 * 4 digitos falhava silenciosamente.) */
#define SENHA_DIGITOS 6

static bool senha_valida(const char *s)
{
    if (strlen(s) != SENHA_DIGITOS) return false;
    for (size_t i = 0; i < SENHA_DIGITOS; i++)
        if (s[i] < '0' || s[i] > '9') return false;
    return true;
}

bool cfg_handler_executar(const char *payload, const char *cmd_key,
                          char *res, size_t res_sz)
{
    cJSON *root = cJSON_Parse(payload);
    if (!root) return responder(res, res_sz, "?", false, "json da operacao invalido");

    const cJSON *jop = cJSON_GetObjectItemCaseSensitive(root, "op");
    if (!cJSON_IsString(jop) || jop->valuestring[0] == 0) {
        cJSON_Delete(root);
        return responder(res, res_sz, "?", false, "campo op ausente");
    }
    /* copia: `res` pode ser montado depois de liberar o cJSON */
    char op[32];
    strncpy(op, jop->valuestring, sizeof op - 1);
    op[sizeof op - 1] = 0;

    bool ok = false;
    const char *det = "";
    char senha[CMD_VERIFY_SEGREDO_MAX];
    int arg = 0;

    if (strcmp(op, "user-add") == 0 || strcmp(op, "visit-add") == 0 ||
        strcmp(op, "admin-set") == 0) {
        const char *motivo = "";
        if (!ler_senha(root, op, cmd_key, senha, sizeof senha, &motivo)) {
            det = motivo;
        } else if (!senha_valida(senha)) {
            det = "senha invalida (a FR10 exige exatamente 6 digitos)";
        } else if (strcmp(op, "user-add") == 0) {
            ok = tranca_cadastrar_usuario(senha);
            det = ok ? "sequencia de cadastro executada" : "nao executou (ocupada/porta/colisao)";
        } else if (strcmp(op, "visit-add") == 0) {
            ok = tranca_cadastrar_visitante(senha);
            det = ok ? "sequencia de cadastro executada" : "nao executou (ocupada/porta/colisao)";
        } else {
            /* admin-set tambem atualiza a senha registrada no firmware (e o NVS,
             * pelo callback de persistencia) - o componente cuida disso. */
            ok = tranca_set_admin(senha);
            det = ok ? "senha do admin alterada e persistida" : "nao executou (ocupada/porta/colisao)";
        }
        memset(senha, 0, sizeof senha);   /* nao deixa a senha na pilha */

    } else if (strcmp(op, "user-del") == 0 || strcmp(op, "visit-del") == 0) {
        if (!ler_int(root, "pos", 1, 4, &arg)) {
            det = "posicao invalida (1 a 4)";
        } else {
            ok = (strcmp(op, "user-del") == 0) ? tranca_apagar_usuario(arg)
                                               : tranca_apagar_visitante(arg);
            det = ok ? "sequencia de exclusao executada" : "nao executou (ocupada/porta/colisao)";
        }

    } else if (strcmp(op, "user-del-all") == 0) {
        ok = tranca_apagar_usuarios_todos();
        det = ok ? "todos os usuarios apagados" : "nao executou (ocupada/porta/colisao)";

    } else if (strcmp(op, "visit-del-all") == 0) {
        ok = tranca_apagar_visitantes_todos();
        det = ok ? "todos os visitantes apagados" : "nao executou (ocupada/porta/colisao)";

    } else if (strcmp(op, "travauto") == 0) {
        const cJSON *jon = cJSON_GetObjectItemCaseSensitive(root, "ativar");
        if (!cJSON_IsBool(jon)) {
            det = "campo ativar (bool) ausente";
        } else {
            /* usa a senha do admin do NVS: nao precisa trafegar pela rede */
            ok = tranca_travamento_auto_admin(cJSON_IsTrue(jon));
            det = ok ? (cJSON_IsTrue(jon) ? "travamento automatico ligado"
                                          : "travamento automatico desligado")
                     : "nao executou (ocupada/porta/colisao)";
        }

    } else if (strcmp(op, "volume") == 0) {
        if (!ler_int(root, "passos", -10, 10, &arg) || arg == 0) {
            det = "passos invalido (-10 a 10, != 0)";
        } else {
            ok = tranca_volume(arg);
            det = ok ? "volume ajustado" : "nao executou (ocupada/colisao)";
        }

    } else if (strcmp(op, "tempo") == 0) {
        const cJSON *jnome = cJSON_GetObjectItemCaseSensitive(root, "nome");
        tranca_tempo_id_t id;
        if (!cJSON_IsString(jnome) || !tranca_tempo_por_nome(jnome->valuestring, &id)) {
            det = "nome de tempo desconhecido";
        } else if (cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(root, "default"))) {
            ok = nvs_controller_tempo_restaurar(id) == ESP_OK;
            det = ok ? "tempo restaurado ao default" : "falha ao restaurar no NVS";
        } else if (!ler_int(root, "ms", 1, 60000, &arg)) {
            det = "ms invalido (1 a 60000)";
        } else {
            /* nao toca no teclado: so ajusta e persiste (nao pode falhar por ocupacao) */
            ok = nvs_controller_tempo_salvar(id, (uint32_t)arg) == ESP_OK;
            det = ok ? "tempo ajustado e salvo" : "valor rejeitado ou falha no NVS";
        }

    } else if (strcmp(op, "tempo-default") == 0) {
        ok = nvs_controller_tempos_restaurar_todos() == ESP_OK;
        det = ok ? "todos os tempos restaurados" : "falha ao restaurar no NVS";

    } else if (strcmp(op, "reset") == 0) {
        /* DESTRUTIVO: volta o admin para a senha de fabrica e apaga todas as
         * senhas. Usa a senha do admin ja registrada; nada trafega. */
        ok = tranca_reset();
        det = ok ? "estado inicial restaurado (admin 1234, sem senhas)"
                 : "nao executou (ocupada/porta/colisao)";

    } else {
        det = "operacao desconhecida";
    }

    cJSON_Delete(root);
    return responder(res, res_sz, op, ok, det);
}
