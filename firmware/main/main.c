/*
 * Aplicacao da tranca FR10 (ESP32-C6 Super Mini).
 *
 * main.c so inicializa e orquestra; cada responsabilidade vive no seu modulo:
 *  - componente `tranca`: lock_api.c (fila + task "tranca" + sequencias do
 *    manual), lock_keyboard_controller.c (teclado fisico), lock_sensor.c
 *    (sensor de lingueta + task "sensor");
 *  - buttons_controller.c: botao de comando do usuario (IO9), task "botao";
 *  - nvs_controller.c: persistencia de configuracao (tempos) no NVS;
 *  - console_cmds.c: REPL do esp_console em task dedicada;
 *  - ble_console_controller.c: o mesmo console via BLE (NUS), task "blecon".
 */

#include <stdio.h>
#include "sdkconfig.h"
#include "tranca.h"
#include "buttons_controller.h"
#include "nvs_controller.h"
#if CONFIG_TRANCA_CONSOLE_ENABLED
#include "console_cmds.h"
#endif
#if CONFIG_TRANCA_BLE_CONSOLE
#include "ble_console_controller.h"
#endif

/* Ponto de entrada: inicializa os modulos na ordem de dependencia (NVS antes
 * dos tempos serem usados; ISR service via tranca_init antes dos botoes;
 * REPL USB antes do BLE, que reaproveita o registro de comandos) e retorna -
 * todo o trabalho segue nas tasks dos modulos. */
void app_main(void)
{
    nvs_controller_init();   /* aplica tempos salvos ANTES da 1a sequencia */
    tranca_init();
    buttons_init();
#if CONFIG_TRANCA_CONSOLE_ENABLED
    console_tranca_start();   /* REPL em task propria (esp_console) */
#endif
#if CONFIG_TRANCA_BLE_CONSOLE
    ble_console_start();      /* mesmo console via BLE/NUS (depois do REPL:
                                 compartilham o registro de comandos) */
#endif

    printf("\n\n==== Tranca FR10 (ESP32-C6) ====\n");
#if CONFIG_TRANCA_CONSOLE_ENABLED
    printf("Botao (IO9) alterna abrir/trancar. Console pronto: digite 'help'.\n");
#else
    printf("Botao (IO9) alterna abrir/trancar. Console DESABILITADO.\n");
#endif
    printf("Estado inicial: %s\n",
           tranca_esta_trancada() ? "TRANCADA" : "DESTRANCADA");
    /* app_main retorna; o trabalho segue nas tasks (tranca, sensor, botao, REPL) */
}
