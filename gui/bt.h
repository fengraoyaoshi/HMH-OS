/* ============================================================
 *  HMH OS - bt.h : Bluetooth helpers for the GUI
 *
 *  Thin layer over /bin/bt (bluez + bluealsa).  Everything is non-blocking:
 *  scans and connects run in a background shell and their output is polled
 *  from a file, exactly like the Wi-Fi helpers.
 * ============================================================ */
#ifndef HMH_BT_H
#define HMH_BT_H

#define BT_MAX_DEV 24

typedef struct BtDev {
    char addr[18];      /* AA:BB:CC:DD:EE:FF */
    char name[48];
    int  paired;
    int  connected;
} BtDev;

/* 0 = off, 1 = ready, 2 = scanning, 3 = connected, 4 = failed */
int  bt_state(void);
const char *bt_state_text(void);
int  bt_available(void);                 /* hci0 present */
const char *bt_adapter_name(void);       /* e.g. "Intel BE202" */

void bt_power(int on);
void bt_scan_start(void);
int  bt_scan_poll(BtDev *out, int max);  /* >0 count, -1 empty, 0 pending */
int  bt_scan_count(void);

void bt_pair(const char *addr);
void bt_connect(const char *addr);
void bt_disconnect(const char *addr);

const char *bt_speaker(void);            /* saved speaker address, "" if none */
int  bt_audio_ready(void);               /* bluealsa PCM available */

#endif
