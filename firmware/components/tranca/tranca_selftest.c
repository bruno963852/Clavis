/*
 * tranca_selftest.c - autoteste das funcoes da tranca usando o sensor de
 * lingueta (IO21) como oraculo.
 *
 * Ideia: o sensor diz a verdade sobre trancada/destrancada, entao qualquer
 * funcao que termine mexendo na lingueta pode ser verificada. As funcoes de
 * cadastro/exclusao sao verificadas de forma INDIRETA: cadastra-se uma senha e
 * prova-se que ela abre (ou, apos apagar, que ela nao abre mais).
 *
 * DESTRUTIVO: apaga todas as senhas de usuario e visitante. Ver tranca.h.
 */

#include "tranca.h"

#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_random.h"

/* Pausa curta entre passos, para a tranca assentar entre operacoes. */
#define PASSO_MS 400

/* Loga PASS/FALHA de um item, acumula em *falhas e devolve a condicao (para
 * encadear itens que so fazem sentido se o anterior passou). */
static int check(const char *nome, bool cond, int *falhas)
{
    printf("  [%s] %s\n", cond ? "PASS" : "FALHA", nome);
    if (!cond) (*falhas)++;
    return cond;
}

/* Gera uma senha de teste de 6 digitos (reduz colisao com senhas reais). */
static void gera_senha(char *buf7)
{
    for (int i = 0; i < 6; i++) buf7[i] = '0' + (esp_random() % 10);
    buf7[6] = 0;
}

/* Pausa entre operacoes do teste (pacing; nao e espera por evento). */
static void passo(void) { vTaskDelay(pdMS_TO_TICKS(PASSO_MS)); }

/* Tranca e confirma pelo sensor. Retorna true se realmente trancou. Usado como
 * pre-condicao: sem trancar de fato, o abrir seguinte nao prova nada. */
static bool garantir_trancada(void)
{
    tranca_trancar();
    passo();
    return tranca_esta_trancada();
}

/* Autoteste completo (ver contrato em tranca.h): exercita operacao basica,
 * cadastro/exclusao de usuario e visitante de ponta a ponta, sempre provando o
 * efeito pelo sensor de lingueta. Retorna o numero de falhas. */
int tranca_selftest(const char *senha_abre)
{
    int falhas = 0;
    char T[7], V[7];
    gera_senha(T);
    gera_senha(V);

    printf("\n======== SELFTEST tranca ========\n");
    printf("PORTA deve estar FISICAMENTE ABERTA. senha_abre=%s\n", senha_abre);
    printf("senha de teste usuario=%s  visitante=%s\n", T, V);

    /* --- 1. Operacao basica (oraculo = sensor) --- */
    printf("\n-- 1. operacao basica --\n");
    check("trancar -> trancada", garantir_trancada(), &falhas);
    bool ab = tranca_abrir(senha_abre); passo();
    check("abrir(senha_abre) -> destrancada", ab && !tranca_esta_trancada(), &falhas);

    /* --- 2. Cadastro de usuario (verificado abrindo com a senha nova) --- */
    printf("\n-- 2. cadastro de usuario --\n");
    tranca_cadastrar_usuario(T); passo();
    if (!garantir_trancada()) {
        check("cadastro usuario (pre-cond: trancar apos cadastro)", false, &falhas);
    } else {
        bool abT = tranca_abrir(T); passo();
        check("cadastro usuario: abre com a senha nova", abT && !tranca_esta_trancada(), &falhas);
    }

    /* --- 3. Exclusao de usuario (a senha apagada NAO pode mais abrir) --- */
    printf("\n-- 3. exclusao de usuario --\n");
    tranca_apagar_usuarios_todos(); passo();
    if (!garantir_trancada()) {
        check("exclusao usuario (pre-cond: trancar)", false, &falhas);
    } else {
        bool abTdel = tranca_abrir(T); passo();
        check("exclusao usuario: senha apagada e recusada",
              !abTdel && tranca_esta_trancada(), &falhas);
    }
    tranca_abrir(senha_abre); passo();   /* volta a deixar a porta aberta */

    /* --- 4. Visitante: abre uma vez e depois e apagado sozinho --- */
    printf("\n-- 4. visitante (uso unico) --\n");
    tranca_cadastrar_visitante(V); passo();
    if (!garantir_trancada()) {
        check("visitante (pre-cond: trancar)", false, &falhas);
    } else {
        bool v1 = tranca_abrir(V); passo();
        if (check("visitante 1a abertura -> destrancada",
                  v1 && !tranca_esta_trancada(), &falhas)) {
            if (!garantir_trancada()) {
                check("visitante (pre-cond: trancar p/ 2a)", false, &falhas);
            } else {
                bool v2 = tranca_abrir(V); passo();
                check("visitante 2a abertura -> recusada (uso unico)",
                      !v2 && tranca_esta_trancada(), &falhas);
            }
        }
    }
    tranca_abrir(senha_abre); passo();   /* deixa a porta aberta */

    /* --- limpeza --- */
    tranca_apagar_visitantes_todos(); passo();

    printf("\n======== SELFTEST: %d falha(s) ========\n", falhas);
    printf("(nao testados: admin-set [risco de lockout], travauto/volume [sem sensor])\n");
    return falhas;
}
