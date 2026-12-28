/*
 * c5_uart_proto.h — Pure C++17 zero-Arduino codec for Scout Cap v1.0 UART2 link.
 *
 * Implements line framing, noise immunity, and field-level validation for the
 * CC0 C5+ v1.0/v2.0 TSV protocol (shipped on esp32-c5-companion v0.4.1+) plus
 * forward-compatible capability negotiation and #CLOCK observation timing.
 *
 * Zero external dependencies beyond C/C++ standard headers so host unit tests
 * and mutation probes can compile directly with clang++ -fsanitize=address,undefined.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

/* Maximum complete line length (including trailing CR/LF). Must be >= 448 B
 * to accommodate Wave 2 IDENT capability bitmaps while hard-rejecting > 448 B
 * runaway frames before any token dispatch. */
static constexpr size_t C5P_UART_MAX_LINE_BYTES = 448u;

/* Default node label registered into POSEIDON's peer table (fits char name[12]). */
static constexpr const char C5P_SCOUT_CAP_NAME[] = "SCOUT-CAP";

/* Mirror of POSEI_CAP_* bitfield (c5_node/main/proto.h) for host-testable use. */
enum : uint8_t {
    C5P_POSEI_CAP_WIFI24 = 0x01u,
    C5P_POSEI_CAP_WIFI5  = 0x02u,
    C5P_POSEI_CAP_BLE    = 0x04u,
    C5P_POSEI_CAP_154    = 0x08u,
    C5P_POSEI_CAP_SUBGHZ = 0x10u,
    C5P_POSEI_CAP_NFC    = 0x20u,
    C5P_POSEI_CAP_TXARM  = 0x40u,
    C5P_POSEI_CAP_ETH    = 0x80u,
};

/* Extended Wave 2 companion capabilities beyond the 8-bit POSEI_CAP_* mask. */
enum : uint16_t {
    C5P_EXT_CAP_NONE     = 0x0000u,
    C5P_EXT_CAP_SCAN_2G  = 0x0001u,
    C5P_EXT_CAP_SCAN_5G  = 0x0002u,
    C5P_EXT_CAP_SNIFF    = 0x0004u,  /* EAPOL / PMKID / STA / Probe / Deauth detect */
    C5P_EXT_CAP_SPECTRUM = 0x0008u,  /* 5 GHz channel peak-RSSI histogram */
    C5P_EXT_CAP_TX_5G    = 0x0010u,  /* Non-DFS TX-armed operations */
    C5P_EXT_CAP_154      = 0x0020u,  /* IEEE 802.15.4 Zigbee sniffer */
    C5P_EXT_CAP_CLOCK    = 0x0040u,  /* #CLOCK / TIME synchronisation */
    C5P_EXT_CAP_BAUD_HS  = 0x0080u,  /* >= 230400 2PC baud switch */
};

/* Mirror of POSEIDON C5_TYPE_CMD_* numeric IDs for pure capability gating. */
enum : uint8_t {
    C5P_CMD_HELLO         = 1u,
    C5P_CMD_PING          = 10u,
    C5P_CMD_SCAN_5G       = 11u,
    C5P_CMD_SCAN_ZB       = 12u,
    C5P_CMD_SCAN_2G       = 13u,
    C5P_CMD_DEAUTH        = 14u,
    C5P_CMD_STOP          = 15u,
    C5P_CMD_PMKID         = 16u,
    C5P_CMD_HS            = 17u,
    C5P_CMD_CLIENTS_HUNT  = 18u,
    C5P_CMD_CLIENTS_AP    = 19u,
    C5P_CMD_BEACON_SPAM   = 20u,
    C5P_CMD_PROBE_SNIFF   = 21u,
    C5P_CMD_DEAUTH_DETECT = 22u,
    C5P_CMD_KARMA         = 23u,
    C5P_CMD_APCLONE       = 24u,
    C5P_CMD_SPECTRUM      = 25u,
    C5P_CMD_CIW           = 26u,
    C5P_CMD_TIMESET       = 27u,
};

/* ESP-IDF wifi_auth_mode_t numeric mapping used by POSEIDON UI & WiGLE CSV. */
enum : uint8_t {
    C5P_AUTH_OPEN          = 0u,
    C5P_AUTH_WEP           = 1u,
    C5P_AUTH_WPA_PSK       = 2u,
    C5P_AUTH_WPA2_PSK      = 3u,
    C5P_AUTH_WPA_WPA2_PSK  = 4u,
    C5P_AUTH_WPA2_ENT      = 5u,
    C5P_AUTH_WPA3_PSK      = 6u,
    C5P_AUTH_WPA2_WPA3_PSK = 7u,
    C5P_AUTH_WAPI_PSK      = 8u,
    C5P_AUTH_OWE           = 9u,
    C5P_AUTH_WPA3_ENT_192  = 10u,
    C5P_AUTH_WPA3_EXT_PSK  = 11u,
    C5P_AUTH_UNKNOWN       = 0xFFu,
};

enum c5p_parse_rc_t : uint8_t {
    C5P_PARSE_OK = 0,
    C5P_PARSE_EMPTY,
    C5P_PARSE_OVERFLOW,
    C5P_PARSE_CTRL_NUL,
    C5P_PARSE_NMEA,
    C5P_PARSE_UNRECOGNIZED,
    C5P_PARSE_MALFORMED,
};

enum c5p_event_kind_t : uint8_t {
    C5P_EVT_NONE = 0,
    C5P_EVT_HELLO,
    C5P_EVT_IDENT,
    C5P_EVT_AP,
    C5P_EVT_DONE,
    C5P_EVT_OK_STOP,
    C5P_EVT_OK_QUIET,
    C5P_EVT_OK_JSON,
    C5P_EVT_ERR,
    C5P_EVT_CLOCK_ACK,
    C5P_EVT_INFO_HEAP,
    C5P_EVT_INFO_DONE,
};

struct c5p_node_info_t {
    char     brand[16];
    char     device[20];
    char     rev[12];
    char     fw[16];
    char     gnss[12];
    uint32_t heap_kb;
    uint8_t  proto_ver;
    uint8_t  has_2g;
    uint8_t  has_5g;
    uint8_t  has_154;
    uint8_t  posei_caps;
    uint16_t ext_caps;
};

struct c5p_ap_data_t {
    uint8_t bssid[6];
    uint8_t channel;
    int8_t  rssi;
    uint8_t auth;
    uint8_t is_5g;
    char    ssid[33];
};

struct c5p_clock_ack_t {
    uint64_t session_id;
    uint64_t token_id;
    uint32_t boot_id;
    uint32_t uptime_ms;
};

struct c5p_event_t {
    c5p_parse_rc_t   rc;
    c5p_event_kind_t kind;
    bool             is_presence_proof;
    uint32_t         done_count;
    uint32_t         heap_bytes;
    char             err_code[20];
    c5p_node_info_t  node;
    c5p_ap_data_t    ap;
    c5p_clock_ack_t  clock;
};

struct c5p_line_accum_t {
    char   buf[C5P_UART_MAX_LINE_BYTES + 1u];
    size_t raw_count;
    size_t clean_len;
    bool   tainted;
    bool   overflow;
    bool   saw_cr;
};

namespace c5p_detail {

static constexpr uint8_t kValid5gChannels[] = {
    36,  40,  44,  48,
    52,  56,  60,  64,
    100, 104, 108, 112, 116, 120, 124, 128,
    132, 136, 140, 144,
    149, 153, 157, 161, 165,
    169, 173, 177,
};

inline bool slice_eq(const char *s, size_t len, const char *lit)
{
    const size_t lit_len = strlen(lit);
    return (len == lit_len) && (len == 0u || memcmp(s, lit, lit_len) == 0);
}

inline bool slice_starts_with(const char *s, size_t len, const char *prefix)
{
    const size_t plen = strlen(prefix);
    return (len >= plen) && (memcmp(s, prefix, plen) == 0);
}

inline void copy_slice_trunc(char *dst, size_t dst_cap, const char *src, size_t src_len)
{
    if (!dst || dst_cap == 0u) return;
    const size_t n = (src && src_len < (dst_cap - 1u)) ? src_len : (src ? (dst_cap - 1u) : 0u);
    if (n > 0u) memcpy(dst, src, n);
    dst[n] = '\0';
}

inline int hex_nibble_any(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

inline int hex_nibble_lower(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    return -1;
}

inline int hex_nibble_upper(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

inline bool parse_u32_dec(const char *s, size_t len, uint32_t max_val, uint32_t *out)
{
    if (!s || len == 0u || len > 10u || !out) return false;
    uint64_t acc = 0u;
    for (size_t i = 0u; i < len; ++i) {
        if (s[i] < '0' || s[i] > '9') return false;
        acc = acc * 10u + static_cast<uint64_t>(s[i] - '0');
        if (acc > static_cast<uint64_t>(max_val)) return false;
    }
    *out = static_cast<uint32_t>(acc);
    return true;
}

inline bool parse_rssi_dbm(const char *s, size_t len, int8_t *out_rssi)
{
    if (!s || len == 0u || len > 4u || !out_rssi) return false;
    bool neg = false;
    size_t pos = 0u;
    if (s[0] == '-') {
        neg = true;
        pos = 1u;
    }
    if (pos >= len) return false;
    uint32_t mag = 0u;
    if (!parse_u32_dec(s + pos, len - pos, 127u, &mag)) return false;
    if (!neg && mag > 0u) return false; /* Wi-Fi RSSI in dBm must be <= 0 */
    if (neg && mag == 0u) return false; /* Reject malformed "-0" */
    const int val = neg ? -static_cast<int>(mag) : 0;
    *out_rssi = static_cast<int8_t>(val);
    return true;
}

inline bool parse_mac_colon(const char *s, size_t len, uint8_t out[6])
{
    if (!s || len != 17u || !out) return false;
    uint8_t tmp[6] = {};
    uint8_t or_all = 0u;
    uint8_t and_all = 0xFFu;
    for (size_t i = 0u; i < 6u; ++i) {
        const size_t base = i * 3u;
        if (i < 5u && s[base + 2u] != ':') return false;
        const int hi = hex_nibble_any(s[base]);
        const int lo = hex_nibble_any(s[base + 1u]);
        if (hi < 0 || lo < 0) return false;
        tmp[i] = static_cast<uint8_t>((hi << 4) | lo);
        or_all |= tmp[i];
        and_all &= tmp[i];
    }
    /* Reject all-zero 00:..:00, broadcast FF:..:FF, and multicast (I/G bit0=1) BSSIDs. */
    if (or_all == 0x00u || and_all == 0xFFu || (tmp[0] & 0x01u) != 0u) return false;
    memcpy(out, tmp, 6u);
    return true;
}

inline bool validate_wifi_channel(uint32_t ch, uint8_t *out_is_5g)
{
    if (!out_is_5g) return false;
    if (ch >= 1u && ch <= 14u) {
        *out_is_5g = 0u;
        return true;
    }
    for (size_t i = 0u; i < sizeof(kValid5gChannels); ++i) {
        if (ch == kValid5gChannels[i]) {
            *out_is_5g = 1u;
            return true;
        }
    }
    return false;
}

inline bool parse_auth_token(const char *s, size_t len, uint8_t *out_auth)
{
    if (!s || len == 0u || !out_auth) return false;
    if (slice_eq(s, len, "OPEN")) {
        *out_auth = C5P_AUTH_OPEN;
        return true;
    }
    if (slice_eq(s, len, "WEP")) {
        *out_auth = C5P_AUTH_WEP;
        return true;
    }
    if (slice_eq(s, len, "WPA") || slice_eq(s, len, "WPA_PSK")) {
        *out_auth = C5P_AUTH_WPA_PSK;
        return true;
    }
    if (slice_eq(s, len, "WPA2") || slice_eq(s, len, "WPA2_PSK")) {
        *out_auth = C5P_AUTH_WPA2_PSK;
        return true;
    }
    if (slice_eq(s, len, "WPA_WPA2") || slice_eq(s, len, "WPA/WPA2") ||
        slice_eq(s, len, "WPA_WPA2_PSK")) {
        *out_auth = C5P_AUTH_WPA_WPA2_PSK;
        return true;
    }
    if (slice_eq(s, len, "WPA2_ENT") || slice_eq(s, len, "WPA2-ENT") ||
        slice_eq(s, len, "WPA2_ENTERPRISE")) {
        *out_auth = C5P_AUTH_WPA2_ENT;
        return true;
    }
    if (slice_eq(s, len, "WPA3") || slice_eq(s, len, "WPA3_PSK")) {
        *out_auth = C5P_AUTH_WPA3_PSK;
        return true;
    }
    if (slice_eq(s, len, "WPA2_WPA3") || slice_eq(s, len, "WPA2/WPA3") ||
        slice_eq(s, len, "WPA2_WPA3_PSK")) {
        *out_auth = C5P_AUTH_WPA2_WPA3_PSK;
        return true;
    }
    if (slice_eq(s, len, "WAPI") || slice_eq(s, len, "WAPI_PSK")) {
        *out_auth = C5P_AUTH_WAPI_PSK;
        return true;
    }
    if (slice_eq(s, len, "OWE")) {
        *out_auth = C5P_AUTH_OWE;
        return true;
    }
    if (slice_eq(s, len, "WPA3_ENT") || slice_eq(s, len, "WPA3-ENT") ||
        slice_eq(s, len, "WPA3_ENT_192")) {
        *out_auth = C5P_AUTH_WPA3_ENT_192;
        return true;
    }
    if (slice_eq(s, len, "UNKNOWN")) {
        *out_auth = C5P_AUTH_UNKNOWN;
        return true;
    }
    return false;
}

struct col_slice_t {
    const char *ptr;
    size_t      len;
};

/* Split line by delimiter keeping empty trailing columns (e.g. hidden SSID).
 * Returns column count, or 0 if columns exceed max_cols. */
inline size_t split_delim_strict(const char *s, size_t len, char delim,
                                 col_slice_t *cols, size_t max_cols)
{
    if (!s || !cols || max_cols == 0u) return 0u;
    size_t n = 0u;
    size_t start = 0u;
    for (size_t i = 0u; i <= len; ++i) {
        if (i == len || s[i] == delim) {
            if (n >= max_cols) return 0u;
            cols[n].ptr = s + start;
            cols[n].len = i - start;
            n++;
            start = i + 1u;
        }
    }
    return n;
}

inline void apply_cap_token(const char *tok, size_t len, c5p_node_info_t *node)
{
    if (!tok || len == 0u || !node) return;
    if (slice_eq(tok, len, "2G") || slice_eq(tok, len, "SCAN_2G") ||
        slice_eq(tok, len, "wifi2g")) {
        node->has_2g = 1u;
        node->posei_caps |= C5P_POSEI_CAP_WIFI24;
        node->ext_caps |= C5P_EXT_CAP_SCAN_2G;
    } else if (slice_eq(tok, len, "5G") || slice_eq(tok, len, "SCAN_5G") ||
               slice_eq(tok, len, "wifi5g")) {
        node->has_2g = 1u;
        node->has_5g = 1u;
        node->posei_caps |= (C5P_POSEI_CAP_WIFI24 | C5P_POSEI_CAP_WIFI5);
        node->ext_caps |= (C5P_EXT_CAP_SCAN_2G | C5P_EXT_CAP_SCAN_5G);
    } else if (slice_eq(tok, len, "154") || slice_eq(tok, len, "ZB") ||
               slice_eq(tok, len, "ieee802154")) {
        node->has_154 = 1u;
        node->posei_caps |= C5P_POSEI_CAP_154;
        node->ext_caps |= C5P_EXT_CAP_154;
    } else if (slice_eq(tok, len, "ble") || slice_eq(tok, len, "BLE")) {
        node->posei_caps |= C5P_POSEI_CAP_BLE;
    } else if (slice_eq(tok, len, "tx") || slice_eq(tok, len, "TX_NON_DFS")) {
        node->posei_caps |= C5P_POSEI_CAP_TXARM;
        node->ext_caps |= C5P_EXT_CAP_TX_5G;
    } else if (slice_eq(tok, len, "sniff") || slice_eq(tok, len, "SNIFF_EAPOL")) {
        node->ext_caps |= C5P_EXT_CAP_SNIFF;
    } else if (slice_eq(tok, len, "SPEC_HIST") || slice_eq(tok, len, "spectrum")) {
        node->ext_caps |= C5P_EXT_CAP_SPECTRUM;
    } else if (slice_eq(tok, len, "baud230400") || slice_eq(tok, len, "baud460800") ||
               slice_eq(tok, len, "BIN_COBS")) {
        node->ext_caps |= C5P_EXT_CAP_BAUD_HS;
    }
}

inline void clear_radio_caps(c5p_node_info_t *node)
{
    node->has_2g     = 0u;
    node->has_5g     = 0u;
    node->has_154    = 0u;
    node->posei_caps = 0u;
    node->ext_caps  &= C5P_EXT_CAP_CLOCK;
}

inline void parse_csv_caps(const char *val, size_t len, c5p_node_info_t *node)
{
    size_t start = 0u;
    for (size_t i = 0u; i <= len; ++i) {
        if (i == len || val[i] == ',') {
            if (i > start) apply_cap_token(val + start, i - start, node);
            start = i + 1u;
        }
    }
}

inline void apply_kv_pair(const char *kv, size_t len, c5p_node_info_t *node,
                          bool *got_brand, bool *got_device)
{
    const void *eq_vp = memchr(kv, '=', len);
    if (!eq_vp) return;
    const char *eq = static_cast<const char *>(eq_vp);
    const size_t klen = static_cast<size_t>(eq - kv);
    const char *val = eq + 1u;
    const size_t vlen = len - klen - 1u;
    if (klen == 0u || vlen == 0u) return;

    if (slice_eq(kv, klen, "brand")) {
        copy_slice_trunc(node->brand, sizeof(node->brand), val, vlen);
        if (got_brand) *got_brand = true;
    } else if (slice_eq(kv, klen, "device")) {
        copy_slice_trunc(node->device, sizeof(node->device), val, vlen);
        if (got_device) *got_device = true;
    } else if (slice_eq(kv, klen, "rev") || slice_eq(kv, klen, "hwRev")) {
        copy_slice_trunc(node->rev, sizeof(node->rev), val, vlen);
    } else if (slice_eq(kv, klen, "fw")) {
        copy_slice_trunc(node->fw, sizeof(node->fw), val, vlen);
    } else if (slice_eq(kv, klen, "gnss")) {
        copy_slice_trunc(node->gnss, sizeof(node->gnss), val, vlen);
    } else if (slice_eq(kv, klen, "proto")) {
        uint32_t pv = 0u;
        if (parse_u32_dec(val, vlen, 255u, &pv)) node->proto_ver = static_cast<uint8_t>(pv);
    } else if (slice_eq(kv, klen, "heap_kb")) {
        uint32_t hk = 0u;
        if (parse_u32_dec(val, vlen, 65535u, &hk)) node->heap_kb = hk;
    } else if (slice_eq(kv, klen, "caps") || slice_eq(kv, klen, "bands")) {
        clear_radio_caps(node);
        parse_csv_caps(val, vlen, node);
    }
}

inline void init_default_scout_caps(c5p_node_info_t *node)
{
    node->proto_ver  = 1u;
    node->has_2g     = 1u;
    node->has_5g     = 1u;
    node->has_154    = 0u;
    node->posei_caps = C5P_POSEI_CAP_WIFI24 | C5P_POSEI_CAP_WIFI5;
    node->ext_caps   = C5P_EXT_CAP_SCAN_2G | C5P_EXT_CAP_SCAN_5G;
}

inline void maybe_enable_scout_clock_cap(c5p_node_info_t *node)
{
    if (strcmp(node->brand, "PINGEQUA") == 0 && strcmp(node->device, "scout-cap") == 0) {
        node->ext_caps |= C5P_EXT_CAP_CLOCK;
    }
}

inline bool parse_hex64_lower_nonzero(const char *s, size_t len, uint64_t *out)
{
    if (!s || len != 16u || !out) return false;
    uint64_t v = 0u;
    for (size_t i = 0u; i < 16u; ++i) {
        const int nib = hex_nibble_lower(s[i]);
        if (nib < 0) return false;
        v = (v << 4u) | static_cast<uint64_t>(nib);
    }
    if (v == 0u) return false;
    *out = v;
    return true;
}

inline bool parse_hex32_lower(const char *s, size_t len, bool require_nonzero, uint32_t *out)
{
    if (!s || len != 8u || !out) return false;
    uint32_t v = 0u;
    for (size_t i = 0u; i < 8u; ++i) {
        const int nib = hex_nibble_lower(s[i]);
        if (nib < 0) return false;
        v = (v << 4u) | static_cast<uint32_t>(nib);
    }
    if (require_nonzero && v == 0u) return false;
    *out = v;
    return true;
}

inline bool parse_clock_t_line(const char *line, size_t len, c5p_clock_ack_t *out)
{
    /* Exact wire format (QM_OBSERVATION_CLOCK.md):
     * @T,1,<session16>,<token16>,<boot8>,<uptime8>*HH  (59 chars excl LF) */
    if (!line || len != 59u || !out) return false;
    if (!slice_starts_with(line, len, "@T,1,")) return false;
    if (line[56] != '*') return false;

    const int c_hi = hex_nibble_any(line[57]);
    const int c_lo = hex_nibble_any(line[58]);
    if (c_hi < 0 || c_lo < 0) return false;
    const uint8_t expected_xor = static_cast<uint8_t>((c_hi << 4) | c_lo);

    uint8_t actual_xor = 0u;
    for (size_t i = 1u; i < 56u; ++i) {
        actual_xor ^= static_cast<uint8_t>(line[i]);
    }
    if (actual_xor != expected_xor) return false;

    if (line[21] != ',' || line[38] != ',' || line[47] != ',') return false;

    c5p_clock_ack_t tmp = {};
    if (!parse_hex64_lower_nonzero(line + 5u, 16u, &tmp.session_id)) return false;
    if (!parse_hex64_lower_nonzero(line + 22u, 16u, &tmp.token_id)) return false;
    if (!parse_hex32_lower(line + 39u, 8u, true, &tmp.boot_id)) return false;
    if (!parse_hex32_lower(line + 48u, 8u, false, &tmp.uptime_ms)) return false;
    *out = tmp;
    return true;
}

}  // namespace c5p_detail

/* Query whether a POSEIDON C5_TYPE_CMD_* command is supported by the companion's
 * negotiated capabilities. Unsupported active/15.4 commands return false in
 * Wave 1 (v0.4.1) so c5_cmd_* callers receive an honest 0 instead of fake green. */
inline bool c5p_supports_posei_cmd(uint8_t cmd_type, uint8_t posei_caps, uint16_t ext_caps)
{
    switch (cmd_type) {
    case C5P_CMD_HELLO:
    case C5P_CMD_PING:
    case C5P_CMD_STOP:
        return true;
    case C5P_CMD_SCAN_5G:
        return (posei_caps & C5P_POSEI_CAP_WIFI5) != 0u;
    case C5P_CMD_SCAN_2G:
        return (posei_caps & C5P_POSEI_CAP_WIFI24) != 0u;
    case C5P_CMD_TIMESET:
        return (ext_caps & C5P_EXT_CAP_CLOCK) != 0u;
    case C5P_CMD_SCAN_ZB:
        return (posei_caps & C5P_POSEI_CAP_154) != 0u || (ext_caps & C5P_EXT_CAP_154) != 0u;
    case C5P_CMD_PMKID:
    case C5P_CMD_HS:
    case C5P_CMD_CLIENTS_HUNT:
    case C5P_CMD_CLIENTS_AP:
    case C5P_CMD_PROBE_SNIFF:
    case C5P_CMD_DEAUTH_DETECT:
        return (ext_caps & C5P_EXT_CAP_SNIFF) != 0u;
    case C5P_CMD_SPECTRUM:
        return (ext_caps & C5P_EXT_CAP_SPECTRUM) != 0u;
    case C5P_CMD_DEAUTH:
    case C5P_CMD_BEACON_SPAM:
    case C5P_CMD_KARMA:
    case C5P_CMD_APCLONE:
    case C5P_CMD_CIW:
        return (posei_caps & C5P_POSEI_CAP_TXARM) != 0u &&
               (ext_caps & C5P_EXT_CAP_TX_5G) != 0u;
    default:
        return false;
    }
}

/* Format a #CLOCK observation-timing probe (QM_OBSERVATION_CLOCK.md).
 * Both session_id and token_id MUST be non-zero 64-bit values.
 * Returns number of bytes written (excluding NUL), or 0 on invalid arguments. */
inline size_t c5p_format_clock_cmd(uint64_t session_id, uint64_t token_id,
                                   char *out, size_t out_cap)
{
    static constexpr const char kHex[] = "0123456789abcdef";
    /* "#CLOCK," (7) + 16 + "," (1) + 16 + "\n" (1) = 41 chars + NUL = 42 B */
    if (!out || out_cap < 42u || session_id == 0u || token_id == 0u) return 0u;
    memcpy(out, "#CLOCK,", 7u);
    for (int i = 15; i >= 0; --i) {
        out[7 + (15 - i)] = kHex[(session_id >> (i * 4)) & 0xFu];
    }
    out[23] = ',';
    for (int i = 15; i >= 0; --i) {
        out[24 + (15 - i)] = kHex[(token_id >> (i * 4)) & 0xFu];
    }
    out[40] = '\n';
    out[41] = '\0';
    return 41u;
}

/* Parse a single line (with or without a single trailing \r\n / \n).
 * Enforces <= 448 B bound, printable-ASCII/tab gate, NUL rejection, and
 * strict $G* NMEA rejection. */
inline c5p_parse_rc_t c5p_parse_line(const char *raw_line, size_t raw_len,
                                     c5p_event_t *out)
{
    c5p_event_t ev = {};
    ev.rc = C5P_PARSE_EMPTY;
    ev.kind = C5P_EVT_NONE;
    if (!out) return C5P_PARSE_MALFORMED;
    *out = ev;

    if (!raw_line || raw_len == 0u) {
        out->rc = C5P_PARSE_EMPTY;
        return out->rc;
    }
    if (raw_len > C5P_UART_MAX_LINE_BYTES) {
        out->rc = C5P_PARSE_OVERFLOW;
        return out->rc;
    }

    /* Inspect every byte in raw_line for embedded NULs, internal CR/LF, or
     * non-printable bytes before trimming trailing CR/LF. */
    size_t len = raw_len;
    if (len > 0u && raw_line[len - 1u] == '\n') len--;
    if (len > 0u && raw_line[len - 1u] == '\r') len--;

    for (size_t i = 0u; i < len; ++i) {
        const uint8_t b = static_cast<uint8_t>(raw_line[i]);
        if (b == 0x00u || (b != '\t' && (b < 0x20u || b > 0x7Eu))) {
            out->rc = C5P_PARSE_CTRL_NUL;
            return out->rc;
        }
    }
    /* Also verify trimmed trailing bytes were strictly \r or \n, never NUL. */
    for (size_t i = len; i < raw_len; ++i) {
        const char c = raw_line[i];
        if (c != '\r' && c != '\n') {
            out->rc = C5P_PARSE_CTRL_NUL;
            return out->rc;
        }
    }

    if (len == 0u) {
        out->rc = C5P_PARSE_EMPTY;
        return out->rc;
    }

    /* Hard NMEA fence ($GPGGA, $GNRMC, $GLGSV, $GAGSA, $GBGSV, etc.). */
    if (raw_line[0] == '$') {
        out->rc = C5P_PARSE_NMEA;
        return out->rc;
    }

    using namespace c5p_detail;

    /* 1. C5+ v1.0 AP record: @AP\t<BSSID>\t<CH>\t<RSSI>\t<ENC>\t<SSID> */
    if (slice_starts_with(raw_line, len, "@AP\t")) {
        col_slice_t cols[6];
        if (split_delim_strict(raw_line, len, '\t', cols, 6u) != 6u) {
            out->rc = C5P_PARSE_MALFORMED;
            return out->rc;
        }
        uint32_t ch = 0u;
        uint8_t is_5g = 0u;
        int8_t rssi = 0;
        uint8_t auth = 0u;
        uint8_t bssid[6];
        if (!parse_mac_colon(cols[1].ptr, cols[1].len, bssid) ||
            !parse_u32_dec(cols[2].ptr, cols[2].len, 255u, &ch) ||
            !validate_wifi_channel(ch, &is_5g) ||
            !parse_rssi_dbm(cols[3].ptr, cols[3].len, &rssi) ||
            !parse_auth_token(cols[4].ptr, cols[4].len, &auth) ||
            cols[5].len > 32u) {
            out->rc = C5P_PARSE_MALFORMED;
            return out->rc;
        }
        out->rc = C5P_PARSE_OK;
        out->kind = C5P_EVT_AP;
        out->is_presence_proof = true;
        memcpy(out->ap.bssid, bssid, 6u);
        out->ap.channel = static_cast<uint8_t>(ch);
        out->ap.rssi = rssi;
        out->ap.auth = auth;
        out->ap.is_5g = is_5g;
        copy_slice_trunc(out->ap.ssid, sizeof(out->ap.ssid), cols[5].ptr, cols[5].len);
        return out->rc;
    }

    /* 1b. Extended 7-column C5+AP record: C5+AP\t<ssid>\t<bssid>\t<ch>\t<rssi>\t<auth>\t<band> */
    if (slice_starts_with(raw_line, len, "C5+AP\t")) {
        col_slice_t cols[7];
        if (split_delim_strict(raw_line, len, '\t', cols, 7u) != 7u) {
            out->rc = C5P_PARSE_MALFORMED;
            return out->rc;
        }
        uint32_t ch = 0u;
        uint8_t is_5g = 0u;
        int8_t rssi = 0;
        uint8_t auth = 0u;
        uint8_t bssid[6];
        const bool band_2g = slice_eq(cols[6].ptr, cols[6].len, "2G");
        const bool band_5g = slice_eq(cols[6].ptr, cols[6].len, "5G");
        if ((!band_2g && !band_5g) ||
            cols[1].len > 32u ||
            !parse_mac_colon(cols[2].ptr, cols[2].len, bssid) ||
            !parse_u32_dec(cols[3].ptr, cols[3].len, 255u, &ch) ||
            !validate_wifi_channel(ch, &is_5g) ||
            (band_5g != (is_5g == 1u)) ||
            !parse_rssi_dbm(cols[4].ptr, cols[4].len, &rssi) ||
            !parse_auth_token(cols[5].ptr, cols[5].len, &auth)) {
            out->rc = C5P_PARSE_MALFORMED;
            return out->rc;
        }
        out->rc = C5P_PARSE_OK;
        out->kind = C5P_EVT_AP;
        out->is_presence_proof = true;
        memcpy(out->ap.bssid, bssid, 6u);
        out->ap.channel = static_cast<uint8_t>(ch);
        out->ap.rssi = rssi;
        out->ap.auth = auth;
        out->ap.is_5g = is_5g;
        copy_slice_trunc(out->ap.ssid, sizeof(out->ap.ssid), cols[1].ptr, cols[1].len);
        return out->rc;
    }

    /* 2. Scan completion: @DONE\t<count> or C5+DONE\tSCAN / C5+DONE\t<count> */
    if (slice_starts_with(raw_line, len, "@DONE\t")) {
        col_slice_t cols[2];
        uint32_t cnt = 0u;
        if (split_delim_strict(raw_line, len, '\t', cols, 2u) != 2u ||
            !parse_u32_dec(cols[1].ptr, cols[1].len, 65535u, &cnt)) {
            out->rc = C5P_PARSE_MALFORMED;
            return out->rc;
        }
        out->rc = C5P_PARSE_OK;
        out->kind = C5P_EVT_DONE;
        out->is_presence_proof = true;
        out->done_count = cnt;
        return out->rc;
    }
    if (slice_starts_with(raw_line, len, "C5+DONE\t")) {
        col_slice_t cols[2];
        uint32_t cnt = 0u;
        if (split_delim_strict(raw_line, len, '\t', cols, 2u) != 2u) {
            out->rc = C5P_PARSE_MALFORMED;
            return out->rc;
        }
        if (!slice_eq(cols[1].ptr, cols[1].len, "SCAN") &&
            !parse_u32_dec(cols[1].ptr, cols[1].len, 65535u, &cnt)) {
            out->rc = C5P_PARSE_MALFORMED;
            return out->rc;
        }
        out->rc = C5P_PARSE_OK;
        out->kind = C5P_EVT_DONE;
        out->is_presence_proof = true;
        out->done_count = cnt;
        return out->rc;
    }

    /* 3. @OK\t... responses (C5P HELLO, IDENT, STOP, QUIET, JSON) */
    if (slice_starts_with(raw_line, len, "@OK\t") ||
        slice_starts_with(raw_line, len, "C5+OK\t")) {
        col_slice_t cols[8];
        /* Probe up to 8 TSV columns manually without rejecting <8 */
        size_t ncols = 0u;
        size_t start = 0u;
        for (size_t i = 0u; i <= len; ++i) {
            if (i == len || raw_line[i] == '\t') {
                if (ncols >= 8u) {
                    out->rc = C5P_PARSE_MALFORMED;
                    return out->rc;
                }
                cols[ncols].ptr = raw_line + start;
                cols[ncols].len = i - start;
                ncols++;
                start = i + 1u;
            }
        }
        if (ncols < 2u) {
            out->rc = C5P_PARSE_MALFORMED;
            return out->rc;
        }

        /* 3a. @OK\tC5P\t1.0\tESP32-C5\t2G,5G */
        if (slice_eq(cols[1].ptr, cols[1].len, "C5P")) {
            if (ncols != 5u || cols[2].len == 0u || cols[3].len == 0u || cols[4].len == 0u) {
                out->rc = C5P_PARSE_MALFORMED;
                return out->rc;
            }
            if (!slice_starts_with(cols[3].ptr, cols[3].len, "ESP32-C5") &&
                !slice_eq(cols[3].ptr, cols[3].len, "C5")) {
                out->rc = C5P_PARSE_MALFORMED;
                return out->rc;
            }
            out->rc = C5P_PARSE_OK;
            out->kind = C5P_EVT_HELLO;
            out->is_presence_proof = true;
            out->node.proto_ver = 1u;
            parse_csv_caps(cols[4].ptr, cols[4].len, &out->node);
            if (out->node.has_5g == 0u && out->node.has_2g == 0u) {
                out->rc = C5P_PARSE_MALFORMED;
                out->kind = C5P_EVT_NONE;
                out->is_presence_proof = false;
            }
            return out->rc;
        }

        /* 3b. Extended C5+OK\tHELLO\t... */
        if (slice_eq(cols[1].ptr, cols[1].len, "HELLO")) {
            if (ncols < 3u) {
                out->rc = C5P_PARSE_MALFORMED;
                return out->rc;
            }
            out->node.proto_ver = 1u;
            for (size_t c = 2u; c < ncols; ++c) {
                if (memchr(cols[c].ptr, '=', cols[c].len)) {
                    apply_kv_pair(cols[c].ptr, cols[c].len, &out->node, nullptr, nullptr);
                } else {
                    parse_csv_caps(cols[c].ptr, cols[c].len, &out->node);
                }
            }
            if (out->node.has_5g == 0u && out->node.has_2g == 0u) {
                out->rc = C5P_PARSE_MALFORMED;
                return out->rc;
            }
            maybe_enable_scout_clock_cap(&out->node);
            out->rc = C5P_PARSE_OK;
            out->kind = C5P_EVT_HELLO;
            out->is_presence_proof = true;
            return out->rc;
        }

        /* 3c. @OK\tIDENT\tbrand=...,device=...,rev=...,gnss=... */
        if (slice_eq(cols[1].ptr, cols[1].len, "IDENT")) {
            if (ncols < 3u || cols[2].len == 0u) {
                out->rc = C5P_PARSE_MALFORMED;
                return out->rc;
            }
            init_default_scout_caps(&out->node);
            bool got_brand = false;
            bool got_device = false;
            for (size_t c = 2u; c < ncols; ++c) {
                size_t kv_start = 0u;
                for (size_t i = 0u; i <= cols[c].len; ++i) {
                    if (i == cols[c].len || cols[c].ptr[i] == ',') {
                        if (i > kv_start) {
                            apply_kv_pair(cols[c].ptr + kv_start, i - kv_start,
                                          &out->node, &got_brand, &got_device);
                        }
                        kv_start = i + 1u;
                    }
                }
            }
            if (!got_brand || !got_device) {
                out->rc = C5P_PARSE_MALFORMED;
                return out->rc;
            }
            maybe_enable_scout_clock_cap(&out->node);
            out->rc = C5P_PARSE_OK;
            out->kind = C5P_EVT_IDENT;
            out->is_presence_proof = true;
            return out->rc;
        }

        /* 3d. Control acknowledgements */
        if (ncols == 2u && slice_eq(cols[1].ptr, cols[1].len, "STOP")) {
            out->rc = C5P_PARSE_OK;
            out->kind = C5P_EVT_OK_STOP;
            out->is_presence_proof = true;
            return out->rc;
        }
        if (ncols == 2u && slice_eq(cols[1].ptr, cols[1].len, "QUIET")) {
            out->rc = C5P_PARSE_OK;
            out->kind = C5P_EVT_OK_QUIET;
            out->is_presence_proof = true;
            return out->rc;
        }
        if (ncols == 3u && slice_eq(cols[1].ptr, cols[1].len, "JSON") &&
            (slice_eq(cols[2].ptr, cols[2].len, "0") ||
             slice_eq(cols[2].ptr, cols[2].len, "1"))) {
            out->rc = C5P_PARSE_OK;
            out->kind = C5P_EVT_OK_JSON;
            out->is_presence_proof = true;
            return out->rc;
        }

        out->rc = C5P_PARSE_MALFORMED;
        return out->rc;
    }

    /* 4. C5+ v2.0 handshake: C5+HELLO_ACK\tv=2.0\tfw=...\tcaps=... */
    if (slice_starts_with(raw_line, len, "C5+HELLO_ACK\t")) {
        init_default_scout_caps(&out->node);
        out->node.proto_ver = 2u;
        bool saw_ver = false;
        size_t start = 13u;
        for (size_t i = 13u; i <= len; ++i) {
            if (i == len || raw_line[i] == '\t') {
                const size_t tlen = i - start;
                if (tlen == 0u) {
                    out->rc = C5P_PARSE_MALFORMED;
                    return out->rc;
                }
                if (slice_eq(raw_line + start, tlen, "v=2.0")) {
                    saw_ver = true;
                } else {
                    apply_kv_pair(raw_line + start, tlen, &out->node, nullptr, nullptr);
                }
                start = i + 1u;
            }
        }
        if (!saw_ver || (out->node.has_5g == 0u && out->node.has_2g == 0u)) {
            out->rc = C5P_PARSE_MALFORMED;
            return out->rc;
        }
        maybe_enable_scout_clock_cap(&out->node);
        out->rc = C5P_PARSE_OK;
        out->kind = C5P_EVT_HELLO;
        out->is_presence_proof = true;
        return out->rc;
    }

    /* 5. Wave 2 ProtoEvil v2 pipe-delimited IDENT:
     *    SCOUT-CAP|brand=...|device=...|...|proto=2|caps=...
     *    ACK|IDENT|<seq>|brand=...|device=...|... */
    if (slice_starts_with(raw_line, len, "SCOUT-CAP|") ||
        slice_starts_with(raw_line, len, "ACK|IDENT|")) {
        init_default_scout_caps(&out->node);
        bool got_brand = false;
        bool got_device = false;
        size_t seg_idx = 0u;
        size_t start = 0u;
        const bool is_ack = slice_starts_with(raw_line, len, "ACK|IDENT|");
        for (size_t i = 0u; i <= len; ++i) {
            if (i == len || raw_line[i] == '|') {
                const char *seg = raw_line + start;
                const size_t slen = i - start;
                if (is_ack && seg_idx == 2u) {
                    uint32_t seq_num = 0u;
                    if (!parse_u32_dec(seg, slen, 255u, &seq_num)) {
                        out->rc = C5P_PARSE_MALFORMED;
                        return out->rc;
                    }
                } else if ((is_ack && seg_idx >= 3u) || (!is_ack && seg_idx >= 1u)) {
                    apply_kv_pair(seg, slen, &out->node, &got_brand, &got_device);
                }
                seg_idx++;
                start = i + 1u;
            }
        }
        if (!got_brand || !got_device) {
            out->rc = C5P_PARSE_MALFORMED;
            return out->rc;
        }
        maybe_enable_scout_clock_cap(&out->node);
        out->rc = C5P_PARSE_OK;
        out->kind = C5P_EVT_IDENT;
        out->is_presence_proof = true;
        return out->rc;
    }

    /* 6. Error response: @ERR\t<code>[\t<detail>] */
    if (slice_starts_with(raw_line, len, "@ERR\t")) {
        const char *rest = raw_line + 5u;
        const size_t rlen = len - 5u;
        if (rlen == 0u) {
            out->rc = C5P_PARSE_MALFORMED;
            return out->rc;
        }
        const void *tab_vp = memchr(rest, '\t', rlen);
        const size_t code_len = tab_vp
            ? static_cast<size_t>(static_cast<const char *>(tab_vp) - rest)
            : rlen;
        if (code_len == 0u) {
            out->rc = C5P_PARSE_MALFORMED;
            return out->rc;
        }
        copy_slice_trunc(out->err_code, sizeof(out->err_code), rest, code_len);
        out->rc = C5P_PARSE_OK;
        out->kind = C5P_EVT_ERR;
        out->is_presence_proof = true;
        return out->rc;
    }

    /* 7. #CLOCK observation timing reply: @T,1,<session16>,<token16>,<boot8>,<uptime8>*HH */
    if (slice_starts_with(raw_line, len, "@T,")) {
        if (!parse_clock_t_line(raw_line, len, &out->clock)) {
            out->rc = C5P_PARSE_MALFORMED;
            return out->rc;
        }
        out->rc = C5P_PARSE_OK;
        out->kind = C5P_EVT_CLOCK_ACK;
        out->is_presence_proof = true;
        return out->rc;
    }

    /* 8. Auxiliary INFO heap telemetry line ("freeHeap: <bytes>").
     *    NOTE: is_presence_proof is strictly false so unauthenticated console
     *    text can never mark a node online. */
    if (slice_starts_with(raw_line, len, "freeHeap: ")) {
        uint32_t hb = 0u;
        if (!parse_u32_dec(raw_line + 10u, len - 10u, 16777215u, &hb) || hb == 0u) {
            out->rc = C5P_PARSE_MALFORMED;
            return out->rc;
        }
        out->rc = C5P_PARSE_OK;
        out->kind = C5P_EVT_INFO_HEAP;
        out->is_presence_proof = false;
        out->heap_bytes = hb;
        return out->rc;
    }

    if (slice_eq(raw_line, len, "ACK|INFO|1|ok")) {
        out->rc = C5P_PARSE_OK;
        out->kind = C5P_EVT_INFO_DONE;
        out->is_presence_proof = false;
        return out->rc;
    }

    out->rc = C5P_PARSE_UNRECOGNIZED;
    return out->rc;
}

inline void c5p_accum_init(c5p_line_accum_t *acc)
{
    if (!acc) return;
    acc->buf[0] = '\0';
    acc->raw_count = 0u;
    acc->clean_len = 0u;
    acc->tainted = false;
    acc->overflow = false;
    acc->saw_cr = false;
}

/* Stream byte feeder. Latches overflow (>448 B including CR/LF) and control/NUL
 * taint across the entire physical line up to '\n', ensuring the tail of an
 * oversized or corrupted line can never smuggle a fake frame. */
inline bool c5p_accum_feed(c5p_line_accum_t *acc, uint8_t byte, c5p_event_t *out_evt)
{
    if (!acc || !out_evt) return false;

    if (byte == '\n') {
        acc->raw_count++;
        if (acc->raw_count > C5P_UART_MAX_LINE_BYTES) {
            acc->overflow = true;
        }
        bool ok = false;
        if (acc->overflow) {
            memset(out_evt, 0, sizeof(*out_evt));
            out_evt->rc = C5P_PARSE_OVERFLOW;
        } else if (acc->tainted) {
            memset(out_evt, 0, sizeof(*out_evt));
            out_evt->rc = C5P_PARSE_CTRL_NUL;
        } else if (acc->clean_len == 0u) {
            memset(out_evt, 0, sizeof(*out_evt));
            out_evt->rc = C5P_PARSE_EMPTY;
        } else {
            acc->buf[acc->clean_len] = '\0';
            ok = (c5p_parse_line(acc->buf, acc->clean_len, out_evt) == C5P_PARSE_OK);
        }
        c5p_accum_init(acc);
        return ok;
    }

    /* Any byte following '\r' other than '\n' is an illegal mid-line CR. */
    if (acc->saw_cr) {
        acc->tainted = true;
    }

    acc->raw_count++;
    if (acc->raw_count > C5P_UART_MAX_LINE_BYTES) {
        acc->overflow = true;
    }

    if (byte == '\r') {
        acc->saw_cr = true;
        return false;
    }

    if (byte == 0x00u || (byte != '\t' && (byte < 0x20u || byte > 0x7Eu))) {
        acc->tainted = true;
        return false;
    }

    if (!acc->overflow && !acc->tainted) {
        acc->buf[acc->clean_len++] = static_cast<char>(byte);
    }
    return false;
}

/* Duck-typed struct populators for POSEIDON v0.8 (c5_hello_t) and v0.9 (c5_yohoho_t). */
template <typename PoseiApT>
inline void c5p_fill_posei_ap(const c5p_ap_data_t &src, PoseiApT *dst)
{
    if (!dst) return;
    memset(dst, 0, sizeof(*dst));
    memcpy(dst->bssid, src.bssid, 6u);
    dst->channel = src.channel;
    dst->rssi = src.rssi;
    dst->auth = src.auth;
    dst->is_5g = src.is_5g;
    c5p_detail::copy_slice_trunc(dst->ssid, sizeof(dst->ssid), src.ssid, strlen(src.ssid));
}

template <typename PoseiHelloT>
inline void c5p_fill_posei_hello(const c5p_node_info_t &src, PoseiHelloT *dst)
{
    if (!dst) return;
    memset(dst, 0, sizeof(*dst));
    c5p_detail::copy_slice_trunc(dst->name, sizeof(dst->name),
                                 C5P_SCOUT_CAP_NAME, strlen(C5P_SCOUT_CAP_NAME));
    dst->heap_kb = src.heap_kb;
    dst->role = 1u;
    dst->has_5g = src.has_5g ? 1u : 0u;
    dst->has_ieee802154 = src.has_154 ? 1u : 0u;
}

template <typename PoseiYohohoT>
inline void c5p_fill_posei_yohoho(const c5p_node_info_t &src, PoseiYohohoT *dst)
{
    c5p_fill_posei_hello(src, dst);
    dst->caps = src.posei_caps;
}
