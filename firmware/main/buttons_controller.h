/*
 * buttons_controller.h - botoes fisicos da aplicacao.
 *
 * Hoje: botao de comando do usuario (IO1, ativo em baixo), por interrupcao +
 * debounce em task propria; ALTERNA abrir/trancar conforme o estado REAL lido
 * do sensor de lingueta. Novos botoes da aplicacao entram aqui.
 */
#ifndef BUTTONS_CONTROLLER_H
#define BUTTONS_CONTROLLER_H

#ifdef __cplusplus
extern "C" {
#endif

/* GPIO + ISR + task "botao". Requer tranca_init() antes (servico de ISR). */
void buttons_init(void);

#ifdef __cplusplus
}
#endif

#endif /* BUTTONS_CONTROLLER_H */
