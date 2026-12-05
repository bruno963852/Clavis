/*
 * ble_console_controller.c - console da tranca via BLE (Nordic UART Service).
 *
 * Transporte BLE para o MESMO console do REPL USB: o celular escreve linhas na
 * caracteristica RX, a task "blecon" as executa com esp_console_run() (mesmo
 * registro de comandos), e a saida volta por notificacoes na caracteristica TX.
 * UUIDs do NUS para funcionar de cara com apps de serial BLE (Serial Bluetooth
 * Terminal, nRF Connect...). O ESP32-S3 (como o C6 anterior) nao tem Bluetooth Classic/SPP.
 *
 * Captura da saida: o picolibc do IDF v6 tem stdout GLOBAL (nao por task),
 * entao instalamos um "tee" via funopen() no stdout/stderr globais: tudo segue
 * indo para o console USB e, quando quem imprime e a task "blecon" (os
 * handlers rodam nela durante esp_console_run), a mesma saida tambem vira
 * notificacao BLE. Logs de outras tasks (tranca, sensor) nao vazam pro BLE.
 *
 * Seguranca (e uma fechadura!): SEM PIN. O pareamento so acontece se o celular
 * quiser cifrar (porque guardou um bond) e ai e Just Works, transparente, sem
 * dialogo (io_cap NO_IO, sem MITM); REPEAT_PAIRING re-pareia sozinho se a chave
 * dessincronizar, entao a conexao nao fica caindo. A protecao de verdade e na
 * CAMADA DE APLICACAO: a 1a linha digitada no terminal E a senha (a MESMA do
 * admin da tranca), sem palavra-chave; so depois dela o console executa
 * comandos. Excesso de senhas erradas derruba a conexao (como o lockout da
 * FR10). A autenticacao e POR CONEXAO (zera no disconnect).
 * TRADE-OFF ASSUMIDO: como a cifra e Just Works (sem MITM) e a RX nao a exige,
 * um atacante com sniffer BLE por perto pode capturar a senha e os comandos.
 * Aceitavel no escopo DIY; nao use assim se precisar resistir a isso.
 */

#include "ble_console_controller.h"
#include "sdkconfig.h"

#if CONFIG_TRANCA_BLE_CONSOLE

#include <stdio.h>
#include <string.h>
#include <assert.h>
#include <sys/types.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/stream_buffer.h"

#include "esp_console.h"
#include "console_cmds.h"
#include "tranca.h"   /* tranca_senha_admin_confere (auth = senha do admin) */

#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "host/ble_hs.h"
#include "host/ble_att.h"
#include "host/ble_sm.h"
#include "host/ble_store.h"
#include "host/util/util.h"
#include "services/gap/ble_svc_gap.h"
#include "services/gatt/ble_svc_gatt.h"

void ble_store_config_init(void);   /* store de bonds do componente bt (NVS) */

#define BLE_NOME_DISPOSITIVO "tranca-fr10"
#define BLE_TASK_PRIO        3      /* console: abaixo de tranca(10)/sensor(11) */
#define BLE_TASK_STACK       8192   /* esp_console_run + argtable + printf      */
#define LINHA_MAX            128    /* mesmo limite do REPL USB                 */
#define RX_BUFFER_BYTES      512
#define NOTIFY_TENTATIVAS    5
#define NOTIFY_RETRY_MS      20     /* pacing quando faltam mbufs (nao e espera por evento) */

/* UUIDs do NUS em little-endian (base 6E400001-B5A3-F393-E0A9-E50E24DCCA9E). */
static const ble_uuid128_t UUID_NUS_SVC = BLE_UUID128_INIT(
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
    0x93, 0xf3, 0xa3, 0xb5, 0x01, 0x00, 0x40, 0x6e);
static const ble_uuid128_t UUID_NUS_RX = BLE_UUID128_INIT(   /* celular escreve */
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
    0x93, 0xf3, 0xa3, 0xb5, 0x02, 0x00, 0x40, 0x6e);
static const ble_uuid128_t UUID_NUS_TX = BLE_UUID128_INIT(   /* firmware notifica */
    0x9e, 0xca, 0xdc, 0x24, 0x0e, 0xe5, 0xa9, 0xe0,
    0x93, 0xf3, 0xa3, 0xb5, 0x03, 0x00, 0x40, 0x6e);

static uint8_t           s_own_addr_type;
static volatile uint16_t s_conn = BLE_HS_CONN_HANDLE_NONE;
static uint16_t          s_tx_val_handle;
static volatile bool     s_cccd_ligado;   /* cliente assinou notificacoes         */
static volatile bool     s_autenticado;   /* digitou a senha do admin nesta conexao */
static int               s_senha_falhas;  /* senhas erradas (por conexao)          */
static bool              s_saudado;       /* boas-vindas ja enviadas nesta conexao */

#define BLE_SENHA_MAX_FALHAS 5   /* senhas erradas que derrubam a conexao (como a FR10) */

static StreamBufferHandle_t s_rx_sb;      /* bytes crus vindos do gatt_rx_cb   */
static TaskHandle_t         s_console_task;

static FILE *s_stdout_real;               /* stdout/stderr originais (USB)     */
static FILE *s_stderr_real;

/* O canal BLE "existe" (da para notificar) quando ha conexao E o cliente
 * assinou as notificacoes. A autorizacao para EXECUTAR comandos e outra coisa
 * (s_autenticado, via `login`), checada em executar_linha. */
static bool pronto(void)
{
    return s_conn != BLE_HS_CONN_HANDLE_NONE && s_cccd_ligado;
}

/* ===================================================================== */
/*  Saida: notificacoes fatiadas por MTU + tee no stdout/stderr globais   */
/* ===================================================================== */

/* Envia `len` bytes como notificacoes na TX, fatiando por MTU-3. Chamada da
 * task blecon (via tee) e do host NimBLE (boas-vindas). Console nao e dado
 * critico: se faltarem mbufs apos as tentativas, o resto da saida e descartado. */
static void ble_enviar(const void *dado, size_t len)
{
    const uint8_t *p = dado;
    uint16_t conn = s_conn;
    if (conn == BLE_HS_CONN_HANDLE_NONE) return;

    uint16_t mtu = ble_att_mtu(conn);
    size_t max = (mtu > 3) ? (size_t)(mtu - 3) : 20;

    while (len > 0 && s_conn == conn) {
        size_t n = len < max ? len : max;
        int rc = BLE_HS_ENOMEM;
        for (int t = 0; t < NOTIFY_TENTATIVAS; t++) {
            struct os_mbuf *om = ble_hs_mbuf_from_flat(p, n);
            rc = om ? ble_gatts_notify_custom(conn, s_tx_val_handle, om)
                    : BLE_HS_ENOMEM;
            if (rc != BLE_HS_ENOMEM && rc != BLE_HS_EAGAIN) break;
            vTaskDelay(pdMS_TO_TICKS(NOTIFY_RETRY_MS));   /* pilha sem mbuf livre */
        }
        if (rc != 0) return;
        p += n;
        len -= n;
    }
}

/* Tee: repassa SEMPRE ao FILE original e, se quem imprime e a task blecon
 * (handlers de comando rodando via esp_console_run), duplica para o BLE.
 * Assinatura do funopen conforme o esp_libc (estilo newlib, int/int). */
static int tee_write(FILE *destino_real, const char *buf, int n)
{
    if (n <= 0) return n;
    fwrite(buf, 1, (size_t)n, destino_real);
    if (xTaskGetCurrentTaskHandle() == s_console_task && pronto())
        ble_enviar(buf, (size_t)n);
    return n;
}

static int tee_stdout_write(void *cookie, const char *buf, int n)
{
    return tee_write(s_stdout_real, buf, n);
}

static int tee_stderr_write(void *cookie, const char *buf, int n)
{
    return tee_write(s_stderr_real, buf, n);
}

/* Troca stdout/stderr GLOBAIS por streams funopen sem buffer que passam pelo
 * tee. Feito uma unica vez no boot, antes de o BLE subir: a troca de ponteiro
 * e atomica e printfs em andamento continuam validos no FILE antigo. */
static void instalar_tee(void)
{
    s_stdout_real = stdout;
    s_stderr_real = stderr;
    FILE *fo = funopen(NULL, NULL, tee_stdout_write, NULL, NULL);
    FILE *fe = funopen(NULL, NULL, tee_stderr_write, NULL, NULL);
    assert(fo != NULL && fe != NULL);
    /* sem buffer: cada printf chega inteiro no tee e sai na hora pelo BLE */
    setvbuf(fo, NULL, _IONBF, 0);
    setvbuf(fe, NULL, _IONBF, 0);
    stdout = fo;
    stderr = fe;
}

/* ===================================================================== */
/*  Entrada: caracteristica RX -> stream buffer -> task blecon            */
/* ===================================================================== */

/* Escrita do celular na RX (roda na task do host NimBLE): copia os bytes do
 * mbuf para o stream buffer e retorna logo - quem monta linhas e executa e a
 * task blecon, para nunca bloquear o host BLE com um comando lento. */
static int gatt_rx_cb(uint16_t conn_handle, uint16_t attr_handle,
                      struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    if (ctxt->op != BLE_GATT_ACCESS_OP_WRITE_CHR) return BLE_ATT_ERR_UNLIKELY;

    uint8_t buf[LINHA_MAX];
    uint16_t restante = OS_MBUF_PKTLEN(ctxt->om);
    uint16_t off = 0;
    while (restante > 0) {
        uint16_t n = restante < sizeof(buf) ? restante : sizeof(buf);
        if (os_mbuf_copydata(ctxt->om, off, n, buf) != 0) break;
        /* buffer cheio -> descarta: fluxo de console, nao e dado critico */
        xStreamBufferSend(s_rx_sb, buf, n, 0);
        off += n;
        restante -= n;
    }
    return 0;
}

/* A TX so tem NOTIFY; nenhum acesso direto e esperado. */
static int gatt_tx_cb(uint16_t conn_handle, uint16_t attr_handle,
                      struct ble_gatt_access_ctxt *ctxt, void *arg)
{
    return BLE_ATT_ERR_UNLIKELY;
}

static const struct ble_gatt_svc_def GATT_SVCS[] = {
    {
        .type = BLE_GATT_SVC_TYPE_PRIMARY,
        .uuid = &UUID_NUS_SVC.u,
        .characteristics = (struct ble_gatt_chr_def[]) {
            {
                /* escrita aberta no link: a autenticacao e por `login <senha>`
                 * na camada de aplicacao (executar_linha), nao pelo GATT */
                .uuid = &UUID_NUS_RX.u,
                .access_cb = gatt_rx_cb,
                .flags = BLE_GATT_CHR_F_WRITE | BLE_GATT_CHR_F_WRITE_NO_RSP,
            },
            {
                .uuid = &UUID_NUS_TX.u,
                .access_cb = gatt_tx_cb,
                .val_handle = &s_tx_val_handle,
                .flags = BLE_GATT_CHR_F_NOTIFY,
            },
            { 0 },
        },
    },
    { 0 },
};

/* ===================================================================== */
/*  Task "blecon": monta linhas e executa no esp_console                  */
/* ===================================================================== */

/* Trata a autenticacao antes de liberar o console: a 1a linha digitada JA E a
 * senha (a MESMA do admin da tranca), sem palavra-chave. Confere via
 * tranca_senha_admin_confere (sem expor a senha). Nunca ecoa a senha. Excesso
 * de erros derruba a conexao (como o lockout da FR10). Roda na task blecon. */
static void tratar_senha(const char *p)
{
    if (tranca_senha_admin_confere(p)) {
        s_autenticado = true;
        s_senha_falhas = 0;
        printf("[ble] senha correta - console liberado\n");
        ble_enviar("senha ok - digite 'help'\r\ntranca> ", 34);
        return;
    }
    s_senha_falhas++;
    printf("[ble] senha incorreta (%d/%d)\n", s_senha_falhas, BLE_SENHA_MAX_FALHAS);
    if (s_senha_falhas >= BLE_SENHA_MAX_FALHAS && s_conn != BLE_HS_CONN_HANDLE_NONE) {
        ble_enviar("senha incorreta; desconectando\r\n", 32);
        ble_gap_terminate(s_conn, BLE_ERR_REM_USER_CONN_TERM);
    } else {
        ble_enviar("senha incorreta. digite a senha:\r\n", 34);
    }
}

/* Executa uma linha completa vinda do BLE. Antes de autenticar, a linha inteira
 * e tratada como a senha (do admin) - nenhum comando roda e a senha nunca e
 * ecoada. Depois de autenticar, roda no esp_console e a saida volta pelo tee. */
static void executar_linha(char *linha)
{
    char *p = linha;
    while (*p == ' ') p++;   /* ignora espacos iniciais */

    if (!s_autenticado) {
        tratar_senha(p);
        return;
    }

    /* eco: registra o comando no monitor USB e devolve ao celular */
    printf("\ntranca(ble)> %s\n", p);

    int ret = 0;
    esp_err_t err = esp_console_run(p, &ret);
    if (err == ESP_ERR_NOT_FOUND)      printf("comando desconhecido (digite 'help')\n");
    else if (err == ESP_ERR_INVALID_ARG) { /* linha vazia: ignora */ }
    else if (err != ESP_OK)            printf("erro no console: %s\n", esp_err_to_name(err));

    ble_enviar("tranca> ", 8);   /* prompt so no BLE (no USB ja ha o REPL) */
}

/* Task "blecon": dorme no stream buffer e monta linhas terminadas em \r ou \n
 * (os apps de serial BLE variam no terminador). Linha acima do limite e
 * truncada com seguranca (excedente descartado ate o proximo terminador). */
static void ble_console_task(void *arg)
{
    static char linha[LINHA_MAX];
    size_t len = 0;
    uint8_t chunk[32];

    for (;;) {
        size_t n = xStreamBufferReceive(s_rx_sb, chunk, sizeof(chunk), portMAX_DELAY);
        for (size_t i = 0; i < n; i++) {
            char c = (char)chunk[i];
            if (c == '\n' || c == '\r') {
                if (len > 0) {
                    linha[len] = 0;
                    /* diagnostico SO no USB (nao pelo tee/BLE): tamanho da linha
                     * recebida, para caracterizar rajadas do app. Nao loga o
                     * conteudo (pode ser a senha). */
                    if (s_stdout_real)
                        fprintf(s_stdout_real, "[ble] rx linha: %u bytes\n", (unsigned)len);
                    executar_linha(linha);
                    len = 0;
                }
            } else if (len < sizeof(linha) - 1) {
                linha[len++] = c;
            }
            /* linha maior que LINHA_MAX: excedente e ignorado ate o proximo \n */
        }
    }
}

/* ===================================================================== */
/*  GAP: advertising, conexao, seguranca                                  */
/* ===================================================================== */

static int gap_event_cb(struct ble_gap_event *event, void *arg);

static void iniciar_advertising(void)
{
    /* UUID de 128 bits no advertising, nome no scan response (nao cabem os
     * dois nos 31 bytes do pacote de advertising) */
    struct ble_hs_adv_fields fields = { 0 };
    fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    fields.uuids128 = (ble_uuid128_t *)&UUID_NUS_SVC;
    fields.num_uuids128 = 1;
    fields.uuids128_is_complete = 1;
    int rc = ble_gap_adv_set_fields(&fields);
    assert(rc == 0);

    struct ble_hs_adv_fields rsp = { 0 };
    rsp.name = (uint8_t *)BLE_NOME_DISPOSITIVO;
    rsp.name_len = strlen(BLE_NOME_DISPOSITIVO);
    rsp.name_is_complete = 1;
    rc = ble_gap_adv_rsp_set_fields(&rsp);
    assert(rc == 0);

    struct ble_gap_adv_params advp = { 0 };
    advp.conn_mode = BLE_GAP_CONN_MODE_UND;
    advp.disc_mode = BLE_GAP_DISC_MODE_GEN;
    rc = ble_gap_adv_start(s_own_addr_type, NULL, BLE_HS_FOREVER,
                           &advp, gap_event_cb, NULL);
    if (rc != 0 && rc != BLE_HS_EALREADY)
        printf("[ble] falha ao anunciar; rc=%d\n", rc);
}

/* Mensagem de boas-vindas UMA vez por conexao, assim que o cliente assina as
 * notificacoes (pronto()). Pede a senha (a mesma do admin): sem ela, os
 * comandos sao recusados. */
static void saudar_se_pronto(void)
{
    if (!pronto() || s_saudado) return;
    s_saudado = true;
    static const char msg[] =
        "\r\ntranca-fr10: digite a senha do admin para liberar o console.\r\nsenha: ";
    ble_enviar(msg, sizeof(msg) - 1);
}

/* Eventos GAP. Sem PIN: se o celular quiser cifrar (porque guardou um bond),
 * o pareamento e Just Works (transparente); a auth de verdade e a senha do
 * admin em executar_linha. Roda na task do host NimBLE; nada bloqueia muito. */
static int gap_event_cb(struct ble_gap_event *event, void *arg)
{
    struct ble_gap_conn_desc desc;

    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_conn = event->connect.conn_handle;
            s_autenticado = false;   /* toda conexao comeca deslogada */
            s_senha_falhas = 0;
            printf("[ble] conectado (handle %u) - aguardando senha\n", (unsigned)s_conn);
        } else {
            iniciar_advertising();
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        printf("[ble] desconectado (motivo %d)\n", event->disconnect.reason);
        s_conn = BLE_HS_CONN_HANDLE_NONE;
        s_cccd_ligado = false;
        s_autenticado = false;   /* a autenticacao nao sobrevive a conexao */
        s_senha_falhas = 0;
        s_saudado = false;
        iniciar_advertising();
        return 0;

    case BLE_GAP_EVENT_ENC_CHANGE:
        /* Just Works: so registramos. Nao gateia nada (a senha e que libera). */
        printf("[ble] enc_change status=%d\n", event->enc_change.status);
        return 0;

    case BLE_GAP_EVENT_REPEAT_PAIRING:
        /* o celular guardou um bond que o firmware nao tem (ex.: apos ble-forget):
         * descarta o peer antigo e deixa re-parear Just Works, sem PIN. Isso
         * cura sozinho a queda por chave dessincronizada. */
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0)
            ble_store_util_delete_peer(&desc.peer_id_addr);
        return BLE_GAP_REPEAT_PAIRING_RETRY;

    case BLE_GAP_EVENT_SUBSCRIBE:
        if (event->subscribe.attr_handle == s_tx_val_handle) {
            s_cccd_ligado = event->subscribe.cur_notify;
            saudar_se_pronto();
        }
        return 0;

    case BLE_GAP_EVENT_MTU:
        printf("[ble] mtu = %u\n", (unsigned)event->mtu.value);
        return 0;

    default:
        return 0;
    }
}

/* Host caiu e vai ressincronizar (erro fatal na pilha); so registramos. */
static void on_reset(int reason)
{
    printf("[ble] host reiniciado; motivo=%d\n", reason);
}

/* Host sincronizou com o controller (boot ou apos reset): garante um endereco
 * valido e comeca a anunciar. E daqui que o advertising sempre parte. */
static void on_sync(void)
{
    int rc = ble_hs_util_ensure_addr(0);
    assert(rc == 0);
    rc = ble_hs_id_infer_auto(0, &s_own_addr_type);
    assert(rc == 0);

    uint8_t addr[6] = { 0 };
    ble_hs_id_copy_addr(s_own_addr_type, addr, NULL);
    printf("[ble] endereco %02x:%02x:%02x:%02x:%02x:%02x, anunciando como '%s'\n",
           addr[5], addr[4], addr[3], addr[2], addr[1], addr[0],
           BLE_NOME_DISPOSITIVO);

    iniciar_advertising();
}

/* Task do host NimBLE (criada por nimble_port_freertos_init): roda o laco de
 * eventos da pilha BLE inteira. */
static void host_task(void *param)
{
    nimble_port_run();               /* so retorna com nimble_port_stop() */
    nimble_port_freertos_deinit();
}

/* Apaga bonds BLE remanescentes no NVS (comando `ble-forget`). No modelo atual
 * o firmware nao cria bonds (pareamento desligado), mas podem ter sobrado de
 * um esquema anterior e fazer o celular tentar cifrar com uma chave orfa.
 * Limpar aqui + esquecer o dispositivo no celular deixa a conexao limpa/aberta.
 * Se houver conexao ativa, derruba para reconectar do zero. Roda na task blecon
 * (autenticado) ou no REPL USB. */
void ble_console_esquecer_bonds(void)
{
    int rc = ble_store_clear();
    printf("[ble] bonds apagados (rc=%d). Se o celular ainda cifrar sozinho,\n", rc);
    printf("      esqueca 'tranca-fr10' no Bluetooth do Android e reconecte.\n");
    if (s_conn != BLE_HS_CONN_HANDLE_NONE)
        ble_gap_terminate(s_conn, BLE_ERR_REM_USER_CONN_TERM);
}

/* ===================================================================== */
/*  Inicializacao                                                         */
/* ===================================================================== */

/* Sobe a pilha NimBLE (controller + host), registra o servico NUS, engata no
 * esp_console compartilhado e instala o tee de saida. Sem pareamento: a
 * seguranca e o `login <senha>` da camada de aplicacao (ver cabecalho).
 * Chamar uma vez, depois de nvs_controller_init() e do REPL USB (se houver). */
void ble_console_start(void)
{
    /* pressupoe nvs_controller_init() ja executado (calibracao de PHY usa o NVS) */
    ESP_ERROR_CHECK(nimble_port_init());

    ble_hs_cfg.reset_cb = on_reset;
    ble_hs_cfg.sync_cb = on_sync;
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;

    /* Sem PIN: IO NO_IO + sem MITM => se o celular quiser cifrar/parear, e Just
     * Works (transparente, sem dialogo). Bonding LIGADO so para o link ser
     * estavel quando o celular insiste em cifrar (ele guarda a chave); com
     * REPEAT_PAIRING o firmware re-pareia sozinho se a chave dessincronizar.
     * NAO exigimos cifra na RX (ver GATT_SVCS): a seguranca real e o
     * `login <senha>` (executar_linha), nao o link. */
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_NO_IO;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 0;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ENC | BLE_SM_PAIR_KEY_DIST_ID;

    ble_svc_gap_init();
    ble_svc_gatt_init();
    int rc = ble_gatts_count_cfg(GATT_SVCS);
    assert(rc == 0);
    rc = ble_gatts_add_svcs(GATT_SVCS);
    assert(rc == 0);
    rc = ble_svc_gap_device_name_set(BLE_NOME_DISPOSITIVO);
    assert(rc == 0);

    ble_store_config_init();         /* persistencia dos bonds (Just Works) no NVS */

    /* esp_console compartilhado: se o REPL USB ja inicializou, reaproveita */
    esp_console_config_t ccfg = ESP_CONSOLE_CONFIG_DEFAULT();
    esp_err_t e = esp_console_init(&ccfg);
    assert(e == ESP_OK || e == ESP_ERR_INVALID_STATE);
    console_registrar_comandos();

    s_rx_sb = xStreamBufferCreate(RX_BUFFER_BYTES, 1);
    assert(s_rx_sb != NULL);
    BaseType_t r = xTaskCreate(ble_console_task, "blecon", BLE_TASK_STACK,
                               NULL, BLE_TASK_PRIO, &s_console_task);
    assert(r == pdPASS);

    instalar_tee();                  /* a partir daqui a saida da blecon duplica pro BLE */

    nimble_port_freertos_init(host_task);
}

#else  /* console BLE desabilitado por Kconfig */

void ble_console_start(void) { }
void ble_console_esquecer_bonds(void) { }

#endif
