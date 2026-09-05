/*
 * lock_events.h - emissao interna de eventos do componente (privado).
 *
 * Os produtores internos (lock_sensor, lock_api, lock_keyboard_controller)
 * chamam tranca_emitir() para publicar um evento; o sink registrado pela
 * aplicacao (tranca_eventos_registrar, em tranca.h) recebe. Mantem a direcao de
 * dependencia: o componente nao conhece o monitor da aplicacao.
 */
#ifndef LOCK_EVENTS_H
#define LOCK_EVENTS_H

#include "tranca.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Monta um tranca_evento_t (carimbando o tempo) e entrega ao sink, se houver.
 * Seguro chamar de qualquer task; NAO chamar de ISR (o sink pode nao ser
 * ISR-safe). Para ISR, use uma notificacao para uma task e emita de la. */
void tranca_emitir(tranca_evento_tipo_t tipo, tranca_origem_t origem, int32_t detalhe);

#ifdef __cplusplus
}
#endif

#endif /* LOCK_EVENTS_H */
