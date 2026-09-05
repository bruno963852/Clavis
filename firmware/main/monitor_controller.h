/*
 * monitor_controller.h - task de monitoramento das acoes locais da tranca.
 *
 * Consome os eventos emitidos pelo componente `tranca` (sensor, teclado,
 * arbitragem, operacoes do ESP) e pelos produtores da aplicacao (botao),
 * registra num ring buffer e loga. E o ponto de entrada do futuro agente MQTT
 * (monitor_publicar, ainda vazio).
 *
 * Chame monitor_init() cedo no boot, ANTES de tranca_init(), para registrar o
 * sink de eventos antes que qualquer evento seja emitido.
 */
#ifndef MONITOR_CONTROLLER_H
#define MONITOR_CONTROLLER_H

#include "tranca.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Cria fila + task "monitor" + ring buffer e registra o sink no componente. */
void monitor_init(void);

/* Registra um evento originado na aplicacao (ex.: botao). Carimba o tempo e
 * enfileira; seguro de qualquer task. Os eventos do componente chegam sozinhos
 * pelo sink. */
void monitor_evento(tranca_evento_tipo_t tipo, tranca_origem_t origem, int32_t detalhe);

/* Despeja o ring buffer no console (comando `eventos`). */
void monitor_dump(void);

/* Publicador remoto (agente MQTT): chamado pela task monitor a cada evento, apos
 * o log. Um so; NULL desliga. Roda na task monitor, entao deve ser rapido e nao
 * bloquear (o agente so ENFILEIRA no cliente MQTT). Direcao de dependencia: o
 * monitor nao conhece MQTT - so chama o callback registrado. */
typedef void (*monitor_publicador_t)(const tranca_evento_t *ev);
void monitor_publicador_registrar(monitor_publicador_t cb);

/* Nomes legiveis de tipo/origem (os mesmos do log), para quem serializa
 * eventos (agente MQTT). Strings estaticas. */
const char *monitor_nome_tipo(tranca_evento_tipo_t t);
const char *monitor_nome_origem(tranca_origem_t o);

#ifdef __cplusplus
}
#endif

#endif /* MONITOR_CONTROLLER_H */
