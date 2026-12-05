/*
 * lock_keyboard_controller.h - controle do teclado fisico da FR10 (interno).
 *
 * Unica camada que toca os GPIOs do teclado: matriz (espelhamento por ISR),
 * tamper/tampa (IO13) e botao de cadastro (IO12). Nao conhece as sequencias do
 * manual - isso e papel do lock_api.c. As funcoes bloqueiam a task chamadora
 * (timer one-shot + task notification) e devem ser chamadas apenas pela task
 * "tranca" (dona do teclado).
 */
#ifndef LOCK_KEYBOARD_CONTROLLER_H
#define LOCK_KEYBOARD_CONTROLLER_H

#include <stdint.h>
#include <stdbool.h>
#include "tranca.h"   /* tranca_origem_t (arbitragem) */

#ifdef __cplusplus
extern "C" {
#endif

/* --- Arbitragem usuario fisico x ESP (dono do teclado = dono do arbitro) ---
 * A matriz tem dois donos concorrentes. Estas funcoes serializam o acesso e
 * alimentam a decisao "quem agiu" do sensor e o bloqueio da API no lock_api. */

/* true se a API deve RECUSAR comandos agora: usuario operando o teclado ou
 * dentro da janela de cooldown apos a ultima atividade fisica. */
bool kbd_ocupado(void);

/* A task "tranca" envolve cada sequencia op_* com este par: marca que a acao no
 * sensor a seguir foi comandada pelo ESP (nao e atividade do usuario). Nao arma
 * cooldown (o cooldown protege contra o USUARIO emendar acoes). */
void kbd_esp_inicio(void);
void kbd_esp_fim(void);
bool kbd_esp_atuando(void);

/* Registra atividade fisica do usuario (sensor local; teclado via sniff na fase
 * B). Arma/reinicia o cooldown e emite USUARIO_INICIO na 1a vez. Contexto de
 * TASK (a ISR do sniff seta o bloqueio direto e delega a contabilidade aqui). */
void kbd_usuario_atividade(tranca_origem_t origem);

/* Colisao: usuario mexeu no teclado DURANTE uma sequencia do ESP. A task
 * "tranca" faz reset antes da operacao e consulta depois para reportar/abortar
 * (ver fase B). Setado pela ISR de sniff quando kbd_esp_atuando(). */
bool kbd_colisao(void);
void kbd_colisao_reset(void);

/* --- Sniffing da matriz (fase B; so com CONFIG_TRANCA_MATRIX_SNIFF) --------- */

/* Ferramenta de caracterizacao (B1): captura bordas cruas de TODAS as colunas e
 * linhas por 'segundos' e despeja no console (gpio, nivel, tempo). Uso de
 * bancada, com o ESP ocioso, para revelar o waveform da varredura da FR10 antes
 * de confiar no decodificador. */
void kbd_captura(int segundos);

/* GPIOs da matriz + tamper + botao de cadastro; timer do toque; servico de ISR. */
void kbd_init(void);

/* Tampa do teclado (tamper IO13): acorda (com settle) / dorme o teclado. */
void kbd_acordar(void);
void kbd_dormir(void);

/* Digita uma sequencia de digitos '0'..'9' (ignora outros caracteres). */
void kbd_digitar(const char *seq);

/* Toque nas teclas especiais (com o intervalo padrao apos o toque). */
void kbd_press_ok(void);    /* ✓  (confirmar) */
void kbd_press_cfg(void);   /* ⚙️ (menu)      */

/* Segura a tecla ⚙️ por 'ms' (holds de 3 s / 5 s do manual). */
void kbd_hold_cfg(uint32_t ms);

/* Pulso no botao de cadastro IO12 (toggle: entra/sai do modo cadastro).
 * 'acao' e so para o log ("entrar"/"sair"). */
void kbd_toggle_cadastro(const char *acao);

#ifdef __cplusplus
}
#endif

#endif /* LOCK_KEYBOARD_CONTROLLER_H */
