/*
 * lock_sensor.h - sensor de lingueta da FR10 (IO11) (interno).
 *
 * ISR de borda + task "sensor" com debounce: loga transicoes de estado e acorda
 * quem espera confirmacao. A leitura publica do estado e tranca_esta_trancada()
 * (tranca.h), implementada aqui. Ponto natural para publicar eventos de estado
 * (futuro agente MQTT).
 */
#ifndef LOCK_SENSOR_H
#define LOCK_SENSOR_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* GPIO do sensor + ISR + task "sensor". Requer o servico de ISR instalado
 * (kbd_init). */
void sensor_init(void);

/* Espera o sensor atingir o estado desejado dentro do timeout, bloqueando em
 * task notification (sem polling). true = estado atingido. */
bool sensor_aguardar_estado(bool trancada, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* LOCK_SENSOR_H */
