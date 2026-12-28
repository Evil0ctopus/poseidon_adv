/*
 * c5_uart.h — Wired UART2 transport for Scout Cap v1.0 on Cardputer-Adv.
 *
 * Pin assignment on the 14-pin expansion header:
 *   UART2 RX = GPIO 6 (connected to Scout Cap ESP32-C5 TX = GPIO 7)
 *   UART2 TX = GPIO 5 (connected to Scout Cap ESP32-C5 RX = GPIO 6)
 *   RST      = -1     (GPIO 4 is NEVER configured or driven — cross-batch no-reset design)
 *
 * Coexistence & glitch-free fallback:
 *   - Probes with read-only C5+IDENT (max 2 x 120 ms) when LoRa, CC1101, nRF24,
 *     and nRF52 hats are inactive; after an IDENT hit, optionally performs a
 *     bounded <=75 ms @SC|1|INFO heap telemetry read and re-anchors on C5+HELLO.
 *   - On probe miss or teardown, detaches UART2 and parks GPIO 6 = INPUT,
 *     GPIO 5 = INPUT_PULLUP (keeps CAP-LoRa1262 NSS deselected HIGH without
 *     hard-driving Hydra RF CC1101 GDO0).
 *   - c5_uart_release() sends C5+QUIET to return C5 GPIO 7 to QUIET_HIZ before
 *     handing the top header to LoRa / CC1101 / nRF24 / nRF52 drivers.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "c5_uart_proto.h"

static constexpr int      C5_UART_PERIPH_NUM = 2;
static constexpr int      C5_UART_RX_PIN     = 6;
static constexpr int      C5_UART_TX_PIN     = 5;
static constexpr int      C5_UART_RST_PIN    = -1;
static constexpr uint32_t C5_UART_BAUD       = 115200u;

static_assert(C5_UART_RST_PIN == -1,
              "Scout Cap UART driver must never drive GPIO 4 reset");

/* Locally-administered unicast sentinel MAC identifying the wired Scout Cap
 * slot in c5_cmd's peer table (never passed to esp_now_add_peer/esp_now_send). */
static constexpr uint8_t C5_UART_SENTINEL_MAC[6] = {
    0x02u, 0x50u, 0x51u, 0x43u, 0x35u, 0x01u
};

/* Callback hooks registered by c5_cmd.cpp so UART2 frames feed the exact same
 * peer/AP tables without holding any spinlock across HardwareSerial I/O. */
struct c5_uart_callbacks_t {
    void (*on_node_update)(const c5p_node_info_t &info, uint32_t rtt_ms);
    void (*on_node_offline)(void);
    void (*on_ap_record)(const c5p_ap_data_t &ap);
    void (*on_scan_done)(uint32_t total_count);
};

void c5_uart_set_callbacks(const c5_uart_callbacks_t &cbs);

/* True only when LoRa, CC1101, nRF24, and nRF52 top-header drivers are all idle. */
bool c5_uart_can_touch_pins(void);

/* Idempotent non-intrusive probe (max 2 x 120 ms read-only C5+IDENT).
 * Returns true if a wired Scout Cap v1.0 answered on UART2. */
bool c5_uart_probe(void);

/* Whether at least one probe attempt has already run since boot or last release. */
bool c5_uart_was_probed(void);

/* Non-blocking drain of UART2 RX ring buffer + idle keepalive check. */
void c5_uart_poll(void);

/* Clean session stop from c5_stop(): sends C5+STOP + C5+QUIET and parks pins. */
void c5_uart_stop(void);

/* Mutual-exclusion release hook called at the top of lora_begin(), cc1101_begin(),
 * nrf24_begin(), and NRF52Hardware::begin(). Sends C5+QUIET so C5 TX returns to
 * high-Z before releasing UART2 and G5/G6. */
void c5_uart_release(void);

bool     c5_uart_is_online(void);
uint32_t c5_uart_rtt_ms(void);
uint16_t c5_uart_heap_kb(void);
bool     c5_uart_supports_cmd(uint8_t cmd_type);

/* Wired command dispatchers (return true if dispatched to wired Scout Cap). */
bool c5_uart_send_ping(void);
bool c5_uart_send_stop(void);
bool c5_uart_send_scan_5g(uint16_t duration_ms);
bool c5_uart_send_scan_2g(void);
bool c5_uart_send_timeset(uint32_t epoch_utc, int16_t tz_offset_min);
