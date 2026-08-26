/*
 * console_cmds.c - implementacao do console de comandos da tranca.
 *
 * REPL sobre USB Serial JTAG: os comandos sao digitados no proprio
 * `idf.py monitor`. Cada comando chama uma funcao da API do componente `tranca`.
 * Digite `help` para ver a lista completa.
 */

#include "console_cmds.h"
#include "sdkconfig.h"

#if CONFIG_TRANCA_CONSOLE_ENABLED

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_console.h"
#include "argtable3/argtable3.h"
#include "tranca.h"

#define SENHA_ABRIR_DEFAULT "1234"

/* argtable comum aos comandos que recebem uma unica senha. */
typedef struct { struct arg_str *senha; struct arg_end *end; } senha_arg_t;

/* ---- helper de parse ------------------------------------------------- */
static int parse_ou_erro(void **argtable, struct arg_end *end, int argc, char **argv)
{
    if (arg_parse(argc, argv, argtable) != 0) {
        arg_print_errors(stderr, end, argv[0]);
        return 1;
    }
    return 0;
}

static void print_resultado(const char *acao, bool ok)
{
    printf(">> %s: %s\n", acao, ok ? "CONFIRMADO" : "FALHOU");
}

/* ===================================================================== */
/*  estado / trancar / *-del-all  (sem argumentos)                        */
/* ===================================================================== */

static int cmd_estado(int argc, char **argv)
{
    printf(">> porta: %s\n", tranca_esta_trancada() ? "TRANCADA" : "DESTRANCADA");
    return 0;
}

static int cmd_trancar(int argc, char **argv)
{
    print_resultado("trancar", tranca_trancar());
    return 0;
}

static int cmd_user_del_all(int argc, char **argv)
{
    tranca_apagar_usuarios_todos();
    return 0;
}

static int cmd_visit_del_all(int argc, char **argv)
{
    tranca_apagar_visitantes_todos();
    return 0;
}

/* ===================================================================== */
/*  Comandos com uma senha (opcional em `abrir`, obrigatoria nos demais)  */
/* ===================================================================== */

static senha_arg_t abrir_args;

static int cmd_abrir(int argc, char **argv)
{
    if (parse_ou_erro((void **)&abrir_args, abrir_args.end, argc, argv)) return 1;
    const char *senha = abrir_args.senha->count ? abrir_args.senha->sval[0]
                                                : SENHA_ABRIR_DEFAULT;
    print_resultado("abrir", tranca_abrir(senha));
    return 0;
}

static senha_arg_t abrir_sil_args;

static int cmd_abrir_sil(int argc, char **argv)
{
    if (parse_ou_erro((void **)&abrir_sil_args, abrir_sil_args.end, argc, argv)) return 1;
    print_resultado("abrir-sil", tranca_abrir_silenciosa(abrir_sil_args.senha->sval[0]));
    return 0;
}

static senha_arg_t abrir_anti_args;

static int cmd_abrir_anti(int argc, char **argv)
{
    if (parse_ou_erro((void **)&abrir_anti_args, abrir_anti_args.end, argc, argv)) return 1;
    print_resultado("abrir-anti", tranca_abrir_antifurto(abrir_anti_args.senha->sval[0]));
    return 0;
}

static senha_arg_t admin_senha_args;

static int cmd_admin_senha(int argc, char **argv)
{
    if (parse_ou_erro((void **)&admin_senha_args, admin_senha_args.end, argc, argv)) return 1;
    tranca_set_senha_admin(admin_senha_args.senha->sval[0]);
    printf(">> senha do admin registrada no firmware.\n");
    return 0;
}

static senha_arg_t selftest_args;

static int cmd_selftest(int argc, char **argv)
{
    if (parse_ou_erro((void **)&selftest_args, selftest_args.end, argc, argv)) return 1;
    const char *s = selftest_args.senha->sval[0];
    printf("\n*** ATENCAO: o selftest APAGA todas as senhas de usuario/visitante\n");
    printf("*** e exige a PORTA FISICAMENTE ABERTA. Usando admin/abertura = %s\n", s);
    tranca_set_senha_admin(s);
    int falhas = tranca_selftest(s);
    printf(">> selftest: %s (%d falha(s))\n", falhas == 0 ? "OK" : "FALHOU", falhas);
    return falhas == 0 ? 0 : 1;
}

static senha_arg_t admin_set_args;

static int cmd_admin_set(int argc, char **argv)
{
    if (parse_ou_erro((void **)&admin_set_args, admin_set_args.end, argc, argv)) return 1;
    tranca_set_admin(admin_set_args.senha->sval[0]);
    return 0;
}

static senha_arg_t user_add_args;

static int cmd_user_add(int argc, char **argv)
{
    if (parse_ou_erro((void **)&user_add_args, user_add_args.end, argc, argv)) return 1;
    tranca_cadastrar_usuario(user_add_args.senha->sval[0]);
    return 0;
}

static senha_arg_t visit_add_args;

static int cmd_visit_add(int argc, char **argv)
{
    if (parse_ou_erro((void **)&visit_add_args, visit_add_args.end, argc, argv)) return 1;
    tranca_cadastrar_visitante(visit_add_args.senha->sval[0]);
    return 0;
}

/* ===================================================================== */
/*  travauto <on|off> <senha>                                             */
/* ===================================================================== */

static struct {
    struct arg_str *estado;
    struct arg_str *senha;
    struct arg_end *end;
} travauto_args;

static int cmd_travauto(int argc, char **argv)
{
    if (parse_ou_erro((void **)&travauto_args, travauto_args.end, argc, argv)) return 1;
    const char *e = travauto_args.estado->sval[0];
    bool ativar;
    if (strcmp(e, "on") == 0)       ativar = true;
    else if (strcmp(e, "off") == 0) ativar = false;
    else { printf("uso: travauto <on|off> <senha>\n"); return 1; }
    tranca_travamento_auto(ativar, travauto_args.senha->sval[0]);
    return 0;
}

/* ===================================================================== */
/*  volume <n>  (n com sinal: +aumenta, -diminui)                         */
/* ===================================================================== */

/* Sem argtable de proposito: o argtable trata "-2" como opcao (getopt) e falha.
 * Aqui lemos argv direto, entao "volume -2" funciona. */
static int cmd_volume(int argc, char **argv)
{
    if (argc != 2) { printf("uso: volume <+N|-N>  (+ aumenta, - diminui)\n"); return 1; }
    tranca_volume(atoi(argv[1]));
    return 0;
}

/* ===================================================================== */
/*  user-del <1-4> / visit-del <1-4>                                      */
/* ===================================================================== */

static struct { struct arg_int *pos; struct arg_end *end; } user_del_args;

static int cmd_user_del(int argc, char **argv)
{
    if (parse_ou_erro((void **)&user_del_args, user_del_args.end, argc, argv)) return 1;
    int pos = user_del_args.pos->ival[0];
    if (pos < 1 || pos > 4) { printf("posicao deve ser 1..4\n"); return 1; }
    tranca_apagar_usuario(pos);
    return 0;
}

static struct { struct arg_int *pos; struct arg_end *end; } visit_del_args;

static int cmd_visit_del(int argc, char **argv)
{
    if (parse_ou_erro((void **)&visit_del_args, visit_del_args.end, argc, argv)) return 1;
    int pos = visit_del_args.pos->ival[0];
    if (pos < 1 || pos > 4) { printf("posicao deve ser 1..4\n"); return 1; }
    tranca_apagar_visitante(pos);
    return 0;
}

/* ===================================================================== */
/*  Registro                                                              */
/* ===================================================================== */

/* Registra um comando que recebe uma unica senha (opcional ou obrigatoria). */
static void reg_senha(const char *cmd, const char *help, esp_console_cmd_func_t func,
                      senha_arg_t *a, bool opcional)
{
    a->senha = opcional ? arg_str0(NULL, NULL, "<senha>", "senha")
                        : arg_str1(NULL, NULL, "<senha>", "senha");
    a->end = arg_end(2);
    const esp_console_cmd_t c = { .command = cmd, .help = help,
        .func = func, .argtable = a };
    ESP_ERROR_CHECK(esp_console_cmd_register(&c));
}

static void reg_simples(const char *cmd, const char *help, esp_console_cmd_func_t func)
{
    const esp_console_cmd_t c = { .command = cmd, .help = help, .func = func };
    ESP_ERROR_CHECK(esp_console_cmd_register(&c));
}

static void registrar_comandos(void)
{
    /* sem argumentos */
    reg_simples("estado", "Mostra se a porta esta trancada/destrancada", cmd_estado);
    reg_simples("trancar", "Tranca a porta (confirma pelo sensor)", cmd_trancar);
    reg_simples("user-del-all", "Apaga TODAS as senhas de usuario", cmd_user_del_all);
    reg_simples("visit-del-all", "Apaga TODAS as senhas de visitante", cmd_visit_del_all);

    /* uma senha */
    reg_senha("abrir",       "Abre a porta [senha opcional, default 1234]",        cmd_abrir,       &abrir_args,       true);
    reg_senha("abrir-sil",   "Abre em modo silencioso <senha>",                    cmd_abrir_sil,   &abrir_sil_args,   false);
    reg_senha("abrir-anti",  "Abre com digitos aleatorios <senha>",                cmd_abrir_anti,  &abrir_anti_args,  false);
    reg_senha("admin-senha", "Informa ao firmware a senha atual do admin <senha>", cmd_admin_senha, &admin_senha_args, false);
    reg_senha("admin-set",   "Altera a senha do admin (porta aberta) <nova>",      cmd_admin_set,   &admin_set_args,   false);
    reg_senha("user-add",    "Cadastra senha de usuario (porta aberta) <senha>",   cmd_user_add,    &user_add_args,    false);
    reg_senha("visit-add",   "Cadastra senha de visitante (porta aberta) <senha>", cmd_visit_add,   &visit_add_args,   false);
    reg_senha("selftest",    "Testa as funcoes pelo sensor (DESTRUTIVO: apaga usuarios/visitantes; porta aberta) <senha_admin>", cmd_selftest, &selftest_args, false);

    /* travauto */
    travauto_args.estado = arg_str1(NULL, NULL, "<on|off>", "ativar/desativar");
    travauto_args.senha  = arg_str1(NULL, NULL, "<senha>", "senha admin ou usuario");
    travauto_args.end    = arg_end(3);
    const esp_console_cmd_t c_trav = { .command = "travauto",
        .help = "Ativa/desativa o travamento automatico <on|off> <senha>",
        .func = cmd_travauto, .argtable = &travauto_args };
    ESP_ERROR_CHECK(esp_console_cmd_register(&c_trav));

    /* volume (sem argtable: aceita "-2" como argumento, nao como opcao) */
    reg_simples("volume", "Ajusta o volume: volume <+N|-N>  (+ aumenta, - diminui)", cmd_volume);

    /* user-del / visit-del */
    user_del_args.pos = arg_int1(NULL, NULL, "<1-4>", "posicao da senha");
    user_del_args.end = arg_end(2);
    const esp_console_cmd_t c_ud = { .command = "user-del",
        .help = "Apaga a senha de usuario na posicao <1-4>", .func = cmd_user_del,
        .argtable = &user_del_args };
    ESP_ERROR_CHECK(esp_console_cmd_register(&c_ud));

    visit_del_args.pos = arg_int1(NULL, NULL, "<1-4>", "posicao da senha");
    visit_del_args.end = arg_end(2);
    const esp_console_cmd_t c_vd = { .command = "visit-del",
        .help = "Apaga a senha de visitante na posicao <1-4>", .func = cmd_visit_del,
        .argtable = &visit_del_args };
    ESP_ERROR_CHECK(esp_console_cmd_register(&c_vd));
}

void console_tranca_start(void)
{
    esp_console_repl_t *repl = NULL;
    esp_console_repl_config_t repl_config = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    repl_config.prompt = "tranca>";
    repl_config.max_cmdline_length = 128;

    esp_console_dev_usb_serial_jtag_config_t hw =
        ESP_CONSOLE_DEV_USB_SERIAL_JTAG_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_console_new_repl_usb_serial_jtag(&hw, &repl_config, &repl));

    ESP_ERROR_CHECK(esp_console_register_help_command());
    registrar_comandos();

    ESP_ERROR_CHECK(esp_console_start_repl(repl));
}

#else  /* console desabilitado por Kconfig (CONFIG_TRANCA_CONSOLE_ENABLED=n) */

void console_tranca_start(void) { }

#endif
