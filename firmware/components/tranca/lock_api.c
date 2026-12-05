/*
 * lock_api.c - gerencia de comandos da fechadura (API publica de tranca.h).
 *
 * Este arquivo NAO toca GPIO: ele traduz a API publica em SEQUENCIAS do manual
 * da FR10 (op_*) e as executa na task "tranca", dona unica do teclado.
 *
 *   chamador (console/botao/MQTT)          task "tranca"
 *   ------------------------------         -------------------------------
 *   tranca_abrir("1234")                   xQueueReceive(...)
 *     -> enfileira {OP_ABRIR,"1234"}  -->    executa op_abrir("1234")
 *     -> bloqueia no semaforo 'done'  <--    devolve resultado + give
 *
 * Primitivas de hardware: lock_keyboard_controller.h (teclado/tamper/botao de
 * cadastro) e lock_sensor.h (sensor de lingueta / confirmacao).
 */

#include "tranca.h"
#include "lock_keyboard_controller.h"
#include "lock_sensor.h"
#include "lock_events.h"

#include <stdio.h>
#include <string.h>
#include <assert.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "esp_random.h"

/* --- Tempos das sequencias ---
 * Ajustaveis em runtime (defaults e racional dos holds em lock_params.c). */
#define STEP_GAP_MS          tranca_tempo_get(TRANCA_TEMPO_STEP_GAP)
#define HOLD_CFG_3S_MS       tranca_tempo_get(TRANCA_TEMPO_HOLD_CFG_3S)
#define HOLD_CFG_5S_MS       tranca_tempo_get(TRANCA_TEMPO_HOLD_CFG_5S)
#define MENU_SETTLE_MS       tranca_tempo_get(TRANCA_TEMPO_MENU_SETTLE)
#define CONFIRM_TIMEOUT_MS   tranca_tempo_get(TRANCA_TEMPO_CONFIRM_TIMEOUT)
#define EXCLUSAO_BEEPS_MS    tranca_tempo_get(TRANCA_TEMPO_EXCLUSAO_BEEPS)

/* Interno (fila de comandos), nao interage com a tranca: fica fixo. */
#define CMD_ENQUEUE_WAIT_MS  300   /* espera por vaga na fila de comandos */

#define TRANCA_TASK_PRIO     10

/* Senha de fabrica do admin da FR10 (manual 7.1) - e o alvo do tranca_reset. */
#define SENHA_ADMIN_FABRICA "1234"

/* Senha do administrador usada nos fluxos de cadastro/exclusao. O valor de
 * fabrica aqui e so o fallback do 1o boot; a aplicacao carrega a senha salva do
 * NVS no boot (via tranca_set_senha_admin) e registra o callback abaixo para
 * persistir as mudancas. Nada de senha real em producao no codigo. */
static char g_senha_admin[13] = SENHA_ADMIN_FABRICA;

/* Callback (opcional) chamado quando g_senha_admin muda, para a aplicacao
 * persistir. NULL = ninguem registrou (ex.: durante a carga do boot). */
static tranca_senha_admin_cb_t g_senha_admin_cb;

/* --- Fila de comandos + task dona do teclado --- */

typedef enum {
    OP_ABRIR, OP_ABRIR_SIL, OP_ABRIR_ANTI, OP_TRANCAR,
    OP_TRAVAUTO, OP_VOLUME,
    OP_SET_ADMIN, OP_CAD_USUARIO, OP_CAD_VISITANTE,
    OP_APAGAR_USUARIO, OP_APAGAR_VISITANTE,
    OP_APAGAR_USUARIOS, OP_APAGAR_VISITANTES,
    OP_RESET,
} tranca_op_t;

typedef struct {
    tranca_op_t       op;
    char              senha[13];   /* senha da operacao (quando se aplica) */
    int               arg;         /* posicao / passos / ativar            */
    bool             *ok;          /* resultado, escrito pela task         */
    SemaphoreHandle_t done;        /* sinaliza o chamador                  */
} tranca_cmd_t;

static QueueHandle_t s_cmd_queue;
static TaskHandle_t  s_tranca_task;

/* Pausa padrao entre passos logicos de uma sequencia (pacing, nao espera por
 * evento): da tempo de a tranca processar o passo anterior. */
static void step_delay(void) { vTaskDelay(pdMS_TO_TICKS(STEP_GAP_MS)); }

/* ===================================================================== */
/*  Sequencias do manual (rodam APENAS na task "tranca")                  */
/* ===================================================================== */

/* Abertura comum (manual 8.1): senha + ✓. Confirmacao REAL pelo sensor de
 * lingueta: retorna true so se a porta destrancou dentro do timeout. */
static bool op_abrir(const char *senha)
{
    printf("\n=== ABRIR (senha) ===\n");
    kbd_acordar();
    kbd_digitar(senha);
    kbd_press_ok();
    kbd_dormir();
    bool ok = sensor_aguardar_estado(false, CONFIRM_TIMEOUT_MS);
    printf("=== abrir %s (sensor: %s) ===\n",
           ok ? "CONFIRMADO" : "FALHOU",
           tranca_esta_trancada() ? "trancada" : "destrancada");
    return ok;
}

/* Abertura silenciosa (manual 8.2): ⚙️ antes da senha suprime os bipes. */
static bool op_abrir_silenciosa(const char *senha)
{
    printf("\n=== ABRIR (silenciosa) ===\n");
    kbd_acordar();
    kbd_press_cfg();
    kbd_digitar(senha);
    kbd_press_ok();
    kbd_dormir();
    bool ok = sensor_aguardar_estado(false, CONFIRM_TIMEOUT_MS);
    printf("=== abrir silenciosa %s ===\n", ok ? "CONFIRMADO" : "FALHOU");
    return ok;
}

/* Abertura antifurto (dica do manual 8.1): prefixa a senha com 2..4 digitos
 * aleatorios - a FR10 aceita a senha em qualquer posicao da digitacao, e o
 * prefixo dificulta descobrir a senha observando o teclado. */
static bool op_abrir_antifurto(const char *senha)
{
    char pad[6];
    int n = 2 + (esp_random() % 3);                  /* 2..4 digitos de "lixo" */
    if ((int)strlen(senha) + n > 21) n = 21 - (int)strlen(senha);
    for (int i = 0; i < n; i++) pad[i] = '0' + (esp_random() % 10);
    pad[n] = 0;

    printf("\n=== ABRIR (antifurto, prefixo aleatorio '%s') ===\n", pad);
    kbd_acordar();
    kbd_digitar(pad);
    kbd_digitar(senha);
    kbd_press_ok();
    kbd_dormir();
    bool ok = sensor_aguardar_estado(false, CONFIRM_TIMEOUT_MS);
    printf("=== abrir antifurto %s ===\n", ok ? "CONFIRMADO" : "FALHOU");
    return ok;
}

/* Trancamento (manual 8.4): so ⚙️ com o teclado aceso. Confirma pelo sensor. */
static bool op_trancar(void)
{
    printf("\n=== TRANCAR ===\n");
    kbd_acordar();
    kbd_press_cfg();
    kbd_dormir();
    bool ok = sensor_aguardar_estado(true, CONFIRM_TIMEOUT_MS);
    printf("=== trancar %s (sensor: %s) ===\n",
           ok ? "CONFIRMADO" : "FALHOU",
           tranca_esta_trancada() ? "trancada" : "destrancada");
    return ok;
}

/* --- Configuracao via teclado (senha + segurar CFG 3s) ---------------- */

/* Prefixo comum das funcoes de configuracao: acorda -> senha -> segura CFG 3s. */
static void cfg_prefixo(const char *senha)
{
    kbd_acordar();
    kbd_digitar(senha);
    kbd_hold_cfg(HOLD_CFG_3S_MS);
}

/* Travamento automatico (manual 7.2): menu de config + ✓ + digito 4 (ativa)
 * ou 7 (desativa). Sem oraculo: o retorno true so diz que a sequencia foi
 * digitada (a confirmacao real seria o bipe - ver roadmap do buzzer). */
static bool op_travamento_auto(bool ativar, const char *senha)
{
    printf("\n=== TRAVAMENTO AUTOMATICO: %s ===\n", ativar ? "ATIVAR" : "DESATIVAR");
    cfg_prefixo(senha);
    kbd_press_ok();
    kbd_digitar(ativar ? "4" : "7");
    kbd_dormir();
    printf("=== travamento automatico concluido ===\n");
    return true;
}

/* Volume do buzzer (manual 7.3): cada digito 3 aumenta / 6 diminui um passo.
 * Usa a senha do admin registrada. Sem oraculo (mesma limitacao do travauto). */
static bool op_volume(int passos)
{
    printf("\n=== VOLUME: %+d passo(s) ===\n", passos);
    cfg_prefixo(g_senha_admin);
    const char *tecla = (passos >= 0) ? "3" : "6";
    int n = passos >= 0 ? passos : -passos;
    for (int i = 0; i < n; i++) kbd_digitar(tecla);
    kbd_press_ok();
    kbd_dormir();
    printf("=== volume concluido ===\n");
    return true;
}

/* --- Cadastro de senhas (usa o botao de cadastro IO12; PORTA ABERTA) --- */

/* Garante a pre-condicao dos fluxos de cadastro/exclusao: se o sensor diz
 * trancada, abre com a senha do admin e espera a confirmacao. O sensor le a
 * LINGUETA - manter a porta fisicamente aberta continua por conta do usuario,
 * mas destrancar e o que da para garantir daqui. Roda na task "tranca": chama
 * op_abrir DIRETO (a API publica enfileiraria e travaria na propria fila). */
static bool garantir_porta_aberta(void)
{
    if (!tranca_esta_trancada()) return true;
    printf("[tranca] porta trancada - abrindo antes do fluxo de cadastro\n");
    if (!op_abrir(g_senha_admin)) return false;
    step_delay();   /* deixa os bipes da abertura passarem antes do cadastro */
    return true;
}

/* Prefixo comum: garante porta destrancada -> acorda o teclado -> entra no
 * modo cadastro -> senha admin -> OK. Retorna false se nao conseguiu abrir
 * (senha admin errada / teclado suspenso) - o fluxo nao deve prosseguir.
 * O tamper (IO13) precisa estar levantado ANTES das teclas da matriz: o botao
 * de cadastro nao e tecla da matriz e funciona com o teclado dormindo, mas as
 * teclas digitadas em seguida seriam ignoradas. */
static bool cadastro_prefixo(void)
{
    if (!garantir_porta_aberta()) return false;
    kbd_acordar();
    kbd_toggle_cadastro("entrar");
    kbd_digitar(g_senha_admin);
    kbd_press_ok();
    step_delay();
    return true;
}

/* Sufixo comum: finaliza o cadastro com OK (passo 7 do manual - "pressione ✓
 * para finalizar"). O OK grava a senha E sai do modo cadastro de forma
 * deterministica. Evita o botao como saida: ele e um toggle e tambem expira por
 * timeout, o que dessincroniza a paridade e ora cancela o cadastro, ora deixa a
 * tranca presa no modo. */
static void cadastro_sufixo(void)
{
    kbd_press_ok();
    kbd_dormir();
}

/* Troca a senha do admin (manual 7.1, opcao 0): digita a nova 2x e, se a
 * sequencia concluiu, atualiza a copia local para os proximos cadastros.
 * CUIDADO: se a tranca recusar silenciosamente, a copia local dessincroniza
 * (risco de lockout) - por isso o selftest nao exercita esta funcao. */
static bool op_set_admin(const char *nova)
{
    printf("\n=== CADASTRO: alterar senha do ADMIN ===\n");
    if (!cadastro_prefixo()) return false;
    kbd_digitar("0");
    kbd_digitar(nova); kbd_press_ok();
    kbd_digitar(nova); kbd_press_ok();
    cadastro_sufixo();
    tranca_set_senha_admin(nova);
    printf("=== senha de admin alterada ===\n");
    return true;
}

/* Cadastra senha de usuario (manual 7.1, opcao 1 - o 3 e so na EXCLUSAO; o
 * digito errado ja fez `user-add` nao gravar). Nova senha digitada 2x. */
static bool op_cadastrar_usuario(const char *nova)
{
    printf("\n=== CADASTRO: senha de USUARIO ===\n");
    if (!cadastro_prefixo()) return false;
    kbd_digitar("1");   /* manual: cadastrar usuario = 1 (o 3 e so na EXCLUSAO) */
    kbd_digitar(nova); kbd_press_ok();
    kbd_digitar(nova); kbd_press_ok();
    cadastro_sufixo();
    printf("=== usuario cadastrado ===\n");
    return true;
}

/* Cadastra senha de visitante (manual 7.1, opcao 4): vale UMA abertura e a
 * tranca a apaga sozinha depois do uso. */
static bool op_cadastrar_visitante(const char *nova)
{
    printf("\n=== CADASTRO: senha de VISITANTE ===\n");
    if (!cadastro_prefixo()) return false;
    kbd_digitar("4");
    kbd_digitar(nova); kbd_press_ok();
    kbd_digitar(nova); kbd_press_ok();
    cadastro_sufixo();
    printf("=== visitante cadastrado ===\n");
    return true;
}

/* --- Exclusao de senhas (usa o botao de cadastro IO12; PORTA ABERTA) --- */

/* Sufixo das EXCLUSOES: ao contrario do cadastro, a exclusao NAO tem ✓ final
 * (fluxogramas "apagar senhas" do manual): a individual termina no ✓ UNICO de
 * confirmacao (passo 6) e a em grupo termina no proprio hold de 5 s. So
 * esperamos a sequencia de bipes de confirmacao e dormimos o teclado - um OK
 * extra 100 ms apos o hold caia em cima dos bipes e a exclusao nao efetivava. */
static void exclusao_sufixo(void)
{
    vTaskDelay(pdMS_TO_TICKS(EXCLUSAO_BEEPS_MS));
    kbd_dormir();
}

/* Apaga a senha de usuario da posicao 1..4 (manual 7.1, menu de exclusao,
 * opcao 3). O ✓ e o UNICO de confirmacao (passo 6) - sem ✓ final. */
static bool op_apagar_usuario(int posicao)
{
    printf("\n=== EXCLUSAO: usuario posicao %d ===\n", posicao);
    if (!cadastro_prefixo()) return false;
    kbd_digitar("3");
    char p[2] = { (char)('0' + posicao), 0 };
    kbd_digitar(p);
    kbd_press_ok();          /* passo 6: confirma a exclusao com ✓ (unico) */
    exclusao_sufixo();
    printf("=== usuario apagado ===\n");
    return true;
}

/* Apaga a senha de visitante da posicao 1..4 (menu de exclusao, opcao 6). */
static bool op_apagar_visitante(int posicao)
{
    printf("\n=== EXCLUSAO: visitante posicao %d ===\n", posicao);
    if (!cadastro_prefixo()) return false;
    kbd_digitar("6");
    char p[2] = { (char)('0' + posicao), 0 };
    kbd_digitar(p);
    kbd_press_ok();          /* passo 6: confirma a exclusao com ✓ (unico) */
    exclusao_sufixo();
    printf("=== visitante apagado ===\n");
    return true;
}

/* Apaga TODAS as senhas de usuario: menu de exclusao (3) + hold de ⚙️ 5 s.
 * O hold JA e o ultimo passo (um ✓ extra caia nos bipes e cancelava). */
static bool op_apagar_usuarios_todos(void)
{
    printf("\n=== EXCLUSAO: TODOS os usuarios ===\n");
    if (!cadastro_prefixo()) return false;
    kbd_digitar("3");
    vTaskDelay(pdMS_TO_TICKS(MENU_SETTLE_MS));  /* deixa o bipe do menu passar */
    kbd_hold_cfg(HOLD_CFG_5S_MS);   /* o hold JA e o ultimo passo */
    exclusao_sufixo();
    printf("=== usuarios apagados ===\n");
    return true;
}

/* Apaga TODAS as senhas de visitante: menu de exclusao (6) + hold de 5 s. */
static bool op_apagar_visitantes_todos(void)
{
    printf("\n=== EXCLUSAO: TODOS os visitantes ===\n");
    if (!cadastro_prefixo()) return false;
    kbd_digitar("6");
    vTaskDelay(pdMS_TO_TICKS(MENU_SETTLE_MS));  /* deixa o bipe do menu passar */
    kbd_hold_cfg(HOLD_CFG_5S_MS);   /* o hold JA e o ultimo passo */
    exclusao_sufixo();
    printf("=== visitantes apagados ===\n");
    return true;
}

/* --- Reset ao estado inicial conhecido (PORTA ABERTA) ------------------ */

/* Garante o estado de fabrica logico: admin = "1234" e zero senhas de
 * usuario/visitante. A troca de senha do admin (fluxo com risco de lockout se
 * a tranca recusar em silencio) so e digitada quando a senha registrada JA nao
 * e a de fabrica - se ja for "1234", pula direto para as exclusoes. Roda como
 * uma unica operacao na task "tranca", entao nenhum outro comando se intercala. */
static bool op_reset(void)
{
    printf("\n=== RESET: estado inicial (admin %s, sem usuarios/visitantes) ===\n",
           SENHA_ADMIN_FABRICA);
    bool ok = true;
    if (strcmp(g_senha_admin, SENHA_ADMIN_FABRICA) != 0)
        ok = op_set_admin(SENHA_ADMIN_FABRICA) && ok;
    ok = op_apagar_usuarios_todos() && ok;
    ok = op_apagar_visitantes_todos() && ok;
    printf("=== reset %s ===\n", ok ? "concluido" : "FALHOU");
    return ok;
}

/* ===================================================================== */
/*  Task "tranca" - dona do teclado, consome a fila de comandos           */
/* ===================================================================== */

/* Despacha um comando da fila para a sequencia op_* correspondente. Roda
 * APENAS na task "tranca" - e o unico caminho ate o teclado. */
static bool executar(const tranca_cmd_t *c)
{
    switch (c->op) {
    case OP_ABRIR:              return op_abrir(c->senha);
    case OP_ABRIR_SIL:          return op_abrir_silenciosa(c->senha);
    case OP_ABRIR_ANTI:         return op_abrir_antifurto(c->senha);
    case OP_TRANCAR:            return op_trancar();
    case OP_TRAVAUTO:           return op_travamento_auto(c->arg != 0, c->senha);
    case OP_VOLUME:             return op_volume(c->arg);
    case OP_SET_ADMIN:          return op_set_admin(c->senha);
    case OP_CAD_USUARIO:        return op_cadastrar_usuario(c->senha);
    case OP_CAD_VISITANTE:      return op_cadastrar_visitante(c->senha);
    case OP_APAGAR_USUARIO:     return op_apagar_usuario(c->arg);
    case OP_APAGAR_VISITANTE:   return op_apagar_visitante(c->arg);
    case OP_APAGAR_USUARIOS:    return op_apagar_usuarios_todos();
    case OP_APAGAR_VISITANTES:  return op_apagar_visitantes_todos();
    case OP_RESET:              return op_reset();
    }
    return false;
}

/* Task "tranca": consome a fila de comandos um a um (a fila de tamanho 1 + o
 * bloqueio do chamador substituem o mutex antigo), escreve o resultado e
 * libera o semaforo do chamador. */
static void tranca_task(void *arg)
{
    tranca_cmd_t cmd;
    for (;;) {
        xQueueReceive(s_cmd_queue, &cmd, portMAX_DELAY);

        /* re-checa a ocupacao AQUI: o comando pode ter passado o gate de
         * enfileiramento e so agora chegar a vez dele, com o usuario tendo
         * comecado a operar nesse meio-tempo. Nao injeta em cima do usuario. */
        if (kbd_ocupado()) {
            printf("[tranca] recusado na execucao: usuario operando o teclado\n");
            tranca_emitir(TRANCA_EV_OPERACAO, TRANCA_ORIG_ESP, TRANCA_OCUPADA);
            if (cmd.ok)   *cmd.ok = false;
            if (cmd.done) xSemaphoreGive(cmd.done);
            continue;
        }

        /* marca ESP_ATUANDO em volta da sequencia: a task "sensor" usa isso para
         * atribuir a transicao ao ESP (e nao ao usuario) e nao armar o cooldown;
         * o sniff (fase B) usa para sinalizar colisao em vez de decodificar */
        kbd_colisao_reset();
        kbd_esp_inicio();
        bool ok = executar(&cmd);
        kbd_esp_fim();

        tranca_status_t st;
        if (kbd_colisao()) {
            /* usuario mexeu no meio da injecao: press_key parou de injetar
             * (poison). Nao da para "consertar" o menu as cegas - leva a FR10 a
             * um estado conhecido (dorme + aguarda o menu expirar sozinho) e
             * reporta ABORTADA. O usuario tem prioridade (esta na porta). */
            kbd_dormir();
            vTaskDelay(pdMS_TO_TICKS(CONFIRM_TIMEOUT_MS));
            ok = false;
            st = TRANCA_ABORTADA;
            printf("[tranca] operacao ABORTADA por colisao com o usuario no teclado\n");
        } else {
            st = ok ? TRANCA_OK : TRANCA_FALHOU;
        }
        tranca_emitir(TRANCA_EV_OPERACAO, TRANCA_ORIG_ESP, st);
        if (cmd.ok)   *cmd.ok = ok;
        if (cmd.done) xSemaphoreGive(cmd.done);
    }
}

/* Enfileira um comando e bloqueia ate a task "tranca" concluir.
 * Retorna false se a fila estiver cheia (tranca ocupada) ou se a operacao
 * nao confirmar. Pode ser chamado de qualquer task (console, botao, MQTT). */
static bool enviar_e_esperar(tranca_op_t op, const char *senha, int arg)
{
    if (s_cmd_queue == NULL) return false;   /* tranca_init nao chamado */

    /* arbitragem: recusa na hora se o usuario esta operando o teclado (ou dentro
     * do cooldown) - nao enfileira nem espera. Vale para TODAS as fontes, pois
     * todas passam por aqui (console USB, BLE, botao, MQTT futuro). */
    if (kbd_ocupado()) {
        printf("[tranca] recusado: usuario operando o teclado (aguarde)\n");
        tranca_emitir(TRANCA_EV_COMANDO_RECUSADO, TRANCA_ORIG_TECLADO, (int32_t)op);
        return false;
    }

    bool ok = false;
    tranca_cmd_t cmd = { .op = op, .arg = arg, .ok = &ok };
    if (senha) {
        strncpy(cmd.senha, senha, sizeof(cmd.senha) - 1);
        cmd.senha[sizeof(cmd.senha) - 1] = 0;
    }
    cmd.done = xSemaphoreCreateBinary();
    if (cmd.done == NULL) return false;

    if (xQueueSend(s_cmd_queue, &cmd, pdMS_TO_TICKS(CMD_ENQUEUE_WAIT_MS)) != pdTRUE) {
        printf("[tranca] ocupada - operacao ignorada\n");
        vSemaphoreDelete(cmd.done);
        return false;
    }
    xSemaphoreTake(cmd.done, portMAX_DELAY);
    vSemaphoreDelete(cmd.done);
    return ok;
}

/* ===================================================================== */
/*  API publica (wrappers finos sobre a fila)                             */
/* ===================================================================== */

/* Registra no firmware a senha ATUAL do admin (nao altera nada na tranca; ver
 * tranca.h). Escrita direta, sem fila: e so uma copia local usada pelas
 * sequencias de cadastro. Se ha callback de persistencia, avisa a aplicacao
 * para gravar a nova senha no NVS. */
void tranca_set_senha_admin(const char *senha)
{
    strncpy(g_senha_admin, senha, sizeof(g_senha_admin) - 1);
    g_senha_admin[sizeof(g_senha_admin) - 1] = 0;
    if (g_senha_admin_cb) g_senha_admin_cb(g_senha_admin);
}

/* Registra o callback de persistencia da senha do admin (ver tranca.h). Um so;
 * NULL desliga. Registrar apos carregar a senha salva no boot. */
void tranca_senha_admin_persistir_registrar(tranca_senha_admin_cb_t cb)
{
    g_senha_admin_cb = cb;
}

/* Confere uma senha contra a do admin registrada, sem expo-la (ver tranca.h). */
bool tranca_senha_admin_confere(const char *senha)
{
    return senha != NULL && strcmp(senha, g_senha_admin) == 0;
}

/* Consulta do arbitro (ver tranca.h): a API deve recusar agora? */
bool tranca_ocupada(void) { return kbd_ocupado(); }

/* Ferramenta de captura B1 (ver tranca.h): delega ao dono da matriz. */
void tranca_sniff_captura(int segundos) { kbd_captura(segundos); }

bool tranca_abrir(const char *senha)            { return enviar_e_esperar(OP_ABRIR,      senha, 0); }
bool tranca_abrir_silenciosa(const char *senha) { return enviar_e_esperar(OP_ABRIR_SIL,  senha, 0); }
bool tranca_abrir_antifurto(const char *senha)  { return enviar_e_esperar(OP_ABRIR_ANTI, senha, 0); }
bool tranca_trancar(void)                       { return enviar_e_esperar(OP_TRANCAR,    NULL,  0); }
/* Abertura com a senha do admin registrada (ver tranca.h): o comando copia a
 * senha para a fila, entao g_senha_admin nao vaza para fora do componente. */
bool tranca_abrir_admin(void)                   { return enviar_e_esperar(OP_ABRIR, g_senha_admin, 0); }

/* As funcoes de configuracao/cadastro devolvem o resultado da SEQUENCIA (ver
 * tranca.h): true = executou ate o fim; false = ocupada, porta nao abriu ou
 * colisao com o usuario. NAO e confirmacao de que a senha foi gravada - a FR10
 * nao expoe isso. Antes retornavam void; o valor sempre existiu (a task calcula
 * o status), so era descartado. O console ignora o retorno, entao a mudanca nao
 * quebra nada; quem usa e o agente MQTT, para responder o cfg/res. */
bool tranca_travamento_auto(bool ativar, const char *senha)
{
    return enviar_e_esperar(OP_TRAVAUTO, senha, ativar ? 1 : 0);
}

/* Travamento automatico com a senha do admin registrada (ver tranca.h): a senha
 * e copiada para a fila aqui dentro, entao g_senha_admin nao sai do componente
 * nem precisa viajar pela rede ate o ESP. */
bool tranca_travamento_auto_admin(bool ativar)
{
    return enviar_e_esperar(OP_TRAVAUTO, g_senha_admin, ativar ? 1 : 0);
}

bool tranca_volume(int passos)            { return enviar_e_esperar(OP_VOLUME, NULL, passos); }
bool tranca_set_admin(const char *nova)   { return enviar_e_esperar(OP_SET_ADMIN, nova, 0); }
bool tranca_cadastrar_usuario(const char *nova)   { return enviar_e_esperar(OP_CAD_USUARIO,   nova, 0); }
bool tranca_cadastrar_visitante(const char *nova) { return enviar_e_esperar(OP_CAD_VISITANTE, nova, 0); }
bool tranca_apagar_usuario(int posicao)      { return enviar_e_esperar(OP_APAGAR_USUARIO,   NULL, posicao); }
bool tranca_apagar_visitante(int posicao)    { return enviar_e_esperar(OP_APAGAR_VISITANTE, NULL, posicao); }
bool tranca_apagar_usuarios_todos(void)      { return enviar_e_esperar(OP_APAGAR_USUARIOS,   NULL, 0); }
bool tranca_apagar_visitantes_todos(void)    { return enviar_e_esperar(OP_APAGAR_VISITANTES, NULL, 0); }
bool tranca_reset(void)                      { return enviar_e_esperar(OP_RESET, NULL, 0); }

/* ===================================================================== */
/*  Inicializacao                                                         */
/* ===================================================================== */

/* Inicializa o componente: GPIOs do teclado e do sensor, fila de comandos e a
 * task "tranca". Idempotente (fila/task so na 1a chamada). Ver tranca.h. */
void tranca_init(void)
{
    kbd_init();      /* matriz + tamper + botao de cadastro + servico de ISR */
    sensor_init();   /* sensor de lingueta + task "sensor"                   */

    if (s_cmd_queue == NULL) {
        s_cmd_queue = xQueueCreate(1, sizeof(tranca_cmd_t));
        assert(s_cmd_queue != NULL);
    }
    if (s_tranca_task == NULL) {
        BaseType_t r = xTaskCreate(tranca_task, "tranca", 4096, NULL,
                                   TRANCA_TASK_PRIO, &s_tranca_task);
        assert(r == pdPASS);
    }
}
