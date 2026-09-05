/*
 * lock_events.c - sink de eventos do componente (registro + emissao).
 *
 * Um unico sink (a aplicacao registra o seu). O ponteiro e lido sem lock: em
 * uma arquitetura de sink unico registrado no boot (antes de tranca_init), a
 * troca e rara e a leitura de um ponteiro alinhado e atomica no RISC-V de 32
 * bits. tranca_emitir carimba o tempo e repassa; se nao ha sink, e no-op.
 */

#include "lock_events.h"
#include "esp_timer.h"

static tranca_evento_cb_t s_sink;

void tranca_eventos_registrar(tranca_evento_cb_t cb)
{
    s_sink = cb;
}

void tranca_emitir(tranca_evento_tipo_t tipo, tranca_origem_t origem, int32_t detalhe)
{
    tranca_evento_cb_t cb = s_sink;
    if (cb == NULL) return;
    tranca_evento_t ev = {
        .tipo = tipo,
        .origem = origem,
        .detalhe = detalhe,
        .t_us = esp_timer_get_time(),
    };
    cb(&ev);
}
