/* ============================================================
 *  HMH OS - wifi.h : Wi-Fi helpers for the GUI
 *
 *  Everything runs through the /bin/wifi shell helper so that the GUI never
 *  blocks: scanning and connecting are started in the background and the
 *  result is polled from a file.
 * ============================================================ */
#ifndef HMH_WIFI_H
#define HMH_WIFI_H

#define WIFI_MAX_NET 32

typedef struct WifiNet {
    char ssid[34];
    int  signal;     /* dBm, e.g. -45 */
    int  channel;
    int  secure;     /* 1 when the AP advertises WPA/RSN */
} WifiNet;

/* 0 = idle, 1 = scanning, 2 = connecting, 3 = connected, 4 = failed */
int  wifi_state(void);
const char *wifi_state_text(void);      /* human readable one-liner */
const char *wifi_ip(void);              /* "" when not connected */

int  wifi_available(void);              /* a wlan* interface exists */
const char *wifi_iface(void);

void wifi_scan_start(void);             /* async: fills the list on the next poll */
void wifi_scan_cancel(void);
int  wifi_scan_poll(WifiNet *out, int max);  /* >0 count, -1 empty, 0 pending */
int  wifi_scan_count(void);

void wifi_connect(const char *ssid, const char *psk);   /* async */
void wifi_disconnect(void);

#endif
