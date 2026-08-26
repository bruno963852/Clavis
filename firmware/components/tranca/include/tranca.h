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

#ifdef __cplusplus
}
#endif

#endif /* TRANCA_H */
