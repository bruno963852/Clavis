/*
 * lock_keyboard_controller.h - controle do teclado fisico da FR10 (interno).
 *
 * Unica camada que toca os GPIOs do teclado: matriz (espelhamento por ISR),
 * tamper/tampa (IO23) e botao de cadastro (IO22). Nao conhece as sequencias do
 * manual - isso e papel do lock_api.c. As funcoes bloqueiam a task chamadora
 * (timer one-shot + task notification) e devem ser chamadas apenas pela task
 * "tranca" (dona do teclado).
 */
#ifndef LOCK_KEYBOARD_CONTROLLER_H
#define LOCK_KEYBOARD_CONTROLLER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* GPIOs da matriz + tamper + botao de cadastro; timer do toque; servico de ISR. */
void kbd_init(void);

/* Tampa do teclado (tamper IO23): acorda (com settle) / dorme o teclado. */
void kbd_acordar(void);
void kbd_dormir(void);

/* Digita uma sequencia de digitos '0'..'9' (ignora outros caracteres). */
void kbd_digitar(const char *seq);

/* Toque nas teclas especiais (com o intervalo padrao apos o toque). */
void kbd_press_ok(void);    /* ✓  (confirmar) */
void kbd_press_cfg(void);   /* ⚙️ (menu)      */

/* Segura a tecla ⚙️ por 'ms' (holds de 3 s / 5 s do manual). */
void kbd_hold_cfg(uint32_t ms);

/* Pulso no botao de cadastro IO22 (toggle: entra/sai do modo cadastro).
 * 'acao' e so para o log ("entrar"/"sair"). */
void kbd_toggle_cadastro(const char *acao);

#ifdef __cplusplus
}
#endif

#endif /* LOCK_KEYBOARD_CONTROLLER_H */
