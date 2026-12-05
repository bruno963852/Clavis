/*
 * lock_params.c - tempos das sequencias, ajustaveis em runtime (tranca_tempo_*).
 *
 * Os tempos que eram #define espalhados por lock_api.c, lock_keyboard_controller.c
 * e lock_sensor.c viram esta tabela unica: default validado + valor atual. O
 * componente NAO persiste nada - a aplicacao (main/nvs_controller.c) carrega os
 * overrides do NVS no boot e usa tranca_tempo_nome() como chave (por isso os
 * nomes tem no maximo 15 caracteres, o limite de chave do NVS).
 *
 * Defaults = valores validados pelo selftest 100% PASS de 2026-08-26. Os holds
 * tem folga LARGA sobre o nominal do manual: a tranca so comeca a contar quando
 * a varredura+debounce dela detecta a tecla (e pode ignorar teclas durante o
 * bipe do passo anterior). Reduzir hold_cfg_3s/5s, menu_settle ou
 * exclusao_beeps abaixo do default quebra cadastro/exclusao - segurar alem do
 * limiar e inofensivo.
 *
 * Concorrencia: leitura/escrita de uint32_t alinhado e atomica no RISC-V de
 * 32 bits, e cada tempo e lido pontualmente entre passos das sequencias; um
 * mutex nao acrescentaria garantia util aqui.
 */

#include "tranca.h"
#include <string.h>

#define TEMPO_MAX_MS 60000   /* teto de sanidade contra valores absurdos */

typedef struct {
    const char *nome;        /* nome no console e chave no NVS (<= 15 chars) */
    const char *desc;
    uint32_t    def;
    volatile uint32_t atual;
} tempo_param_t;

static tempo_param_t s_tempos[TRANCA_TEMPO_COUNT] = {
    [TRANCA_TEMPO_KEY_PRESS]       = { "key_press",       "duracao de um toque de tecla",                 100,  100  },
    [TRANCA_TEMPO_KEY_GAP]         = { "key_gap",         "intervalo entre teclas",                       100,  100  },
    [TRANCA_TEMPO_WAKE_SETTLE]     = { "wake_settle",     "apos acordar o teclado (tamper IO13)",         600,  600  },
    [TRANCA_TEMPO_CAD_PULSE]       = { "cad_pulse",       "pulso no botao de cadastro (IO12)",            300,  300  },
    [TRANCA_TEMPO_CAD_SETTLE]      = { "cad_settle",      "apos o pulso de cadastro",                     500,  500  },
    [TRANCA_TEMPO_STEP_GAP]        = { "step_gap",        "intervalo entre passos logicos",               100,  100  },
    [TRANCA_TEMPO_HOLD_CFG_3S]     = { "hold_cfg_3s",     "\"segurar CFG por 3 s\" do manual",            4500, 4500 },
    [TRANCA_TEMPO_HOLD_CFG_5S]     = { "hold_cfg_5s",     "\"segurar CFG por 5 s\" do manual",            7000, 7000 },
    [TRANCA_TEMPO_MENU_SETTLE]     = { "menu_settle",     "apos escolher opcao de menu, antes do hold",   400,  400  },
    [TRANCA_TEMPO_CONFIRM_TIMEOUT] = { "confirm_timeout", "espera pela confirmacao do sensor",            4000, 4000 },
    [TRANCA_TEMPO_EXCLUSAO_BEEPS]  = { "exclusao_beeps",  "bipes que confirmam a exclusao",               2500, 2500 },
    [TRANCA_TEMPO_SENSOR_DEBOUNCE] = { "sensor_debounce", "debounce do sensor de lingueta (IO11)",        30,   30   },
};

/* Blindagem contra ids fora da faixa (chamadores externos via console/BLE). */
static bool id_valido(tranca_tempo_id_t id)
{
    return id >= 0 && id < TRANCA_TEMPO_COUNT;
}

/* Valor atual do tempo em ms (0 para id invalido - nunca acontece nos
 * chamadores internos, que usam o enum direto). */
uint32_t tranca_tempo_get(tranca_tempo_id_t id)
{
    return id_valido(id) ? s_tempos[id].atual : 0;
}

/* Default validado do tempo (o valor de fabrica do firmware). */
uint32_t tranca_tempo_default(tranca_tempo_id_t id)
{
    return id_valido(id) ? s_tempos[id].def : 0;
}

/* Aplica um novo valor em RAM (a persistencia e da aplicacao). Rejeita id
 * invalido e valores acima do teto de sanidade. */
bool tranca_tempo_set(tranca_tempo_id_t id, uint32_t ms)
{
    if (!id_valido(id) || ms > TEMPO_MAX_MS) return false;
    s_tempos[id].atual = ms;
    return true;
}

/* Nome curto do tempo: aparece no console e e a chave no NVS. */
const char *tranca_tempo_nome(tranca_tempo_id_t id)
{
    return id_valido(id) ? s_tempos[id].nome : "?";
}

/* Descricao de uma linha, para listagens (`tempo` no console). */
const char *tranca_tempo_descricao(tranca_tempo_id_t id)
{
    return id_valido(id) ? s_tempos[id].desc : "?";
}

/* Resolve o nome curto de volta para o id (parse de comandos do console).
 * Retorna false se o nome nao existir; *id fica intocado nesse caso. */
bool tranca_tempo_por_nome(const char *nome, tranca_tempo_id_t *id)
{
    for (int i = 0; i < TRANCA_TEMPO_COUNT; i++) {
        if (strcmp(nome, s_tempos[i].nome) == 0) {
            *id = (tranca_tempo_id_t)i;
            return true;
        }
    }
    return false;
}
