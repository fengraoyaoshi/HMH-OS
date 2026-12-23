/* ============================================================
 *  HMH OS - cdp.h : a very small Chrome DevTools Protocol client
 *
 *  No external libraries: plain BSD sockets, a non-blocking
 *  WebSocket (RFC 6455) client and a tiny HTTP/1.1 GET/PUT client
 *  for the DevTools endpoints (/json/list, /json/new, ...).
 *
 *  Everything is non-blocking: cdp_open()/cdp_http_begin() only
 *  start a connection, and the application lets cdp_poll() /
 *  cdp_http_poll() do a little work on every GUI frame.  Nothing
 *  in here ever sleeps or blocks on the network.
 *
 *  Usage:
 *      cdp_set_handlers(reply_cb, event_cb, app);
 *      cdp_http_begin("GET", "/json/list");
 *      while (cdp_http_poll() != CDP_HTTP_DONE) ...   (across frames)
 *      cdp_parse_targets(cdp_http_body(), tabs, n);
 *      cdp_open(tabs[0].ws);
 *      while (cdp_state() != CDP_READY) cdp_poll();    (across frames)
 *      cdp_send("Page.enable", NULL, tag);
 *      cdp_poll();                                     (every frame)
 *
 *  Only one WebSocket and one HTTP request exist at a time; that is
 *  all the Web app needs and it keeps the memory footprint tiny.
 * ============================================================ */
#ifndef HMH_CDP_H
#define HMH_CDP_H

/* ---------------------------------------------------------------- */
/* WebSocket connection state                                       */
/* ---------------------------------------------------------------- */
#define CDP_IDLE       0   /* cdp_open() not called                  */
#define CDP_CONNECTING 1   /* TCP handshake in progress              */
#define CDP_HANDSHAKE  2   /* HTTP Upgrade request sent, waiting 101 */
#define CDP_READY      3   /* frames can be sent / received          */
#define CDP_ERROR      4   /* connection failed or was closed        */

/* Start a WebSocket connection to a ws:// URL as printed by
 * /json/list (e.g. "ws://127.0.0.1:9222/devtools/page/ABC123").
 * Returns 0 when the attempt has started, -1 on bad arguments. */
int  cdp_open(const char *ws_url);

/* Close the socket and free the buffers. */
void cdp_close(void);

int  cdp_state(void);
int cdp_frame_session(const char *json, int len, int *session);
const char *cdp_error(void);

/* ---------------------------------------------------------------- */
/* message handlers                                                 */
/* ---------------------------------------------------------------- */
/* A reply is a JSON object that carries an "id" (the command we sent).
 * `tag` is the caller supplied tag given to cdp_send().  The JSON text
 * is only valid while the callback runs; copy anything you need. */
typedef void (*cdp_reply_fn)(int tag, const char *json, int len, void *ud);

/* An event is a JSON object with a "method" but no "id"
 * (Page.loadEventFired, ...). */
typedef void (*cdp_event_fn)(const char *method, const char *json, int len, void *ud);

void cdp_set_handlers(cdp_reply_fn reply, cdp_event_fn event, void *ud);

/* ---------------------------------------------------------------- */
/* commands                                                         */
/* ---------------------------------------------------------------- */
/* Send one CDP command.  `params_json` is the already serialized
 * "params" object, or NULL for commands without parameters.
 * Returns 1 when the frame was queued, -1 on error. */
int  cdp_send(const char *method, const char *params_json, int tag);

/* Do a little socket work: flush pending frames, read available bytes,
 * dispatch complete replies/events.  Returns the number of messages
 * dispatched this call.  Call it every frame; it never blocks. */
int  cdp_poll(void);

/* Number of commands sent but not answered yet. */
int  cdp_outstanding(void);

/* Forget all unanswered commands carrying `tag` (used to retry a command
 * that Chromium silently dropped).  Returns the number of slots freed. */
int  cdp_cancel_tag(int tag);

/* ---------------------------------------------------------------- */
/* tiny HTTP/1.1 client for the DevTools /json endpoints             */
/* ---------------------------------------------------------------- */
#define CDP_HTTP_IDLE 0
#define CDP_HTTP_BUSY 1
#define CDP_HTTP_DONE 2
#define CDP_HTTP_ERROR 3

/* Begin a request.  `path` must start with '/'.  `method` is "GET" or
 * "PUT".  Uses host 127.0.0.1 and CDP_DEFAULT_PORT unless a custom
 * host/port is given.  Returns 0 when the attempt has started. */
#define CDP_DEFAULT_PORT 9222
int  cdp_http_begin(const char *method, const char *path);
int  cdp_http_begin_ex(const char *host, int port, const char *method, const char *path);

/* Drive the request; returns the CDP_HTTP_* state.  Call it every
 * frame until DONE or ERROR. */
int  cdp_http_poll(void);
int  cdp_http_state(void);
int  cdp_http_status(void);          /* HTTP status code, e.g. 200     */
const char *cdp_http_body(void);     /* NUL terminated response body   */
const char *cdp_http_error(void);    /* human readable error, if any   */
void cdp_http_reset(void);           /* abort and free                 */

/* ---------------------------------------------------------------- */
/* JSON helpers (len aware, no full parser)                         */
/* ---------------------------------------------------------------- */
/* Find a "key": "value" pair anywhere in the JSON text (nested
 * objects included) and unescape the value into out (C string).
 * Returns 1 on success. */
int cdp_json_get_str(const char *json, int len, const char *key,
                     char *out, int outmax);

/* Same, but returns a pointer to the raw (still escaped) value and its
 * length; useful for the huge base64 screenshot payload. */
int cdp_json_find_str(const char *json, int len, const char *key,
                      const char **value, int *value_len);

/* Read an integer field at the top level of the object. */
int cdp_json_get_int(const char *json, int len, const char *key, int *out);

/* Read a string field at the top level of the object. */
int cdp_json_top_str(const char *json, int len, const char *key,
                     char *out, int outmax);

/* 1 when the reply carries a top-level "error" object. */
int cdp_json_has_error(const char *json, int len);

/* JSON string escaping / unescaping and URL encoding.
 * Return the output length (excluding the NUL), or -1 when the output
 * does not fit.  Input and output must not overlap. */
int cdp_json_escape(const char *in, char *out, int outmax);
int cdp_json_unescape(const char *in, int inlen, char *out, int outmax);
int cdp_urlencode(const char *in, char *out, int outmax);

/* Base64 (standard alphabet, '=' padding).  Decoding ignores
 * whitespace and stops at '='.  Return the number of bytes written,
 * or -1 when the output buffer is too small. */
int cdp_base64_encode(const unsigned char *in, int inlen, char *out, int outmax);
int cdp_base64_decode(const char *in, int inlen, unsigned char *out, int outmax);

/* ---------------------------------------------------------------- */
/* /json/list target table                                          */
/* ---------------------------------------------------------------- */
#define CDP_TARGETS_MAX 12

typedef struct CdpTarget {
    char id[64];        /* target id (for /json/close, /json/activate) */
    char title[128];
    char url[512];
    char ws[256];       /* webSocketDebuggerUrl                        */
    int  is_page;       /* 1 for "type":"page" entries                 */
} CdpTarget;

/* Parse a /json/list body into `dst` (only page targets are kept).
 * Returns the number of entries stored (0 when the list is empty). */
int cdp_parse_targets(const char *json, CdpTarget *dst, int max);

#endif /* HMH_CDP_H */
