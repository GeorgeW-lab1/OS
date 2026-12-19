/* Native RTOS++ station MAC, independent of chipset and operating system. */
#ifndef RTOS_WIFI_STATION_H
#define RTOS_WIFI_STATION_H
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
enum wifi_state { WIFI_DOWN, WIFI_LISTEN, WIFI_AUTH, WIFI_ASSOC, WIFI_KEY1, WIFI_KEY3, WIFI_UP, WIFI_FAILED };
enum wifi_security { WIFI_OPEN, WIFI_WPA2_PSK_CCMP };
/* Driver must supply calibrated, legally permitted channel selection, IEEE
 * 802.11 MPDUs WITHOUT FCS (software encryption, no HW crypto), automatic
 * ACK/retry, synchronized DMA, and genuine cryptographic randomness.
 * All calls serialized; tx must copy frame before returning, not re-enter. */
struct wifi_radio_ops {
    int (*channel)(void *, unsigned);
    int (*tx)(void *, const uint8_t *, size_t);
    int (*random)(void *, uint8_t *, size_t);
    void (*ethernet)(void *, const uint8_t *, size_t);
    /* Called on association, before data can be sent. MAC filters, AID,
       firmware media status, hardware rate/peer configuration belong here. */
    int (*associated)(void *, const uint8_t bssid[6], unsigned aid);
    void (*disconnected)(void *);
};
struct wifi_station {
    struct wifi_radio_ops ops;
    void *arg;
    enum wifi_state state;
    enum wifi_security security;
    uint8_t mac[6], ap[6], ssid[32], ssid_len, channel;
    uint8_t pmk[32], snonce[32], anonce[32], ptk[48], gtk[16], gtk_id, gtk_valid;
    uint8_t replay1[8], replay3[8], replay_group[8];
    uint64_t tx_pn, rx_pn[17], group_pn[17];
    uint16_t seq, aid;
    uint32_t deadline, last_beacon;
    uint8_t rsn[64], rsn_len, ap_rsn[257];
    uint16_t ap_rsn_len, cap;
    uint8_t rates[16], rates_len;
};
void wifi_station_init(struct wifi_station *, const struct wifi_radio_ops *, void *, const uint8_t mac[6]);
/* Security is explicit, no open downgrade. PMK = 32-byte WPA2 PSK. */
int wifi_station_join(struct wifi_station *, const uint8_t *, size_t, unsigned, enum wifi_security, const uint8_t pmk[32], uint32_t now);
void wifi_station_stop(struct wifi_station *);
void wifi_station_tick(struct wifi_station *, uint32_t now);
void wifi_station_rx(struct wifi_station *, const uint8_t *, size_t, uint32_t now);
int wifi_station_send(struct wifi_station *, const uint8_t *, size_t);
int wifi_pmk_from_passphrase(const char *, size_t, const uint8_t *, size_t, uint8_t pmk[32]);
#ifdef __cplusplus
}
#endif
#endif
