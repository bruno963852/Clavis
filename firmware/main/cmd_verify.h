/*
 * cmd_verify.h - verificacao anti-replay dos comandos MQTT (fase 5, lado ESP).
 *
 * Espelha web/backend/app/signing.py (a REFERENCIA do formato). O envelope
 * {"cmd","ts","nonce","sig"} publicado em tranca/{id}/set so e aceito se
 * sig == HMAC-SHA256(cmd_key, "device_id\ncmd\nts\nnonce"), |agora - ts| <=
 * janela e o nonce nao foi visto. Um broker/DB comprometido nao consegue mandar
 * a tranca abrir nem repetir um comando antigo.
 */
#ifndef CMD_VERIFY_H
#define CMD_VERIFY_H

#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CMD_VERIFY_JANELA_S 30   /* frescor do ts: mesma janela do signing.py */
#define CMD_VERIFY_CMD_MAX  16   /* "UNLOCK"/"LOCK" cabem folgados          */

/* --- Canal de configuracao (cfg/set) ----------------------------------
 *
 * O cfg usa o MESMO envelope assinado do `set`; o que muda e o conteudo do
 * campo "cmd": em vez de "UNLOCK", ele carrega o JSON da operacao COMO STRING
 * (ex.: "{\"op\":\"user-add\",\"iv\":\"..\",\"enc\":\"..\"}"). Assinar uma
 * unica string evita o problema de canonicalizacao de JSON (os dois lados
 * teriam de serializar identicamente, byte a byte, para o HMAC bater), entao
 * cmd_verify continua valendo sem alteracao - so o buffer e maior.
 *
 * Senhas novas (user-add/visit-add/admin-set) NAO viajam em claro: vao num
 * campo cifrado com AES-256-GCM, cuja chave e DERIVADA da cmd_key. Sem TLS no
 * broker (dev), isso e o que impede quem esta na rede - e o proprio broker - de
 * ler a senha que abre a porta. Com TLS depois, vira defesa em profundidade. */
#define CMD_VERIFY_PAYLOAD_MAX 320   /* JSON da operacao cfg, como string    */
#define CMD_VERIFY_SEGREDO_MAX 32    /* senha da FR10: poucos digitos        */
#define CMD_VERIFY_CFG_INFO "clavis-cfg-v1"  /* rotulo da derivacao da chave */

/* Verifica o envelope `json` (len bytes) para este device/chave, usando `agora`
 * como hora atual (injetavel para teste). Em sucesso copia o comando para
 * cmd_out e REGISTRA o nonce (nao aceita de novo). Em falha, *motivo aponta
 * para uma string estatica com a razao (auditoria). Chamar de uma task. */
bool cmd_verify_em(const char *device_id, const char *cmd_key,
                   const char *json, size_t len, time_t agora,
                   char *cmd_out, size_t cmd_sz, const char **motivo);

/* Idem, com agora = time(NULL). Se o relogio nao foi sincronizado (SNTP), a
 * verificacao FALHA (fail-closed). */
bool cmd_verify(const char *device_id, const char *cmd_key,
                const char *json, size_t len,
                char *cmd_out, size_t cmd_sz, const char **motivo);

/* HMAC-SHA256(key, msg) em hex minusculo (64 chars + NUL em out). */
void cmd_verify_hmac_hex(const char *key, const char *msg, size_t msg_len, char out[65]);

/* Decifra um campo secreto do cfg (AES-256-GCM). `iv_hex` tem 12 bytes em hex e
 * `enc_hex` e o criptograma seguido da tag de autenticacao, tambem em hex; `aad`
 * e o dado autenticado mas nao cifrado (usamos o nome da operacao, para o
 * criptograma nao poder ser movido de um `op` para outro). A chave e
 * HMAC-SHA256(cmd_key, CMD_VERIFY_CFG_INFO) - derivada, para nunca reusar a
 * chave de assinatura na cifra. Escreve a senha em `out` (NUL-terminada).
 * Retorna false em qualquer inconsistencia (a tag do GCM detecta adulteracao),
 * com *motivo apontando para uma string estatica. */
bool cmd_verify_decifrar(const char *cmd_key, const char *iv_hex, const char *enc_hex,
                         const char *aad, char *out, size_t out_sz, const char **motivo);

/* Autoteste on-device: (a) HMAC de um vetor conhecido bate com o calculado pelo
 * signing.py no host (interoperabilidade do formato canonico); (b) a logica
 * aceita envelope valido e recusa replay, ts fora da janela, assinatura
 * adulterada, outro device e relogio nao sincronizado. Imprime o relatorio. */
bool cmd_verify_selftest(void);

#ifdef __cplusplus
}
#endif

#endif /* CMD_VERIFY_H */
