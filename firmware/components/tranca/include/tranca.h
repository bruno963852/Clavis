/*
 * tranca.h - API de controle da fechadura Intelbras FR10 via ESP32-C6.
 *
 * O componente simula, pela fiacao do conector do teclado, tudo o que um
 * usuario faria na porta: apertar teclas, "subir a tampa" do teclado (acordar)
 * e apertar o botao de cadastro. Cada funcao abaixo corresponde a uma funcao do
 * manual da FR10 (ver API.md na raiz do projeto).
 *
 * Regras de uso importantes:
 *  - Fluxos de cadastro/exclusao exigem a PORTA ABERTA e a senha do admin.
 *  - Chame tranca_init() uma vez antes de qualquer outra funcao.
 */
#ifndef TRANCA_H
#define TRANCA_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Inicializa os GPIOs da matriz, do tamper (IO23), do botao de cadastro (IO22)
 * e do sensor de lingueta (IO21). Deixa a matriz passiva (entrada) e o teclado
 * "dormindo". Deve ser chamada uma vez antes de qualquer outra funcao. */
void tranca_init(void);

/* Define a senha do administrador usada nos fluxos de cadastro/exclusao.
 * Padrao de fabrica da FR10 = "1234". */
void tranca_set_senha_admin(const char *senha);

/* Le o sensor de lingueta (IO21): true = porta trancada. */
bool tranca_esta_trancada(void);

/* Autoteste: exercita e verifica as funcoes pelo sensor de lingueta.
 *
 * DESTRUTIVO: cadastra e APAGA todas as senhas de usuario e visitante. Execute
 * com a PORTA FISICAMENTE ABERTA. `senha_abre` deve abrir a porta hoje
 * (normalmente a do admin) e deve coincidir com a senha de admin registrada
 * (tranca_set_senha_admin), pois os testes de cadastro a utilizam.
 *
 * Nao testa admin-set (risco de lockout) nem travamento/volume (sem retorno
 * pelo sensor). Retorna o numero de falhas (0 = tudo OK). */
int tranca_selftest(const char *senha_abre);

/* --- Operacao (abrir / trancar) --------------------------------------- */
/* Retornam true se o sensor de lingueta confirmar a mudanca de estado no tempo
 * esperado; false se a operacao nao surtiu efeito (senha errada, teclado
 * bloqueado, porta emperrada...) ou se a tranca estava ocupada. */
bool tranca_abrir(const char *senha);             /* manual 8.1 */
bool tranca_abrir_silenciosa(const char *senha);  /* manual 8.2 */
bool tranca_abrir_antifurto(const char *senha);   /* dica do manual 8.1 */
bool tranca_trancar(void);                        /* manual 8.4 */

/* --- Configuracao via teclado (senha + segurar CFG 3s) ---------------- */
void tranca_travamento_auto(bool ativar, const char *senha);  /* manual 7.2 */
void tranca_volume(int passos);   /* >0 aumenta, <0 diminui; manual 7.3 */

/* --- Cadastro de senhas (usa o botao de cadastro; PORTA ABERTA) -------- */
void tranca_set_admin(const char *nova);            /* manual 7.1 */
void tranca_cadastrar_usuario(const char *nova);    /* manual 7.1 */
void tranca_cadastrar_visitante(const char *nova);  /* manual 7.1 (uso unico) */

/* --- Exclusao de senhas (usa o botao de cadastro; PORTA ABERTA) -------- */
void tranca_apagar_usuario(int posicao);      /* posicao 1..4; manual 7.1 */
void tranca_apagar_visitante(int posicao);    /* posicao 1..4; manual 7.1 */
void tranca_apagar_usuarios_todos(void);      /* manual 7.1 */
void tranca_apagar_visitantes_todos(void);    /* manual 7.1 */

/* --- Tempos das sequencias (ajustaveis em runtime) --------------------- */
/* Cada tempo tem um default validado pelo selftest (ver lock_params.c) e um
 * valor atual que pode ser alterado sem recompilar. O componente NAO persiste
 * nada: a aplicacao (main/nvs_controller.c) salva/carrega do NVS usando
 * tranca_tempo_nome() como chave. CUIDADO: reduzir os holds/settles abaixo dos
 * defaults quebra os fluxos de cadastro/exclusao (a tranca so conta o hold
 * depois que a varredura dela detecta a tecla). */
typedef enum {
    TRANCA_TEMPO_KEY_PRESS = 0,   /* duracao de um toque de tecla           */
    TRANCA_TEMPO_KEY_GAP,         /* intervalo entre teclas                 */
    TRANCA_TEMPO_WAKE_SETTLE,     /* apos acordar o teclado (tamper IO23)   */
    TRANCA_TEMPO_CAD_PULSE,       /* pulso no botao de cadastro (IO22)      */
    TRANCA_TEMPO_CAD_SETTLE,      /* apos o pulso de cadastro               */
    TRANCA_TEMPO_STEP_GAP,        /* intervalo entre passos logicos         */
    TRANCA_TEMPO_HOLD_CFG_3S,     /* "segurar CFG por 3 s" do manual        */
    TRANCA_TEMPO_HOLD_CFG_5S,     /* "segurar CFG por 5 s" do manual        */
    TRANCA_TEMPO_MENU_SETTLE,     /* apos escolher opcao de menu            */
    TRANCA_TEMPO_CONFIRM_TIMEOUT, /* espera pela mudanca do sensor          */
    TRANCA_TEMPO_EXCLUSAO_BEEPS,  /* bipes que confirmam a exclusao         */
    TRANCA_TEMPO_SENSOR_DEBOUNCE, /* debounce do sensor de lingueta (IO21)  */
    TRANCA_TEMPO_COUNT
} tranca_tempo_id_t;

uint32_t    tranca_tempo_get(tranca_tempo_id_t id);       /* valor atual (ms) */
uint32_t    tranca_tempo_default(tranca_tempo_id_t id);   /* default validado */
/* Aplica um novo valor. Retorna false se id/valor for invalido (> 60000 ms). */
bool        tranca_tempo_set(tranca_tempo_id_t id, uint32_t ms);
const char *tranca_tempo_nome(tranca_tempo_id_t id);      /* console + chave NVS */
const char *tranca_tempo_descricao(tranca_tempo_id_t id);
/* Busca o id pelo nome curto. Retorna false se nao existir. */
bool        tranca_tempo_por_nome(const char *nome, tranca_tempo_id_t *id);

#ifdef __cplusplus
}
#endif

#endif /* TRANCA_H */
