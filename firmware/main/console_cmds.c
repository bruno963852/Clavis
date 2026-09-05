/*
 * console_cmds.c - implementacao do console de comandos da tranca.
 *
 * REPL sobre USB Serial JTAG: os comandos sao digitados no proprio
 * `idf.py monitor`. Cada comando chama uma funcao da API do componente `tranca`.
 * Digite `help` para ver a lista completa.
 */

#include "console_cmds.h"
#include "sdkconfig.h"

/* Os comandos sao compilados se QUALQUER transporte de console existir
 * (REPL USB ou console BLE); o REPL em si fica atras do proprio Kconfig. */
#if CONFIG_TRANCA_CONSOLE_ENABLED || CONFIG_TRANCA_BLE_CONSOLE

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_console.h"
#include "argtable3/argtable3.h"
#include "tranca.h"
#include "nvs_controller.h"
#include "monitor_controller.h"
#include "ble_console_controller.h"   /* ble_console_esquecer_bonds (comando ble-forget) */
#include "wifi_controller.h"          /* estado da rede (comando provisao)              */
#include "mqtt_agent.h"               /* estado do agente (comando provisao)            */
#include "cmd_verify.h"               /* autoteste do anti-replay (comando hmac-test)   */
#include "esp_system.h"               /* esp_restart (comando reboot)                   */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SENHA_ABRIR_DEFAULT "1234"

/* argtable comum aos comandos que recebem uma unica senha. */
typedef struct { struct arg_str *senha; struct arg_end *end; } senha_arg_t;

/* ---- helper de parse ------------------------------------------------- */
/* Roda o arg_parse e, em erro, imprime a explicacao do argtable no stderr.
 * Retorna 1 em erro (handlers retornam direto). */
static int parse_ou_erro(void **argtable, struct arg_end *end, int argc, char **argv)
{
    if (arg_parse(argc, argv, argtable) != 0) {
        arg_print_errors(stderr, end, argv[0]);
        return 1;
    }
    return 0;
}

/* Formato unico de resultado das operacoes confirmadas pelo sensor. */
static void print_resultado(const char *acao, bool ok)
{
    printf(">> %s: %s\n", acao, ok ? "CONFIRMADO" : "FALHOU");
}

/* ===================================================================== */
/*  estado / trancar / *-del-all  (sem argumentos)                        */
/* ===================================================================== */

/* `estado`: leitura instantanea do sensor de lingueta + arbitro. */
static int cmd_estado(int argc, char **argv)
{
    printf(">> porta: %s\n", tranca_esta_trancada() ? "TRANCADA" : "DESTRANCADA");
    if (tranca_ocupada())
        printf(">> teclado: OCUPADO (usuario operando; comandos recusados)\n");
    return 0;
}

/* `eventos`: despeja o ring buffer do monitor (acoes locais + do ESP). */
static int cmd_eventos(int argc, char **argv)
{
    monitor_dump();
    return 0;
}

/* `sniff-cap [seg]`: captura bordas cruas da matriz p/ caracterizar a varredura
 * (fase B1). Le argv direto (arg opcional). */
static int cmd_sniff_cap(int argc, char **argv)
{
    int seg = (argc >= 2) ? atoi(argv[1]) : 3;
    tranca_sniff_captura(seg);
    return 0;
}

/* `trancar`: tranca e confirma pelo sensor. */
static int cmd_trancar(int argc, char **argv)
{
    print_resultado("trancar", tranca_trancar());
    return 0;
}

/* `user-del-all`: apaga TODAS as senhas de usuario (porta aberta). */
static int cmd_user_del_all(int argc, char **argv)
{
    tranca_apagar_usuarios_todos();
    return 0;
}

/* `visit-del-all`: apaga TODAS as senhas de visitante (porta aberta). */
static int cmd_visit_del_all(int argc, char **argv)
{
    tranca_apagar_visitantes_todos();
    return 0;
}

/* ===================================================================== */
/*  Comandos com uma senha (opcional em `abrir`, obrigatoria nos demais)  */
/* ===================================================================== */

static senha_arg_t abrir_args;

/* `abrir [senha]`: abertura comum; sem argumento usa a senha default do demo. */
static int cmd_abrir(int argc, char **argv)
{
    if (parse_ou_erro((void **)&abrir_args, abrir_args.end, argc, argv)) return 1;
    const char *senha = abrir_args.senha->count ? abrir_args.senha->sval[0]
                                                : SENHA_ABRIR_DEFAULT;
    print_resultado("abrir", tranca_abrir(senha));
    return 0;
}

static senha_arg_t abrir_sil_args;

/* `abrir-sil <senha>`: abertura em modo silencioso (sem bipes). */
static int cmd_abrir_sil(int argc, char **argv)
{
    if (parse_ou_erro((void **)&abrir_sil_args, abrir_sil_args.end, argc, argv)) return 1;
    print_resultado("abrir-sil", tranca_abrir_silenciosa(abrir_sil_args.senha->sval[0]));
    return 0;
}

static senha_arg_t abrir_anti_args;

/* `abrir-anti <senha>`: abertura com prefixo de digitos aleatorios. */
static int cmd_abrir_anti(int argc, char **argv)
{
    if (parse_ou_erro((void **)&abrir_anti_args, abrir_anti_args.end, argc, argv)) return 1;
    print_resultado("abrir-anti", tranca_abrir_antifurto(abrir_anti_args.senha->sval[0]));
    return 0;
}

static senha_arg_t admin_senha_args;

/* `admin-senha <senha>`: informa ao FIRMWARE a senha atual do admin (nao muda
 * nada na tranca; os cadastros digitam essa senha). */
static int cmd_admin_senha(int argc, char **argv)
{
    if (parse_ou_erro((void **)&admin_senha_args, admin_senha_args.end, argc, argv)) return 1;
    tranca_set_senha_admin(admin_senha_args.senha->sval[0]);
    printf(">> senha do admin registrada no firmware.\n");
    return 0;
}

static senha_arg_t selftest_args;

/* `selftest <senha_admin>`: autoteste DESTRUTIVO (apaga usuarios/visitantes);
 * a senha e exigida como argumento justamente para nao rodar por engano. */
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

static senha_arg_t reset_args;

/* `reset <senha_admin>`: DESTRUTIVO - volta a tranca ao estado inicial
 * conhecido (admin 1234, zero usuarios/visitantes; porta aberta). A senha e
 * argumento obrigatorio para nao rodar por engano, como no selftest. */
static int cmd_reset(int argc, char **argv)
{
    if (parse_ou_erro((void **)&reset_args, reset_args.end, argc, argv)) return 1;
    const char *s = reset_args.senha->sval[0];
    printf("\n*** ATENCAO: o reset volta a senha do admin para 1234 e APAGA todas\n");
    printf("*** as senhas de usuario/visitante. Exige a PORTA ABERTA.\n");
    tranca_set_senha_admin(s);
    print_resultado("reset", tranca_reset());
    return 0;
}

static senha_arg_t admin_set_args;

/* `admin-set <nova>`: ALTERA a senha do admin na tranca (porta aberta). */
static int cmd_admin_set(int argc, char **argv)
{
    if (parse_ou_erro((void **)&admin_set_args, admin_set_args.end, argc, argv)) return 1;
    tranca_set_admin(admin_set_args.senha->sval[0]);
    return 0;
}

static senha_arg_t user_add_args;

/* `user-add <senha>`: cadastra senha de usuario (porta aberta). */
static int cmd_user_add(int argc, char **argv)
{
    if (parse_ou_erro((void **)&user_add_args, user_add_args.end, argc, argv)) return 1;
    tranca_cadastrar_usuario(user_add_args.senha->sval[0]);
    return 0;
}

static senha_arg_t visit_add_args;

/* `visit-add <senha>`: cadastra senha de visitante, valida para UMA abertura. */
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

/* `travauto <on|off> <senha>`: liga/desliga o travamento automatico. */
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
/*  tempo [nome] [ms|default]  -  tempos das sequencias (persistem no NVS) */
/* ===================================================================== */

static void tempo_print(tranca_tempo_id_t id)
{
    uint32_t atual = tranca_tempo_get(id);
    uint32_t def   = tranca_tempo_default(id);
    printf("  %-15s %6u ms  (default %5u%s)  %s\n",
           tranca_tempo_nome(id), (unsigned)atual, (unsigned)def,
           atual != def ? " *" : "", tranca_tempo_descricao(id));
}

/* Sem argtable pelo mesmo motivo do `volume`: subcomando variavel (0-2 args)
 * fica mais simples lendo argv direto. */
static int cmd_tempo(int argc, char **argv)
{
    if (argc == 1) {
        printf("tempos das sequencias (* = alterado; persistem no NVS):\n");
        for (int i = 0; i < TRANCA_TEMPO_COUNT; i++)
            tempo_print((tranca_tempo_id_t)i);
        printf("uso: tempo <nome> <ms> | tempo <nome> default | tempo default\n");
        return 0;
    }

    if (argc == 2 && strcmp(argv[1], "default") == 0) {
        esp_err_t err = nvs_controller_tempos_restaurar_todos();
        if (err != ESP_OK) { printf("erro ao restaurar: %s\n", esp_err_to_name(err)); return 1; }
        printf(">> todos os tempos restaurados ao default.\n");
        return 0;
    }

    tranca_tempo_id_t id;
    if (!tranca_tempo_por_nome(argv[1], &id)) {
        printf("tempo desconhecido: '%s' (rode `tempo` para listar)\n", argv[1]);
        return 1;
    }

    if (argc == 2) { tempo_print(id); return 0; }

    if (argc == 3) {
        esp_err_t err;
        if (strcmp(argv[2], "default") == 0) {
            err = nvs_controller_tempo_restaurar(id);
        } else {
            char *fim;
            long ms = strtol(argv[2], &fim, 10);
            if (*fim != 0 || ms < 0) {
                printf("valor invalido: '%s' (ms >= 0)\n", argv[2]);
                return 1;
            }
            err = nvs_controller_tempo_salvar(id, (uint32_t)ms);
            if (err == ESP_ERR_INVALID_ARG) { printf("valor fora da faixa (max 60000 ms)\n"); return 1; }
        }
        if (err != ESP_OK) { printf("erro no NVS: %s\n", esp_err_to_name(err)); return 1; }
        tempo_print(id);
        return 0;
    }

    printf("uso: tempo [nome] [ms|default] | tempo default\n");
    return 1;
}

/* ===================================================================== */
/*  ble-forget  -  apaga bonds BLE antigos (transicao do esquema com PIN)  */
/* ===================================================================== */

#if CONFIG_TRANCA_BLE_CONSOLE

/* `ble-forget`: apaga bonds BLE remanescentes. Sem pareamento por PIN, mas o
 * celular pode ter guardado uma chave de um esquema anterior e insistir em
 * cifrar com ela; limpar aqui (e esquecer o dispositivo no Android) resolve. O
 * console BLE autentica pela SENHA DO ADMIN (digitada como 1a linha), nao ha
 * senha BLE separada. */
static int cmd_ble_forget(int argc, char **argv)
{
    ble_console_esquecer_bonds();
    return 0;
}

#endif  /* CONFIG_TRANCA_BLE_CONSOLE */

/* ===================================================================== */
/*  reboot / provisao remota (Wi-Fi + MQTT) / hmac-test                   */
/* ===================================================================== */

/* `reboot`: reinicia o ESP (aplica provisao nova de Wi-Fi/MQTT). Pequena pausa
 * para a resposta chegar ao console/BLE antes do reset. */
static int cmd_reboot(int argc, char **argv)
{
    printf(">> reiniciando...\n");
    fflush(stdout);
    vTaskDelay(pdMS_TO_TICKS(300));
    esp_restart();
    return 0;
}

#if CONFIG_TRANCA_MQTT_AGENT

/* `wifi <ssid> [senha]`: grava as credenciais no NVS. Sem argtable: a senha e
 * opcional (rede aberta) e o argtable trataria '-' como opcao. */
static int cmd_wifi(int argc, char **argv)
{
    if (argc < 2 || argc > 3) { printf("uso: wifi <ssid> [senha]\n"); return 1; }
    esp_err_t err = nvs_controller_wifi_salvar(argv[1], argc == 3 ? argv[2] : "");
    if (err == ESP_ERR_INVALID_ARG) { printf("ssid 1..32 chars; senha ate 64\n"); return 1; }
    if (err != ESP_OK) { printf("erro no NVS: %s\n", esp_err_to_name(err)); return 1; }
    printf(">> Wi-Fi salvo (ssid '%s'%s). Rode `reboot` para aplicar.\n",
           argv[1], argc == 3 ? "" : ", rede aberta");
    return 0;
}

/* `mqtt-broker <host> [porta]`: grava host/porta do broker no NVS. */
static int cmd_mqtt_broker(int argc, char **argv)
{
    if (argc < 2 || argc > 3) { printf("uso: mqtt-broker <host> [porta=1883]\n"); return 1; }
    long porta = 1883;
    if (argc == 3) {
        char *fim;
        porta = strtol(argv[2], &fim, 10);
        if (*fim != 0 || porta < 1 || porta > 65535) { printf("porta invalida\n"); return 1; }
    }
    esp_err_t err = nvs_controller_mqtt_broker_salvar(argv[1], (uint16_t)porta);
    if (err != ESP_OK) { printf("erro: %s\n", esp_err_to_name(err)); return 1; }
    printf(">> broker salvo: %s:%ld. Rode `reboot` para aplicar.\n", argv[1], porta);
    return 0;
}

/* `mqtt-cred <device_id> <mqtt_secret> <cmd_key>`: grava as credenciais do device
 * (as tres exibidas UMA vez pelo back-end ao cadastrar). Nao ecoa os segredos. */
static int cmd_mqtt_cred(int argc, char **argv)
{
    if (argc != 4) { printf("uso: mqtt-cred <device_id> <mqtt_secret> <cmd_key>\n"); return 1; }
    esp_err_t err = nvs_controller_mqtt_cred_salvar(argv[1], argv[2], argv[3]);
    if (err == ESP_ERR_INVALID_ARG) { printf("tamanhos invalidos (id/segredo ate 63, cmd_key ate 79)\n"); return 1; }
    if (err != ESP_OK) { printf("erro no NVS: %s\n", esp_err_to_name(err)); return 1; }
    printf(">> credenciais do device '%s' salvas (segredos nao exibidos). Rode `reboot`.\n", argv[1]);
    return 0;
}

/* `provisao`: o que esta configurado (SEM segredos) + estado de rede/hora/MQTT. */
static int cmd_provisao(int argc, char **argv)
{
    char ssid[33], senha[65], host[64], devid[64], seg[64], key[80];
    uint16_t porta = 0;
    bool w = nvs_controller_wifi_get(ssid, sizeof ssid, senha, sizeof senha);
    bool b = nvs_controller_mqtt_broker_get(host, sizeof host, &porta);
    bool c = nvs_controller_mqtt_cred_get(devid, sizeof devid, seg, sizeof seg, key, sizeof key);
    printf(">> wifi:    %s%s\n", w ? ssid : "(nao provisionado)",
           (w && !senha[0]) ? " (rede aberta)" : "");
    if (b) printf(">> broker:  %s:%u\n", host, (unsigned)porta);
    else   printf(">> broker:  (nao provisionado)\n");
    printf(">> device:  %s | segredo mqtt: %s | cmd_key: %s\n",
           c ? devid : "(nao provisionado)", c ? "ok" : "-", c ? "ok" : "-");
    printf(">> rede:    %s | hora: %s | mqtt: %s\n",
           wifi_conectado() ? "conectado" : (wifi_iniciado() ? "sem IP" : "dormente"),
           wifi_hora_sincronizada() ? "sincronizada" : "NAO sincronizada",
           mqtt_agent_conectado() ? "conectado" : "desconectado");
    return 0;
}

/* `hmac-test`: autoteste do anti-replay (ver cmd_verify_selftest). */
static int cmd_hmac_test(int argc, char **argv)
{
    return cmd_verify_selftest() ? 0 : 1;
}

#endif  /* CONFIG_TRANCA_MQTT_AGENT */

/* ===================================================================== */
/*  user-del <1-4> / visit-del <1-4>                                      */
/* ===================================================================== */

static struct { struct arg_int *pos; struct arg_end *end; } user_del_args;

/* `user-del <1-4>`: apaga a senha de usuario da posicao dada (porta aberta). */
static int cmd_user_del(int argc, char **argv)
{
    if (parse_ou_erro((void **)&user_del_args, user_del_args.end, argc, argv)) return 1;
    int pos = user_del_args.pos->ival[0];
    if (pos < 1 || pos > 4) { printf("posicao deve ser 1..4\n"); return 1; }
    tranca_apagar_usuario(pos);
    return 0;
}

static struct { struct arg_int *pos; struct arg_end *end; } visit_del_args;

/* `visit-del <1-4>`: apaga a senha de visitante da posicao dada. */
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

/* Registra um comando sem argtable (sem argumentos, ou que le argv direto). */
static void reg_simples(const char *cmd, const char *help, esp_console_cmd_func_t func)
{
    const esp_console_cmd_t c = { .command = cmd, .help = help, .func = func };
    ESP_ERROR_CHECK(esp_console_cmd_register(&c));
}

/* Registra todos os comandos da tranca no esp_console (uma vez, via
 * console_registrar_comandos). Novos comandos entram aqui. */
static void registrar_comandos(void)
{
    /* sem argumentos */
    reg_simples("estado", "Mostra se a porta esta trancada/destrancada", cmd_estado);
    reg_simples("eventos", "Lista os ultimos eventos monitorados (acoes locais e do ESP)", cmd_eventos);
    reg_simples("sniff-cap", "Captura bordas da matriz p/ caracterizar a varredura: sniff-cap [seg]", cmd_sniff_cap);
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
    reg_senha("reset",       "Estado inicial: admin volta a 1234 e apaga usuarios/visitantes (DESTRUTIVO; porta aberta) <senha_admin>", cmd_reset, &reset_args, false);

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

    /* tempos das sequencias (persistem no NVS) */
    reg_simples("tempo", "Mostra/ajusta os tempos das sequencias: tempo [nome] [ms|default]", cmd_tempo);

#if CONFIG_TRANCA_BLE_CONSOLE
    /* limpeza de bonds BLE antigos (o console BLE autentica pela senha do admin) */
    reg_simples("ble-forget", "Apaga bonds BLE antigos (use se o celular insistir em cifrar)", cmd_ble_forget);
#endif

    /* reinicia o ESP (aplica provisao nova) - sempre disponivel */
    reg_simples("reboot", "Reinicia o ESP (aplica provisao de Wi-Fi/MQTT)", cmd_reboot);

#if CONFIG_TRANCA_MQTT_AGENT
    /* provisao do agente remoto (Wi-Fi + broker + credenciais do device; NVS) */
    reg_simples("wifi",        "Provisiona Wi-Fi (NVS): wifi <ssid> [senha]; depois reboot", cmd_wifi);
    reg_simples("mqtt-broker", "Provisiona o broker (NVS): mqtt-broker <host> [porta=1883]", cmd_mqtt_broker);
    reg_simples("mqtt-cred",   "Provisiona o device (NVS): mqtt-cred <device_id> <mqtt_secret> <cmd_key>", cmd_mqtt_cred);
    reg_simples("provisao",    "Mostra a provisao remota (sem segredos) e o estado rede/hora/MQTT", cmd_provisao);
    reg_simples("hmac-test",   "Autoteste do anti-replay (HMAC vs backend + logica)", cmd_hmac_test);
#endif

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

/* Registro compartilhado entre os transportes (REPL USB e console BLE); ver
 * console_cmds.h. Exige o esp_console ja inicializado por quem chama. */
void console_registrar_comandos(void)
{
    static bool registrado;   /* REPL USB e console BLE compartilham o registro */
    if (registrado) return;
    registrado = true;
    ESP_ERROR_CHECK(esp_console_register_help_command());
    registrar_comandos();
}

#else  /* nenhum transporte de console habilitado */

void console_registrar_comandos(void) { }

#endif

#if CONFIG_TRANCA_CONSOLE_ENABLED

/* Sobe o REPL interativo no USB Serial JTAG (o proprio `idf.py monitor`): cria
 * o dispositivo, registra os comandos e inicia o laco do REPL em task propria
 * do esp_console. */
void console_tranca_start(void)
{
    esp_console_repl_t *repl = NULL;
    esp_console_repl_config_t repl_config = ESP_CONSOLE_REPL_CONFIG_DEFAULT();
    repl_config.prompt = "tranca>";
    repl_config.max_cmdline_length = 128;

    esp_console_dev_usb_serial_jtag_config_t hw =
        ESP_CONSOLE_DEV_USB_SERIAL_JTAG_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_console_new_repl_usb_serial_jtag(&hw, &repl_config, &repl));

    console_registrar_comandos();

    ESP_ERROR_CHECK(esp_console_start_repl(repl));
}

#else  /* REPL USB desabilitado por Kconfig (CONFIG_TRANCA_CONSOLE_ENABLED=n) */

void console_tranca_start(void) { }

#endif
