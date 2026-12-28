/*
 * c5_uart.cpp — Wired UART2 transport & top-header arbitration for Scout Cap v1.0.
 */
#include "c5_uart.h"

#include <Arduino.h>
#include <esp_system.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <string.h>

#include "cc1101_hw.h"
#include "lora_hw.h"
#include "nrf24_hw.h"
#include "nrf52_hw.h"

static constexpr size_t   C5_UART_RX_RING_BYTES     = 4096u;
static constexpr size_t   C5_POLL_AP_CHUNK          = 8u;
static constexpr uint32_t C5_PROBE_ATTEMPTS         = 2u;
static constexpr uint32_t C5_PROBE_TIMEOUT_MS       = 120u;
static constexpr uint32_t C5_INFO_SAMPLE_BUDGET_MS  = 75u;
static constexpr uint32_t C5_KEEPALIVE_IDLE_MS      = 12000u;
static constexpr uint32_t C5_STALE_RECHECK_IDLE_MS  = 20000u;
static constexpr uint32_t C5_STALE_RECHECK_WAIT_MS  = 25u;
static constexpr uint32_t C5_KEEPALIVE_TIMEOUT_MS   = 800u;
static constexpr uint32_t C5_SCAN_WATCHDOG_MS       = 6500u;
static constexpr uint32_t C5_TEARDOWN_LOCK_WAIT_MS  = 600u;

/* Dedicated HardwareSerial(2) instance. Mutually exclusive with NRF52Hardware's
 * nrfSerial(2) via c5_uart_can_touch_pins() and c5_uart_release(). */
static HardwareSerial s_serial(C5_UART_PERIPH_NUM);

static portMUX_TYPE      s_init_mux = portMUX_INITIALIZER_UNLOCKED;
static StaticSemaphore_t s_mtx_buf;
static SemaphoreHandle_t s_mtx = nullptr;

static c5_uart_callbacks_t s_cbs = {};
static c5p_line_accum_t    s_accum = {};
static c5p_node_info_t     s_info = {};

static volatile bool s_abort_probe      = false;
static bool          s_port_open        = false;
static bool          s_online           = false;
static bool          s_probed_once      = false;
static bool          s_scan_busy        = false;
static bool          s_probe_inflight   = false;
static bool          s_clock_inflight   = false;
static uint8_t       s_missed_keepalive = 0u;
static uint32_t      s_last_rx_ms       = 0u;
static uint32_t      s_probe_sent_ms    = 0u;
static uint32_t      s_clock_sent_ms    = 0u;
static uint32_t      s_scan_started_ms  = 0u;
static uint32_t      s_rtt_ms           = 0u;
static uint64_t      s_clock_session_id = 0u;
static uint64_t      s_expected_token   = 0u;
static uint32_t      s_clock_seq        = 0u;

static SemaphoreHandle_t uart_mutex(void)
{
    SemaphoreHandle_t h = nullptr;
    portENTER_CRITICAL(&s_init_mux);
    if (!s_mtx) {
        s_mtx = xSemaphoreCreateMutexStatic(&s_mtx_buf);
    }
    h = s_mtx;
    portEXIT_CRITICAL(&s_init_mux);
    return h;
}

static void park_pins_glitch_free(void)
{
    pinMode(C5_UART_RX_PIN, INPUT);
    pinMode(C5_UART_TX_PIN, INPUT_PULLUP);
}

static void write_ascii_cmd(const char *cmd, size_t len)
{
    if (!s_port_open || !cmd || len == 0u) return;
    s_serial.write(reinterpret_cast<const uint8_t *>(cmd), len);
}

static void merge_node_metadata(const c5p_node_info_t &incoming)
{
    if (incoming.brand[0])  memcpy(s_info.brand, incoming.brand, sizeof(s_info.brand));
    if (incoming.device[0]) memcpy(s_info.device, incoming.device, sizeof(s_info.device));
    if (incoming.rev[0])    memcpy(s_info.rev, incoming.rev, sizeof(s_info.rev));
    if (incoming.fw[0])     memcpy(s_info.fw, incoming.fw, sizeof(s_info.fw));
    if (incoming.gnss[0])   memcpy(s_info.gnss, incoming.gnss, sizeof(s_info.gnss));
    if (incoming.heap_kb > 0u) s_info.heap_kb = incoming.heap_kb;
    if (incoming.proto_ver > s_info.proto_ver) s_info.proto_ver = incoming.proto_ver;
    s_info.has_2g     |= incoming.has_2g;
    s_info.has_5g     |= incoming.has_5g;
    s_info.has_154    |= incoming.has_154;
    s_info.posei_caps |= incoming.posei_caps;
    s_info.ext_caps   |= incoming.ext_caps;
}

static void record_rtt_sample(uint32_t now_ms)
{
    if (s_probe_inflight) {
        const uint32_t elapsed = now_ms - s_probe_sent_ms;
        s_rtt_ms = (elapsed == 0u) ? 1u : elapsed;
        s_probe_inflight = false;
        s_missed_keepalive = 0u;
    }
}

/* Best-effort one-shot heap telemetry query right after initial IDENT hit so
 * v0.9.3 Diagnostics displays real C5 free heap KB on shipped v0.4.1 firmware
 * without modifying esp32-c5-companion. Reuses c5p_accum_feed() for strict
 * <=448B/control-byte framing and re-anchors on C5+HELLO before returning. */
static void sample_initial_heap_kb_locked(void)
{
    if (!s_port_open || s_info.heap_kb > 0u || s_abort_probe) return;
    c5p_accum_init(&s_accum);
    write_ascii_cmd("@SC|1|INFO\n", 11u);
    s_serial.flush();

    const uint32_t t0 = millis();
    bool done_ack = false;
    while (!s_abort_probe &&
           (uint32_t)(millis() - t0) < C5_INFO_SAMPLE_BUDGET_MS && !done_ack) {
        while (s_serial.available() > 0) {
            const int ch = s_serial.read();
            if (ch < 0) break;
            c5p_event_t ev = {};
            if (!c5p_accum_feed(&s_accum, static_cast<uint8_t>(ch), &ev)) continue;
            if (ev.kind == C5P_EVT_INFO_HEAP && ev.heap_bytes > 0u) {
                s_info.heap_kb = ev.heap_bytes / 1024u;
            } else if (ev.kind == C5P_EVT_INFO_DONE) {
                done_ack = true;
                break;
            }
        }
        if (!done_ack && !s_abort_probe) delay(1);
    }

    if (s_abort_probe) return;

    /* Re-anchor on stateless C5+HELLO so C5+ remains the active parser. */
    const uint32_t p0 = millis();
    write_ascii_cmd("C5+HELLO\n", 9u);
    s_serial.flush();
    c5p_accum_init(&s_accum);
    while (!s_abort_probe && (uint32_t)(millis() - p0) < 30u) {
        bool got_hello = false;
        while (s_serial.available() > 0) {
            const int b = s_serial.read();
            if (b < 0) break;
            c5p_event_t ev = {};
            if (c5p_accum_feed(&s_accum, static_cast<uint8_t>(b), &ev) &&
                ev.kind == C5P_EVT_HELLO) {
                const uint32_t rtt = millis() - p0;
                s_rtt_ms = (rtt == 0u) ? 1u : rtt;
                merge_node_metadata(ev.node);
                s_last_rx_ms = millis();
                got_hello = true;
                break;
            }
        }
        if (got_hello) break;
        delay(1);
    }
}

/* Synchronous fast recheck (<= 2 x 25 ms) when the host UI sat outside C5
 * screens for >= 20 s. Refreshes presence immediately (<3 ms when seated) or
 * cleanly tears down if the hat was unplugged during idle. */
static bool fast_recheck_presence_locked(void)
{
    for (int attempt = 0; attempt < 2 && !s_abort_probe; ++attempt) {
        const uint32_t t0 = millis();
        write_ascii_cmd("C5+IDENT\n", 9u);
        s_serial.flush();
        while (!s_abort_probe &&
               (uint32_t)(millis() - t0) < C5_STALE_RECHECK_WAIT_MS) {
            while (s_serial.available() > 0) {
                const int b = s_serial.read();
                if (b < 0) break;
                c5p_event_t ev = {};
                if (c5p_accum_feed(&s_accum, static_cast<uint8_t>(b), &ev) &&
                    ev.is_presence_proof) {
                    const uint32_t now = millis();
                    const uint32_t elapsed = now - t0;
                    s_rtt_ms = (elapsed == 0u) ? 1u : elapsed;
                    s_last_rx_ms = now;
                    s_probe_inflight = false;
                    s_missed_keepalive = 0u;
                    if (ev.kind == C5P_EVT_IDENT || ev.kind == C5P_EVT_HELLO) {
                        merge_node_metadata(ev.node);
                    }
                    return true;
                }
            }
            delay(1);
        }
    }
    return false;
}

void c5_uart_set_callbacks(const c5_uart_callbacks_t &cbs)
{
    s_cbs = cbs;
}

bool c5_uart_can_touch_pins(void)
{
    return !lora_is_up() && !cc1101_is_up() && !nrf24_is_up() &&
           !NRF52Hardware::is_up();
}

bool c5_uart_was_probed(void)
{
    return s_probed_once;
}

bool c5_uart_is_online(void)
{
    return s_online;
}

uint32_t c5_uart_rtt_ms(void)
{
    return s_rtt_ms;
}

uint16_t c5_uart_heap_kb(void)
{
    return static_cast<uint16_t>(s_info.heap_kb > 65535u ? 65535u : s_info.heap_kb);
}

bool c5_uart_supports_cmd(uint8_t cmd_type)
{
    if (!s_online) return false;
    return c5p_supports_posei_cmd(cmd_type, s_info.posei_caps, s_info.ext_caps);
}

bool c5_uart_probe(void)
{
    if (!c5_uart_can_touch_pins()) return false;
    if (s_online && s_port_open) {
        c5_uart_poll();
        return s_online;
    }

    SemaphoreHandle_t mtx = uart_mutex();
    if (xSemaphoreTake(mtx, pdMS_TO_TICKS(50)) != pdTRUE) return s_online;

    if (!c5_uart_can_touch_pins()) {
        xSemaphoreGive(mtx);
        return false;
    }
    if (s_online && s_port_open) {
        xSemaphoreGive(mtx);
        c5_uart_poll();
        return s_online;
    }

    s_abort_probe = false;
    s_probed_once = true;
    if (!s_port_open) {
        s_serial.setRxBufferSize(C5_UART_RX_RING_BYTES);
        s_serial.begin(C5_UART_BAUD, SERIAL_8N1, C5_UART_RX_PIN, C5_UART_TX_PIN);
        s_port_open = true;
    }
    while (s_serial.available() > 0) (void)s_serial.read();
    c5p_accum_init(&s_accum);

    bool detected = false;
    for (uint32_t attempt = 0u;
         attempt < C5_PROBE_ATTEMPTS && !detected && !s_abort_probe;
         ++attempt) {
        const uint32_t t0 = millis();
        write_ascii_cmd("C5+IDENT\n", 9u);
        s_serial.flush();

        while (!s_abort_probe &&
               (uint32_t)(millis() - t0) < C5_PROBE_TIMEOUT_MS) {
            while (s_serial.available() > 0) {
                const int b = s_serial.read();
                if (b < 0) break;
                c5p_event_t ev = {};
                if (c5p_accum_feed(&s_accum, static_cast<uint8_t>(b), &ev) &&
                    ev.is_presence_proof &&
                    (ev.kind == C5P_EVT_IDENT || ev.kind == C5P_EVT_HELLO)) {
                    const uint32_t elapsed = millis() - t0;
                    s_rtt_ms = (elapsed == 0u) ? 1u : elapsed;
                    memset(&s_info, 0, sizeof(s_info));
                    c5p_detail::init_default_scout_caps(&s_info);
                    merge_node_metadata(ev.node);
                    s_online = true;
                    s_scan_busy = false;
                    s_probe_inflight = false;
                    s_clock_inflight = false;
                    s_missed_keepalive = 0u;
                    s_last_rx_ms = millis();
                    detected = true;
                    break;
                }
            }
            if (detected || s_abort_probe) break;
            delay(1);
        }
    }

    if (!detected || s_abort_probe) {
        s_serial.end();
        s_port_open = false;
        s_online = false;
        s_scan_busy = false;
        s_probe_inflight = false;
        s_clock_inflight = false;
        if (c5_uart_can_touch_pins()) {
            park_pins_glitch_free();
        }
        xSemaphoreGive(mtx);
        return false;
    }

    sample_initial_heap_kb_locked();
    if (s_abort_probe) {
        s_serial.end();
        s_port_open = false;
        s_online = false;
        if (c5_uart_can_touch_pins()) {
            park_pins_glitch_free();
        }
        xSemaphoreGive(mtx);
        return false;
    }

    const c5p_node_info_t snap_info = s_info;
    const uint32_t snap_rtt = s_rtt_ms;
    xSemaphoreGive(mtx);

    if (s_cbs.on_node_update) {
        s_cbs.on_node_update(snap_info, snap_rtt);
    }
    return true;
}

void c5_uart_poll(void)
{
    if (!s_port_open || !s_online) return;
    if (!c5_uart_can_touch_pins()) return;

    SemaphoreHandle_t mtx = uart_mutex();
    size_t remaining_budget = C5_UART_RX_RING_BYTES;
    bool saw_presence = false;
    bool saw_done = false;
    uint32_t done_cnt = 0u;

    /* Drain in 8-AP chunks (only 352 B stack footprint) so small-stack tasks
     * never overflow and >64 AP bursts are forwarded without dropping tail 5G rows. */
    while (remaining_budget > 0u) {
        if (xSemaphoreTake(mtx, 0) != pdTRUE) return;
        if (!s_port_open || !s_online || !c5_uart_can_touch_pins()) {
            xSemaphoreGive(mtx);
            return;
        }

        c5p_ap_data_t ap_chunk[C5_POLL_AP_CHUNK];
        size_t ap_n = 0u;
        while (remaining_budget > 0u && ap_n < C5_POLL_AP_CHUNK &&
               s_serial.available() > 0) {
            remaining_budget--;
            const int b = s_serial.read();
            if (b < 0) break;
            c5p_event_t ev = {};
            if (!c5p_accum_feed(&s_accum, static_cast<uint8_t>(b), &ev)) {
                continue;
            }
            const uint32_t now = millis();
            if (ev.is_presence_proof) {
                s_last_rx_ms = now;
                saw_presence = true;
                if (ev.kind != C5P_EVT_CLOCK_ACK) {
                    record_rtt_sample(now);
                }
            }
            switch (ev.kind) {
            case C5P_EVT_IDENT:
            case C5P_EVT_HELLO:
                merge_node_metadata(ev.node);
                break;
            case C5P_EVT_AP:
                ap_chunk[ap_n++] = ev.ap;
                break;
            case C5P_EVT_DONE:
                s_scan_busy = false;
                saw_done = true;
                done_cnt = ev.done_count;
                break;
            case C5P_EVT_OK_STOP:
            case C5P_EVT_OK_QUIET:
                s_scan_busy = false;
                break;
            case C5P_EVT_ERR:
                if (strcmp(ev.err_code, "BUSY") != 0) {
                    s_scan_busy = false;
                }
                break;
            case C5P_EVT_INFO_HEAP:
                if (ev.heap_bytes > 0u) {
                    s_info.heap_kb = ev.heap_bytes / 1024u;
                }
                break;
            case C5P_EVT_CLOCK_ACK:
                if (s_clock_inflight &&
                    ev.clock.session_id == s_clock_session_id &&
                    ev.clock.token_id == s_expected_token) {
                    const uint32_t elapsed = now - s_clock_sent_ms;
                    s_rtt_ms = (elapsed == 0u) ? 1u : elapsed;
                    s_clock_inflight = false;
                }
                break;
            default:
                break;
            }
        }

        const bool more_rx = (ap_n == C5_POLL_AP_CHUNK && remaining_budget > 0u);
        xSemaphoreGive(mtx);

        for (size_t i = 0u; i < ap_n; ++i) {
            if (s_cbs.on_ap_record) s_cbs.on_ap_record(ap_chunk[i]);
        }
        if (!more_rx) break;
    }

    /* Keepalive & long-idle fast synchronous recheck. */
    if (xSemaphoreTake(mtx, 0) != pdTRUE) return;
    if (!s_port_open || !s_online || !c5_uart_can_touch_pins()) {
        xSemaphoreGive(mtx);
        return;
    }

    const uint32_t now = millis();
    if (s_scan_busy && (uint32_t)(now - s_scan_started_ms) > C5_SCAN_WATCHDOG_MS) {
        s_scan_busy = false;
    }
    if (s_clock_inflight && (uint32_t)(now - s_clock_sent_ms) > C5_KEEPALIVE_TIMEOUT_MS) {
        s_clock_inflight = false;
    }

    bool went_offline = false;
    if (!s_scan_busy && (uint32_t)(now - s_last_rx_ms) >= C5_STALE_RECHECK_IDLE_MS) {
        /* Host returned after >=20 s outside C5 polling: verify synchronously
         * in <=50 ms so a seated hat stays online and an unplugged hat drops immediately. */
        if (fast_recheck_presence_locked()) {
            saw_presence = true;
        } else {
            s_serial.end();
            s_port_open = false;
            s_online = false;
            s_scan_busy = false;
            s_probe_inflight = false;
            s_clock_inflight = false;
            if (c5_uart_can_touch_pins()) park_pins_glitch_free();
            went_offline = true;
        }
    } else if (s_probe_inflight &&
               (uint32_t)(now - s_probe_sent_ms) > C5_KEEPALIVE_TIMEOUT_MS) {
        s_probe_inflight = false;
        s_missed_keepalive++;
        if (s_missed_keepalive >= 2u) {
            s_serial.end();
            s_port_open = false;
            s_online = false;
            s_scan_busy = false;
            s_clock_inflight = false;
            if (c5_uart_can_touch_pins()) park_pins_glitch_free();
            went_offline = true;
        }
    } else if (!s_scan_busy && !s_probe_inflight &&
               (uint32_t)(now - s_last_rx_ms) >= C5_KEEPALIVE_IDLE_MS) {
        s_probe_sent_ms = now;
        s_probe_inflight = true;
        write_ascii_cmd("C5+IDENT\n", 9u);
    }

    const c5p_node_info_t snap_info = s_info;
    const uint32_t snap_rtt = s_rtt_ms;
    xSemaphoreGive(mtx);

    if (saw_done && s_cbs.on_scan_done) {
        s_cbs.on_scan_done(done_cnt);
    }
    if (went_offline) {
        if (s_cbs.on_node_offline) s_cbs.on_node_offline();
    } else if (saw_presence && s_cbs.on_node_update) {
        s_cbs.on_node_update(snap_info, snap_rtt);
    }
}

static void teardown_uart_internal(bool reset_probed_flag)
{
    /* Signal any in-progress probe to abort immediately (<2 ms) before taking s_mtx. */
    s_abort_probe = true;

    SemaphoreHandle_t mtx = uart_mutex();
    if (xSemaphoreTake(mtx, pdMS_TO_TICKS(C5_TEARDOWN_LOCK_WAIT_MS)) != pdTRUE) {
        return;
    }

    const bool was_online = s_online;
    if (s_port_open) {
        if (s_online) {
            write_ascii_cmd("C5+STOP\n", 8u);
            write_ascii_cmd("C5+QUIET\n", 9u);
            s_serial.flush();
            delay(3);
        }
        while (s_serial.available() > 0) (void)s_serial.read();
        s_serial.end();
        s_port_open = false;
        if (c5_uart_can_touch_pins()) {
            park_pins_glitch_free();
        }
    }
    s_online = false;
    s_scan_busy = false;
    s_probe_inflight = false;
    s_clock_inflight = false;
    s_missed_keepalive = 0u;
    if (reset_probed_flag) {
        s_probed_once = false;
    }
    c5p_accum_init(&s_accum);
    s_abort_probe = false;
    xSemaphoreGive(mtx);

    if (was_online && s_cbs.on_node_offline) {
        s_cbs.on_node_offline();
    }
}

void c5_uart_stop(void)
{
    teardown_uart_internal(false);
}

void c5_uart_release(void)
{
    if (!s_port_open && !s_online && !s_probed_once) return;
    teardown_uart_internal(true);
}

bool c5_uart_send_ping(void)
{
    if (!s_online || !s_port_open || !c5_uart_can_touch_pins()) return false;
    SemaphoreHandle_t mtx = uart_mutex();
    if (xSemaphoreTake(mtx, pdMS_TO_TICKS(20)) != pdTRUE) return false;
    if (!s_online || !s_port_open) {
        xSemaphoreGive(mtx);
        return false;
    }
    s_probe_sent_ms = millis();
    s_probe_inflight = true;
    write_ascii_cmd("C5+HELLO\n", 9u);
    xSemaphoreGive(mtx);
    return true;
}

bool c5_uart_send_stop(void)
{
    if (!s_online || !s_port_open || !c5_uart_can_touch_pins()) return false;
    SemaphoreHandle_t mtx = uart_mutex();
    if (xSemaphoreTake(mtx, pdMS_TO_TICKS(20)) != pdTRUE) return false;
    if (!s_online || !s_port_open) {
        xSemaphoreGive(mtx);
        return false;
    }
    s_scan_busy = false;
    write_ascii_cmd("C5+STOP\n", 8u);
    xSemaphoreGive(mtx);
    return true;
}

bool c5_uart_send_scan_5g(uint16_t duration_ms)
{
    if (!s_online || !s_port_open || !c5_uart_can_touch_pins()) return false;
    SemaphoreHandle_t mtx = uart_mutex();
    if (xSemaphoreTake(mtx, pdMS_TO_TICKS(20)) != pdTRUE) return false;
    if (!s_online || !s_port_open) {
        xSemaphoreGive(mtx);
        return false;
    }
    if (duration_ms >= 600u) {
        write_ascii_cmd("C5+SCAN 5G\n", 11u);
    } else {
        write_ascii_cmd("C5+SCAN ALL\n", 12u);
    }
    s_scan_busy = true;
    s_scan_started_ms = millis();
    xSemaphoreGive(mtx);
    return true;
}

bool c5_uart_send_scan_2g(void)
{
    if (!s_online || !s_port_open || !c5_uart_can_touch_pins()) return false;
    SemaphoreHandle_t mtx = uart_mutex();
    if (xSemaphoreTake(mtx, pdMS_TO_TICKS(20)) != pdTRUE) return false;
    if (!s_online || !s_port_open) {
        xSemaphoreGive(mtx);
        return false;
    }
    write_ascii_cmd("C5+SCAN 2G\n", 11u);
    s_scan_busy = true;
    s_scan_started_ms = millis();
    xSemaphoreGive(mtx);
    return true;
}

bool c5_uart_send_timeset(uint32_t epoch_utc, int16_t tz_offset_min)
{
    (void)tz_offset_min;
    if (!s_online || !s_port_open || !c5_uart_can_touch_pins()) return false;
    if (!c5_uart_supports_cmd(C5P_CMD_TIMESET) || epoch_utc == 0u) return false;

    SemaphoreHandle_t mtx = uart_mutex();
    if (xSemaphoreTake(mtx, pdMS_TO_TICKS(20)) != pdTRUE) return false;
    /* Never emit cross-protocol #CLOCK while a C5+SCAN sweep is in flight,
     * as protocol handover would preempt the running foreground scan. */
    if (!s_online || !s_port_open || s_scan_busy) {
        xSemaphoreGive(mtx);
        return false;
    }
    if (s_clock_session_id == 0u) {
        uint64_t hi = static_cast<uint64_t>(esp_random());
        uint64_t lo = static_cast<uint64_t>(esp_random()) | 1ULL;
        s_clock_session_id = (hi << 32u) | lo;
    }
    s_clock_seq++;
    if (s_clock_seq == 0u) s_clock_seq = 1u;
    const uint64_t token = (static_cast<uint64_t>(epoch_utc) << 32u) |
                           static_cast<uint64_t>(s_clock_seq);
    char cmd[48];
    const size_t n = c5p_format_clock_cmd(s_clock_session_id, token, cmd, sizeof(cmd));
    if (n > 0u) {
        s_expected_token = token;
        s_clock_sent_ms = millis();
        s_clock_inflight = true;
        write_ascii_cmd(cmd, n);
    }
    xSemaphoreGive(mtx);
    return n > 0u;
}
