/*
 * ble_console_controller.h - console da tranca via BLE (Nordic UART Service).
 *
 * Expoe o mesmo esp_console do REPL USB por duas caracteristicas GATT (RX
 * write / TX notify), compativel com apps de "serial bluetooth". Chame
 * ble_console_start() uma vez, depois de nvs_controller_init() e tranca_init().
 */
#ifndef BLE_CONSOLE_CONTROLLER_H
#define BLE_CONSOLE_CONTROLLER_H

#ifdef __cplusplus
extern "C" {
#endif

void ble_console_start(void);

/* Apaga bonds BLE remanescentes no NVS (comando `ble-forget`). Stub vazio
 * quando o console BLE esta desabilitado. */
void ble_console_esquecer_bonds(void);

#ifdef __cplusplus
}
#endif

#endif /* BLE_CONSOLE_CONTROLLER_H */
