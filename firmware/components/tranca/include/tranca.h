/*
 * tranca.h - API de controle da fechadura Intelbras FR10 via ESP32 (hoje ESP32-S3 Super Mini).
 *
 * O componente simula, pela fiacao do conector do teclado, tudo o que um
 * usuario faria na porta: apertar teclas, "subir a tampa" do teclado (acordar)
 * e apertar o botao de cadastro. Cada funcao abaixo corresponde a uma funcao do
 * manual da FR10 (ver API.md na raiz do projeto).
 *
 * Regras de uso importantes:
 *  - Fluxos de cadastro/exclusao exigem a PORTA ABERTA e a senha do admin.
 *    Se o sensor indicar trancada, o firmware ABRE automaticamente (com a
 *    senha do admin) antes do fluxo; manter a porta fisicamente aberta
 *    continua responsabilidade de quem opera.
 *  - Chame tranca_init() uma vez antes de qualquer outra funcao.
 */
#ifndef TRANCA_H
#define TRANCA_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Inicializa os GPIOs da matriz, do tamper (IO13), do botao de cadastro (IO12)
 * e do sensor de lingueta (IO11). Deixa a matriz passiva (entrada) e o teclado
 * "dormindo". Deve ser chamada uma vez antes de qualquer outra funcao. */
void tranca_init(void);

/* Define a senha do administrador usada nos fluxos de cadastro/exclusao.
 * Padrao de fabrica da FR10 = "1234". Se um callback de persistencia estiver
 * registrado (tranca_senha_admin_persistir_registrar), ele e chamado aqui com
 * a nova senha - e por onde a aplicacao a grava no NVS. */
void tranca_set_senha_admin(const char *senha);

/* Hook de persistencia da senha do admin. Sempre que a senha registrada muda
 * (tranca_set_senha_admin, seja direto por admin-senha ou dentro dos fluxos de
 * admin-set/reset), o componente chama este callback com a nova senha, para a
 * aplicacao (main/nvs_controller.c) grava-la. Mantem a direcao de dependencia:
 * o componente continua sem conhecer o NVS. Registrar DEPOIS de carregar a
 * senha salva no boot, senao a propria carga regrava o valor lido (desgaste do
 * flash). O callback roda no contexto de quem alterou a senha (task "tranca"
 * nos fluxos de cadastro, ou a task do console em admin-senha); pode gravar no
 * NVS (a escrita e curta e nao ha atividade de teclado nesse instante). */
typedef void (*tranca_senha_admin_cb_t)(const char *senha);
void tranca_senha_admin_persistir_registrar(tranca_senha_admin_cb_t cb);

/* Confere `senha` contra a do admin registrada, SEM expo-la (o console BLE usa
 * para autenticar sem precisar ler a senha). Retorna true se conferir. */
bool tranca_senha_admin_confere(const char *senha);

/* Le o sensor de lingueta (IO11): true = porta trancada. */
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
/* Abre com a senha do admin registrada (tranca_set_senha_admin), sem o chamador
 * precisar conhece-la - e o que o agente MQTT usa apos verificar um UNLOCK. */
bool tranca_abrir_admin(void);

/* --- Configuracao e cadastro -------------------------------------------
 *
 * ATENCAO ao significado do bool destas funcoes (diferente de abrir/trancar):
 * elas retornam true quando a SEQUENCIA foi executada ate o fim, e NAO que a
 * tranca gravou a senha. A FR10 so da retorno observavel pelo sensor de
 * lingueta (abrir/trancar) e pelo buzzer (que ainda nao lemos), entao nao ha
 * oraculo para cadastro. `false` significa algo concreto: a tranca estava
 * ocupada (usuario no teclado), a porta nao pode ser aberta para o fluxo de
 * cadastro, ou o usuario colidiu com a injecao (operacao abortada). Quem
 * precisar de certeza usa tranca_selftest (destrutivo) ou testa a senha. */

/* --- Configuracao via teclado (senha + segurar CFG 3s) ---------------- */
bool tranca_travamento_auto(bool ativar, const char *senha);  /* manual 7.2 */
/* Idem com a senha do admin JA registrada, sem o chamador conhece-la (mesmo
 * padrao de tranca_abrir_admin). E o que o agente MQTT usa: assim a senha do
 * admin nunca precisa trafegar pela rede para ligar/desligar o travamento. */
bool tranca_travamento_auto_admin(bool ativar);
bool tranca_volume(int passos);   /* >0 aumenta, <0 diminui; manual 7.3 */

/* --- Cadastro de senhas (usa o botao de cadastro; PORTA ABERTA) -------- */
bool tranca_set_admin(const char *nova);            /* manual 7.1 */
bool tranca_cadastrar_usuario(const char *nova);    /* manual 7.1 */
bool tranca_cadastrar_visitante(const char *nova);  /* manual 7.1 (uso unico) */

/* --- Exclusao de senhas (usa o botao de cadastro; PORTA ABERTA) -------- */
bool tranca_apagar_usuario(int posicao);      /* posicao 1..4; manual 7.1 */
bool tranca_apagar_visitante(int posicao);    /* posicao 1..4; manual 7.1 */
bool tranca_apagar_usuarios_todos(void);      /* manual 7.1 */
bool tranca_apagar_visitantes_todos(void);    /* manual 7.1 */

/* --- Eventos / monitoramento ------------------------------------------ */
/* O componente EMITE eventos das acoes locais (sensor, teclado, arbitragem) e
 * das operacoes do ESP; quem consome (a aplicacao/monitor) registra um sink.
 * Direcao de dependencia: o componente nao conhece o monitor - so chama o
 * callback registrado. O sink roda no contexto da task que emitiu; deve ser
 * leve e nao bloquear (tipicamente so enfileira). */
typedef enum {
    TRANCA_EV_TRANCADA,               /* sensor: lingueta fechou              */
    TRANCA_EV_DESTRANCADA,            /* sensor: lingueta abriu               */
    TRANCA_EV_BOTAO,                  /* botao de comando (IO1)               */
    TRANCA_EV_USUARIO_INICIO,         /* atividade fisica detectada           */
    TRANCA_EV_USUARIO_FIM,            /* fim da atividade + cooldown           */
    TRANCA_EV_TAMPA_ABERTA,           /* tamper (quando religado)              */
    TRANCA_EV_TAMPA_FECHADA,
    TRANCA_EV_TECLA,                  /* tecla fisica decodificada (fase B)   */
    TRANCA_EV_SENHA_VISITANTE_USADA,  /* fase C                               */
    TRANCA_EV_COMANDO_RECUSADO,       /* API bloqueada por ocupacao           */
    TRANCA_EV_OPERACAO,               /* resultado de uma operacao do ESP     */
} tranca_evento_tipo_t;

typedef enum {
    TRANCA_ORIG_ESP,           /* operacao comandada pelo ESP                 */
    TRANCA_ORIG_TECLADO,       /* acao no teclado fisico                      */
    TRANCA_ORIG_BOTAO,         /* botao de comando                            */
    TRANCA_ORIG_DESCONHECIDA,
} tranca_origem_t;

/* Status de uma operacao (para console/BLE/MQTT distinguirem os casos). */
typedef enum {
    TRANCA_OK = 0,             /* confirmada pelo sensor                      */
    TRANCA_FALHOU,             /* nao confirmou (senha errada, emperrada...)  */
    TRANCA_OCUPADA,            /* recusada: usuario operando o teclado         */
    TRANCA_ABORTADA,           /* abortada por colisao com o usuario (fase B) */
} tranca_status_t;

typedef struct {
    tranca_evento_tipo_t tipo;
    tranca_origem_t      origem;
    int32_t              detalhe;   /* slot, codigo de op ou status, conforme o tipo */
    int64_t              t_us;      /* carimbo de tempo (esp_timer_get_time)  */
} tranca_evento_t;

typedef void (*tranca_evento_cb_t)(const tranca_evento_t *ev);

/* Registra o sink de eventos (um so; NULL desliga). Chamar antes de tranca_init
 * para nao perder eventos do boot. */
void tranca_eventos_registrar(tranca_evento_cb_t cb);

/* true se a API deve recusar comandos agora (usuario operando o teclado ou
 * dentro da janela de cooldown). O console usa para dar uma mensagem clara. */
bool tranca_ocupada(void);

/* Ferramenta de bancada (fase B1): captura as bordas cruas da matriz por
 * 'segundos' e despeja no console, para caracterizar o waveform da varredura
 * da FR10. Rodar com o ESP ocioso e digitar teclas conhecidas no teclado. */
void tranca_sniff_captura(int segundos);

/* --- Reset ao estado inicial conhecido (PORTA ABERTA) ------------------ */
/* DESTRUTIVO: volta a senha do admin para a de fabrica "1234" (a troca so e
 * digitada se a senha registrada for outra) e apaga TODAS as senhas de usuario
 * e visitante. Exige a senha admin ATUAL registrada correta
 * (tranca_set_senha_admin); se a porta estiver trancada, abre antes
 * automaticamente. Roda como UMA
 * operacao na fila (nenhum outro comando entra no meio). Garante o estado
 * inicial para provisionamento e testes. */
bool tranca_reset(void);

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
    TRANCA_TEMPO_WAKE_SETTLE,     /* apos acordar o teclado (tamper IO13)   */
    TRANCA_TEMPO_CAD_PULSE,       /* pulso no botao de cadastro (IO12)      */
    TRANCA_TEMPO_CAD_SETTLE,      /* apos o pulso de cadastro               */
    TRANCA_TEMPO_STEP_GAP,        /* intervalo entre passos logicos         */
    TRANCA_TEMPO_HOLD_CFG_3S,     /* "segurar CFG por 3 s" do manual        */
    TRANCA_TEMPO_HOLD_CFG_5S,     /* "segurar CFG por 5 s" do manual        */
    TRANCA_TEMPO_MENU_SETTLE,     /* apos escolher opcao de menu            */
    TRANCA_TEMPO_CONFIRM_TIMEOUT, /* espera pela mudanca do sensor          */
    TRANCA_TEMPO_EXCLUSAO_BEEPS,  /* bipes que confirmam a exclusao         */
    TRANCA_TEMPO_SENSOR_DEBOUNCE, /* debounce do sensor de lingueta (IO11)  */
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
