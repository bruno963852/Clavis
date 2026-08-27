/*
 * console_cmds.h - console de comandos da tranca (esp_console).
 *
 * Registra comandos que expõem a API do componente `tranca`. O registro é
 * compartilhado por todos os transportes: o REPL do USB Serial JTAG
 * (console_tranca_start) e o console BLE (ble_console_controller), que executa
 * as mesmas linhas via esp_console_run(). Digite `help` para ver tudo.
 */
#ifndef CONSOLE_CMDS_H
#define CONSOLE_CMDS_H

#ifdef __cplusplus
extern "C" {
#endif

/* Registra help + comandos da tranca no esp_console (idempotente; exige o
 * esp_console ja inicializado). Chamado pelo REPL USB e pelo console BLE. */
void console_registrar_comandos(void);

/* Sobe o REPL interativo do USB Serial JTAG (so se CONFIG_TRANCA_CONSOLE_ENABLED). */
void console_tranca_start(void);

#ifdef __cplusplus
}
#endif

#endif /* CONSOLE_CMDS_H */
