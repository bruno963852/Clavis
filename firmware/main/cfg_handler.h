/*
 * cfg_handler.h - execucao das operacoes de configuracao vindas do MQTT.
 *
 * Recebe o payload JA VERIFICADO (assinatura + frescor + nonce conferidos pelo
 * cmd_verify) do topico tranca/{id}/cfg/set, decifra o segredo quando houver e
 * chama a API publica da tranca. Devolve o JSON de resposta que o agente
 * publica em tranca/{id}/cfg/res.
 *
 * Separado do mqtt_agent por responsabilidade: o agente cuida do transporte
 * (conexao, topicos, fila); aqui mora a traducao "operacao -> API da tranca".
 * Nao conhece MQTT nem rede.
 */
#ifndef CFG_HANDLER_H
#define CFG_HANDLER_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Executa uma operacao de configuracao.
 *
 * `payload` e o JSON da operacao (o conteudo do campo "cmd" do envelope, ja
 * verificado): {"op":"...", ...campos, "iv":"..","enc":".."}. `cmd_key` e usada
 * apenas para DECIFRAR o segredo (a verificacao da assinatura ja aconteceu
 * antes). `res` recebe um JSON pronto para o cfg/res, sempre preenchido:
 *   {"op":"user-add","ok":true,"detalhe":"..."}
 *
 * Retorna o mesmo que o campo `ok`. Operacoes que mexem no teclado BLOQUEIAM
 * ate a task "tranca" terminar a sequencia (segundos), entao chamar de uma task
 * propria - nunca do handler do cliente MQTT.
 *
 * Atencao ao significado de ok=true nas operacoes de cadastro: a sequencia foi
 * executada ate o fim; a FR10 nao confirma que gravou a senha (ver tranca.h). */
bool cfg_handler_executar(const char *payload, const char *cmd_key,
                          char *res, size_t res_sz);

#ifdef __cplusplus
}
#endif

#endif /* CFG_HANDLER_H */
