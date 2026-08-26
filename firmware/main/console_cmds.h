/*
 * console_cmds.h - console de comandos da tranca sobre o USB Serial JTAG.
 *
 * Registra comandos que expõem a API do componente `tranca` no terminal do
 * `idf.py monitor`. Chame console_tranca_start() uma vez, depois de tranca_init().
 * Digite `help` no monitor para ver todos os comandos.
 */
#ifndef CONSOLE_CMDS_H
#define CONSOLE_CMDS_H

#ifdef __cplusplus
extern "C" {
#endif

void console_tranca_start(void);

#ifdef __cplusplus
}
#endif

#endif /* CONSOLE_CMDS_H */
