/* ============================================================
 *  HMH OS - cdp.c : minimal non-blocking Chrome DevTools client
 *
 *  Three small things live here:
 *
 *   1. a tiny HTTP/1.1 client for the DevTools HTTP endpoints
 *      (/json/list, /json/new?url=..., /json/close/<id>, ...), and
 *   2. a WebSocket (RFC 6455) client used to talk CDP, plus
 *   3. len-aware JSON helpers (no full parser, just enough to pull
 *      fields out of CDP replies - including the screenshot base64).
 *
 *  Everything uses non-blocking sockets.  A call never waits for the
 *  network: connect/read/write either make progress or return, and
 *  the caller keeps calling the poll function on every GUI frame.
 *  This is what keeps the desktop responsive while Chromium starts.
 * ============================================================ */
#define _GNU_SOURCE
#include "cdp.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/types.h>

#define WS_RX_MAX       (8 * 1024 * 1024)   /* hard cap for one WS frame */
#define WS_TX_MAX       (64 * 1024)
#define WS_SLOTS        32                  /* commands in flight         */
#define JSON_SCRATCH    16384               /* one outgoing command       */
#define HTTP_RESP_MAX   (1024 * 1024)

#ifdef CDP_DEBUG
#define DBG(...) do { fprintf(stderr, __VA_ARGS__); fflush(stderr); } while (0)
#else
#define DBG(...) do { } while (0)
#endif

/* ================================================================ */
/* small helpers                                                    */
/* ================================================================ */
static int set_nonblock(int fd)
{
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl < 0) return -1;
    return fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}

/* Start a non-blocking TCP connection.  Returns the socket or -1. */
static int tcp_begin(const char *host, int port, char *err, int errcap)
{
    struct sockaddr_in sa;
    int fd;

    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)(port > 0 ? port : 9222));
    if (inet_pton(AF_INET, host, &sa.sin_addr) != 1) {
        snprintf(err, (size_t)errcap, "bad address %s", host);
        return -1;
    }
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        snprintf(err, (size_t)errcap, "socket: %s", strerror(errno));
        return -1;
    }
    set_nonblock(fd);
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0 && errno != EINPROGRESS) {
        snprintf(err, (size_t)errcap, "connect: %s", strerror(errno));
        close(fd);
        return -1;
    }
    return fd;
}

/* 1 = connected, 0 = still pending, -1 = failed */
static int tcp_connected(int fd, char *err, int errcap)
{
    fd_set wf;
    struct timeval tv;
    int soerr = 0;
    socklen_t slen = sizeof soerr;

    FD_ZERO(&wf);
    FD_SET(fd, &wf);
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    if (select(fd + 1, NULL, &wf, NULL, &tv) <= 0) return 0;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &slen) < 0) {
        snprintf(err, (size_t)errcap, "connect: %s", strerror(errno));
        return -1;
    }
    if (soerr != 0) {
        snprintf(err, (size_t)errcap, "connect: %s", strerror(soerr));
        return -1;
    }
    return 1;
}

/* one xorshift state for the whole file: only used for the websocket
 * mask keys, so time+pid seeding is plenty */
static unsigned g_rng_state;
static int g_rng_ready;

static unsigned rng_next(void)
{
    if (!g_rng_ready) {
        unsigned v = (unsigned)time(NULL);
        g_rng_ready = 1;
        v = v * 2654435761u ^ (unsigned)getpid() ^ 0x9e3779b9u;
        if (v == 0) v = 0x1234567u;
        g_rng_state = v;
    }
    g_rng_state ^= g_rng_state << 13;
    g_rng_state ^= g_rng_state >> 17;
    g_rng_state ^= g_rng_state << 5;
    return g_rng_state;
}

/* ================================================================ */
/* base64                                                           */
/* ================================================================ */
static const char b64_tab[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

int cdp_base64_encode(const unsigned char *in, int inlen, char *out, int outmax)
{
    int i = 0, o = 0;

    if (inlen < 0) return -1;
    while (i + 3 <= inlen) {
        unsigned v = ((unsigned)in[i] << 16) | ((unsigned)in[i + 1] << 8) | in[i + 2];
        if (o + 4 >= outmax) return -1;
        out[o++] = b64_tab[(v >> 18) & 63];
        out[o++] = b64_tab[(v >> 12) & 63];
        out[o++] = b64_tab[(v >> 6) & 63];
        out[o++] = b64_tab[v & 63];
        i += 3;
    }
    if (inlen - i == 1) {
        unsigned v = (unsigned)in[i] << 16;
        if (o + 4 >= outmax) return -1;
        out[o++] = b64_tab[(v >> 18) & 63];
        out[o++] = b64_tab[(v >> 12) & 63];
        out[o++] = '=';
        out[o++] = '=';
    } else if (inlen - i == 2) {
        unsigned v = ((unsigned)in[i] << 16) | ((unsigned)in[i + 1] << 8);
        if (o + 4 >= outmax) return -1;
        out[o++] = b64_tab[(v >> 18) & 63];
        out[o++] = b64_tab[(v >> 12) & 63];
        out[o++] = b64_tab[(v >> 6) & 63];
        out[o++] = '=';
    }
    out[o] = 0;
    return o;
}

static int b64_val(int c)
{
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

int cdp_base64_decode(const char *in, int inlen, unsigned char *out, int outmax)
{
    int i = 0, o = 0;
    unsigned acc = 0;
    int bits = 0;

    while (i < inlen) {
        int c = (unsigned char)in[i++];
        int v;
        if (c == '=') break;
        v = b64_val(c);
        if (v < 0) continue;            /* whitespace / newlines */
        acc = (acc << 6) | (unsigned)v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            if (o >= outmax) return -1;
            out[o++] = (unsigned char)((acc >> bits) & 0xff);
        }
    }
    return o;
}

/* ================================================================ */
/* JSON helpers                                                     */
/* ================================================================ */
static int js_ws(char c)
{
    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static int js_skip_ws(const char *s, int len, int i)
{
    while (i < len && js_ws(s[i])) i++;
    return i;
}

/* i points at '"', returns the index just after the closing quote */
static int js_skip_string(const char *s, int len, int i)
{
    if (i >= len || s[i] != '"') return i;
    i++;
    while (i < len) {
        if (s[i] == '\\') { i += 2; continue; }
        if (s[i] == '"') return i + 1;
        i++;
    }
    return len;
}

/* skip any JSON value, returns the index just after it */
static int js_skip_value(const char *s, int len, int i)
{
    int start;
    char c;

    i = js_skip_ws(s, len, i);
    if (i >= len) return i;
    start = i;
    c = s[i];
    if (c == '"') return js_skip_string(s, len, i);
    if (c == '{' || c == '[') {
        int depth = 0;
        while (i < len) {
            if (s[i] == '"') { i = js_skip_string(s, len, i); continue; }
            if (s[i] == '{' || s[i] == '[') depth++;
            else if (s[i] == '}' || s[i] == ']') {
                depth--;
                if (depth == 0) return i + 1;
            }
            i++;
        }
        return len;
    }
    while (i < len && s[i] != ',' && s[i] != '}' && s[i] != ']' && !js_ws(s[i])) i++;
    if (i == start) i++;            /* never loop forever */
    return i;
}

/* Find "key": <value> at the top level of a JSON object.
 * On success *vp / *vlen point at the raw value and *is_str tells
 * whether it is a JSON string (quotes included in the range). */
static int js_top_field(const char *s, int len, const char *key,
                        const char **vp, int *vlen, int *is_str)
{
    int i, klen;

    *vp = NULL;
    *vlen = 0;
    *is_str = 0;
    klen = (int)strlen(key);
    i = js_skip_ws(s, len, 0);
    if (i >= len || s[i] != '{') return 0;
    i++;
    for (;;) {
        int kst, ke, kln, vst, ve;
        i = js_skip_ws(s, len, i);
        if (i >= len) return 0;
        if (s[i] == '}') return 0;
        if (s[i] == ',') { i++; continue; }
        if (s[i] != '"') return 0;
        kst = i + 1;
        ke = js_skip_string(s, len, i);
        if (ke <= i || ke > len) return 0;
        kln = ke - kst - 1;
        i = js_skip_ws(s, len, ke);
        if (i >= len || s[i] != ':') return 0;
        i = js_skip_ws(s, len, i + 1);
        vst = i;
        ve = js_skip_value(s, len, i);
        if (kln == klen && !memcmp(s + kst, key, (size_t)klen)) {
            *vp = s + vst;
            *vlen = ve - vst;
            *is_str = (vst < len && s[vst] == '"');
            return 1;
        }
        i = ve;
        if (i <= vst) return 0;
    }
}

int cdp_json_get_str(const char *json, int len, const char *key,
                     char *out, int outmax)
{
    int i = 0, klen = (int)strlen(key);

    if (!json || len <= 0) return 0;
    while (i < len) {
        int kst, ke, kln;
        if (json[i] != '"') { i++; continue; }
        kst = i + 1;
        ke = js_skip_string(json, len, i);
        if (ke <= i) break;
        kln = ke - kst - 1;
        if (kln == klen && !memcmp(json + kst, key, (size_t)klen)) {
            int j = js_skip_ws(json, len, ke);
            if (j < len && json[j] == ':') {
                j = js_skip_ws(json, len, j + 1);
                if (j < len && json[j] == '"') {
                    int ve = js_skip_string(json, len, j);
                    if (cdp_json_unescape(json + j + 1, ve - j - 2, out, outmax) < 0)
                        return 0;
                    return 1;
                }
            }
        }
        i = ke;
    }
    return 0;
}

int cdp_json_find_str(const char *json, int len, const char *key,
                      const char **value, int *value_len)
{
    int i = 0, klen = (int)strlen(key);

    *value = NULL;
    *value_len = 0;
    if (!json || len <= 0) return 0;
    while (i < len) {
        int kst, ke, kln;
        if (json[i] != '"') { i++; continue; }
        kst = i + 1;
        ke = js_skip_string(json, len, i);
        if (ke <= i) break;
        kln = ke - kst - 1;
        if (kln == klen && !memcmp(json + kst, key, (size_t)klen)) {
            int j = js_skip_ws(json, len, ke);
            if (j < len && json[j] == ':') {
                j = js_skip_ws(json, len, j + 1);
                if (j < len && json[j] == '"') {
                    int ve = js_skip_string(json, len, j);
                    *value = json + j + 1;
                    *value_len = ve - j - 2;
                    return 1;
                }
            }
        }
        i = ke;
    }
    return 0;
}

int cdp_json_get_int(const char *json, int len, const char *key, int *out)
{
    const char *vp;
    int vlen, is_str;
    char buf[32];

    if (!js_top_field(json, len, key, &vp, &vlen, &is_str)) return 0;
    if (is_str || vlen <= 0 || vlen >= (int)sizeof buf) return 0;
    memcpy(buf, vp, (size_t)vlen);
    buf[vlen] = 0;
    {
        char *end = NULL;
        long v = strtol(buf, &end, 10);
        if (end == buf) return 0;
        *out = (int)v;
    }
    return 1;
}

int cdp_json_top_str(const char *json, int len, const char *key,
                     char *out, int outmax)
{
    const char *vp;
    int vlen, is_str;

    if (!js_top_field(json, len, key, &vp, &vlen, &is_str)) return 0;
    if (!is_str || vlen < 2) return 0;
    return cdp_json_unescape(vp + 1, vlen - 2, out, outmax) >= 0;
}

/* sessionId in a screencast event belongs to params, not the envelope. */
int cdp_frame_session(const char *json, int len, int *session)
{
    const char *params;
    int n, quoted;
    return js_top_field(json, len, "params", &params, &n, &quoted)
        && !quoted && cdp_json_get_int(params, n, "sessionId", session);
}

int cdp_json_has_error(const char *json, int len)
{
    const char *vp;
    int vlen, is_str;
    return js_top_field(json, len, "error", &vp, &vlen, &is_str);
}

int cdp_json_unescape(const char *in, int inlen, char *out, int outmax)
{
    int i = 0, o = 0;

    if (inlen < 0) return -1;
    while (i < inlen) {
        unsigned char c = (unsigned char)in[i++];
        if (c != '\\') {
            if (o + 1 >= outmax) return -1;
            out[o++] = (char)c;
            continue;
        }
        if (i >= inlen) break;
        c = (unsigned char)in[i++];
        if (c == '"' || c == '\\' || c == '/') {
            if (o + 1 >= outmax) return -1;
            out[o++] = (char)c;
        } else if (c == 'b' || c == 'f' || c == 'n' || c == 'r' || c == 't') {
            if (o + 1 >= outmax) return -1;
            out[o++] = c == 'b' ? '\b' : c == 'f' ? '\f' : c == 'n' ? '\n' :
                       c == 'r' ? '\r' : '\t';
        } else if (c == 'u') {
            unsigned cp = 0;
            int k;
            for (k = 0; k < 4 && i < inlen; k++) {
                unsigned char h = (unsigned char)in[i++];
                cp <<= 4;
                if (h >= '0' && h <= '9') cp |= (unsigned)(h - '0');
                else if (h >= 'a' && h <= 'f') cp |= (unsigned)(h - 'a' + 10);
                else if (h >= 'A' && h <= 'F') cp |= (unsigned)(h - 'A' + 10);
            }
            /* combine UTF-16 surrogate pairs */
            if (cp >= 0xD800 && cp <= 0xDBFF && i + 6 <= inlen &&
                in[i] == '\\' && in[i + 1] == 'u') {
                unsigned lo = 0;
                int ok = 1;
                for (k = 0; k < 4; k++) {
                    unsigned char h = (unsigned char)in[i + 2 + k];
                    lo <<= 4;
                    if (h >= '0' && h <= '9') lo |= (unsigned)(h - '0');
                    else if (h >= 'a' && h <= 'f') lo |= (unsigned)(h - 'a' + 10);
                    else if (h >= 'A' && h <= 'F') lo |= (unsigned)(h - 'A' + 10);
                    else ok = 0;
                }
                if (ok && lo >= 0xDC00 && lo <= 0xDFFF) {
                    cp = 0x10000u + ((cp - 0xD800u) << 10) + (lo - 0xDC00u);
                    i += 6;
                }
            }
            if (cp < 0x80) {
                if (o + 1 >= outmax) return -1;
                out[o++] = (char)cp;
            } else if (cp < 0x800) {
                if (o + 2 >= outmax) return -1;
                out[o++] = (char)(0xC0 | (cp >> 6));
                out[o++] = (char)(0x80 | (cp & 0x3F));
            } else if (cp < 0x10000) {
                if (o + 3 >= outmax) return -1;
                out[o++] = (char)(0xE0 | (cp >> 12));
                out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                out[o++] = (char)(0x80 | (cp & 0x3F));
            } else {
                if (o + 4 >= outmax) return -1;
                out[o++] = (char)(0xF0 | (cp >> 18));
                out[o++] = (char)(0x80 | ((cp >> 12) & 0x3F));
                out[o++] = (char)(0x80 | ((cp >> 6) & 0x3F));
                out[o++] = (char)(0x80 | (cp & 0x3F));
            }
        } else {
            if (o + 1 >= outmax) return -1;
            out[o++] = (char)c;
        }
    }
    if (o >= outmax) return -1;
    out[o] = 0;
    return o;
}

int cdp_json_escape(const char *in, char *out, int outmax)
{
    int o = 0;

    for (; in && *in; in++) {
        unsigned char c = (unsigned char)*in;
        if (c == '"' || c == '\\') {
            if (o + 2 >= outmax) return -1;
            out[o++] = '\\';
            out[o++] = (char)c;
        } else if (c == '\n') {
            if (o + 2 >= outmax) return -1;
            out[o++] = '\\';
            out[o++] = 'n';
        } else if (c == '\r') {
            if (o + 2 >= outmax) return -1;
            out[o++] = '\\';
            out[o++] = 'r';
        } else if (c == '\t') {
            if (o + 2 >= outmax) return -1;
            out[o++] = '\\';
            out[o++] = 't';
        } else if (c < 0x20) {
            if (o + 6 >= outmax) return -1;
            snprintf(out + o, (size_t)(outmax - o), "\\u%04x", c);
            o += 6;
        } else {
            if (o + 1 >= outmax) return -1;
            out[o++] = (char)c;
        }
    }
    if (o >= outmax) return -1;
    out[o] = 0;
    return o;
}

int cdp_urlencode(const char *in, char *out, int outmax)
{
    static const char hex[] = "0123456789ABCDEF";
    int o = 0;

    for (; in && *in; in++) {
        unsigned char c = (unsigned char)*in;
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            if (o + 1 >= outmax) return -1;
            out[o++] = (char)c;
        } else {
            if (o + 3 >= outmax) return -1;
            out[o++] = '%';
            out[o++] = hex[(c >> 4) & 0xf];
            out[o++] = hex[c & 0xf];
        }
    }
    if (o >= outmax) return -1;
    out[o] = 0;
    return o;
}

/* ================================================================ */
/* WebSocket                                                        */
/* ================================================================ */
typedef struct WsSlot { int used; int id; int tag; } WsSlot;

static struct {
    int state;
    int fd;
    char err[160];
    char host[64];
    int  port;
    char path[192];
    char key[32];
    char hs[768];
    int  hslen;
    unsigned char *rx;
    int rxlen, rxcap;
    unsigned char *tx;
    int txlen, txcap;
    unsigned char *frag;
    int fraglen, fragcap;
    int infrag;
    unsigned char *msg;
    int msgcap;
    int next_id;
    WsSlot slot[WS_SLOTS];
    int nout;
    cdp_reply_fn on_reply;
    cdp_event_fn on_event;
    void *ud;
    int msgs;
} ws = { .fd = -1 };

static int ws_fail(const char *why)
{
    snprintf(ws.err, sizeof ws.err, "%s", why);
    ws.state = CDP_ERROR;
    return -1;
}

static int buf_ensure(unsigned char **buf, int *cap, int need)
{
    int nc;
    unsigned char *nb;

    if (need <= *cap) return 0;
    nc = *cap > 0 ? *cap : 1024;
    while (nc < need) {
        if (nc > (1 << 24)) return -1;
        nc *= 2;
    }
    nb = (unsigned char *)realloc(*buf, (size_t)nc);
    if (!nb) return -1;
    *buf = nb;
    *cap = nc;
    return 0;
}

static int tx_append(const void *data, int n)
{
    if (n <= 0) return 0;
    if (ws.txlen + n > WS_TX_MAX) return -1;
    if (buf_ensure(&ws.tx, &ws.txcap, ws.txlen + n) < 0) return -1;
    memcpy(ws.tx + ws.txlen, data, (size_t)n);
    ws.txlen += n;
    return 0;
}

/* write as much of the pending bytes as the socket accepts */
static int tx_flush(void)
{
    int off = 0;

    while (ws.fd >= 0 && off < ws.txlen) {
        int n = (int)send(ws.fd, (const char *)ws.tx + off,
                          (size_t)(ws.txlen - off), 0);
        if (n > 0) { off += n; continue; }
        if (n < 0 && errno == EINTR) continue;
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) break;
        return ws_fail("send failed");
    }
    if (off > 0) {
        if (off < ws.txlen) memmove(ws.tx, ws.tx + off, (size_t)(ws.txlen - off));
        ws.txlen -= off;
    }
    return 0;
}

/* append a complete client frame (always masked) */
static int ws_queue_frame(int opcode, const unsigned char *payload, int plen)
{
    unsigned char hdr[14];
    unsigned char mask[4];
    int hn = 0, i;

    hdr[hn++] = (unsigned char)(0x80 | (opcode & 0x0f));
    if (plen < 126) {
        hdr[hn++] = (unsigned char)(0x80 | plen);
    } else if (plen < 65536) {
        hdr[hn++] = 0x80 | 126;
        hdr[hn++] = (unsigned char)((plen >> 8) & 0xff);
        hdr[hn++] = (unsigned char)(plen & 0xff);
    } else {
        hdr[hn++] = 0x80 | 127;
        for (i = 0; i < 4; i++) hdr[hn++] = 0;
        hdr[hn++] = (unsigned char)((plen >> 24) & 0xff);
        hdr[hn++] = (unsigned char)((plen >> 16) & 0xff);
        hdr[hn++] = (unsigned char)((plen >> 8) & 0xff);
        hdr[hn++] = (unsigned char)(plen & 0xff);
    }
    for (i = 0; i < 4; i++) mask[i] = (unsigned char)(rng_next() & 0xff);
    memcpy(hdr + hn, mask, 4);
    hn += 4;

    if (ws.txlen + hn + plen > WS_TX_MAX) return -1;
    if (buf_ensure(&ws.tx, &ws.txcap, ws.txlen + hn + plen) < 0) return -1;
    memcpy(ws.tx + ws.txlen, hdr, (size_t)hn);
    ws.txlen += hn;
    for (i = 0; i < plen; i++) ws.tx[ws.txlen++] = (unsigned char)(payload[i] ^ mask[i & 3]);
    return 0;
}

static int ws_send_text(const char *s, int n)
{
    return ws_queue_frame(1, (const unsigned char *)s, n);
}

/* read available bytes; returns -1 on a fatal error */
static int ws_read(void)
{
    unsigned char tmp[32768];
    int round;

    for (round = 0; round < 32; round++) {
        int n = (int)recv(ws.fd, (char *)tmp, sizeof tmp, 0);
        if (n > 0) {
            if (ws.rxlen + n > WS_RX_MAX) return ws_fail("reply too large");
            if (buf_ensure(&ws.rx, &ws.rxcap, ws.rxlen + n) < 0)
                return ws_fail("out of memory");
            memcpy(ws.rx + ws.rxlen, tmp, (size_t)n);
            ws.rxlen += n;
            continue;
        }
        if (n == 0) return ws_fail("Chromium closed the connection");
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) break;
        return ws_fail("receive failed");
    }
    return 0;
}

static int msg_ensure(int need)
{
    return buf_ensure(&ws.msg, &ws.msgcap, need);
}

static void ws_dispatch(const unsigned char *data, int len)
{
    int id = -1, i;

    if (len <= 0) return;
    if (msg_ensure(len + 1) < 0) return;
    memcpy(ws.msg, data, (size_t)len);
    ws.msg[len] = 0;

    if (cdp_json_get_int((const char *)ws.msg, len, "id", &id)) {
        for (i = 0; i < WS_SLOTS; i++) {
            if (ws.slot[i].used && ws.slot[i].id == id) {
                int tag = ws.slot[i].tag;
                ws.slot[i].used = 0;
                if (ws.nout > 0) ws.nout--;
                ws.msgs++;
                if (ws.on_reply) ws.on_reply(tag, (const char *)ws.msg, len, ws.ud);
                return;
            }
        }
        return;
    }
    {
        char method[64];
        if (cdp_json_top_str((const char *)ws.msg, len, "method", method, sizeof method)) {
            ws.msgs++;
            if (ws.on_event) ws.on_event(method, (const char *)ws.msg, len, ws.ud);
        }
    }
}

/* returns -1 when the parser gave up (state already set to ERROR) */
static int parse_frames(void)
{
    while (ws.state == CDP_READY) {
        unsigned char b0, b1;
        int fin, op, masked, hdr, i, used;
        unsigned long long plen;
        unsigned char *pl;

        if (ws.rxlen < 2) break;
        b0 = ws.rx[0];
        b1 = ws.rx[1];
        fin = (b0 & 0x80) != 0;
        op = b0 & 0x0f;
        masked = (b1 & 0x80) != 0;
        plen = b1 & 0x7f;
        hdr = 2;
        if (plen == 126) {
            if (ws.rxlen < 4) break;
            plen = ((unsigned)ws.rx[2] << 8) | ws.rx[3];
            hdr = 4;
        } else if (plen == 127) {
            if (ws.rxlen < 10) break;
            plen = 0;
            for (i = 2; i < 10; i++) plen = (plen << 8) | ws.rx[i];
            hdr = 10;
        }
        if (masked) hdr += 4;
        if (plen > WS_RX_MAX) return ws_fail("websocket frame too large");
        if ((unsigned long long)ws.rxlen < (unsigned long long)hdr + plen) break;

        pl = ws.rx + hdr;
        if (masked) {
            unsigned char *mk = ws.rx + hdr - 4;
            for (i = 0; i < (int)plen; i++) pl[i] ^= mk[i & 3];
        }

        if (op == 8) {
            cdp_close();
            snprintf(ws.err, sizeof ws.err, "Chromium closed the connection");
            ws.state = CDP_ERROR;
            return -1;
        } else if (op == 9) {
            ws_queue_frame(10, pl, (int)plen);
        } else if (op == 10) {
            /* pong: nothing to do */
        } else if (op == 1 || op == 0) {
            if (op == 1 && !fin) {
                if (buf_ensure(&ws.frag, &ws.fragcap, (int)plen) < 0)
                    return ws_fail("out of memory");
                memcpy(ws.frag, pl, (size_t)plen);
                ws.fraglen = (int)plen;
                ws.infrag = 1;
            } else if (op == 0 && ws.infrag) {
                if (buf_ensure(&ws.frag, &ws.fragcap, ws.fraglen + (int)plen) < 0)
                    return ws_fail("out of memory");
                memcpy(ws.frag + ws.fraglen, pl, (size_t)plen);
                ws.fraglen += (int)plen;
                if (fin) {
                    ws.infrag = 0;
                    ws_dispatch(ws.frag, ws.fraglen);
                    ws.fraglen = 0;
                }
            } else if (op == 1 && fin) {
                ws_dispatch(pl, (int)plen);
            }
        }
        used = hdr + (int)plen;
        if (used > ws.rxlen) used = ws.rxlen;
        memmove(ws.rx, ws.rx + used, (size_t)(ws.rxlen - used));
        ws.rxlen -= used;
    }
    return 0;
}

static void ws_reset(void)
{
    if (ws.fd >= 0) close(ws.fd);
    ws.fd = -1;
    ws.state = CDP_IDLE;
    ws.rxlen = ws.txlen = ws.fraglen = 0;
    ws.infrag = 0;
    ws.nout = 0;
    ws.msgs = 0;
    ws.hslen = 0;
    ws.path[0] = ws.host[0] = ws.err[0] = 0;
    memset(ws.slot, 0, sizeof ws.slot);
}

void cdp_close(void)
{
    ws_reset();
    free(ws.rx); ws.rx = NULL; ws.rxcap = 0;
    free(ws.tx); ws.tx = NULL; ws.txcap = 0;
    free(ws.frag); ws.frag = NULL; ws.fragcap = 0;
    free(ws.msg); ws.msg = NULL; ws.msgcap = 0;
}

int cdp_open(const char *ws_url)
{
    const char *p, *slash;
    char auth[96];
    int port = CDP_DEFAULT_PORT;
    size_t alen;

    if (!ws_url || !ws_url[0]) return -1;
    if (!strncmp(ws_url, "wss://", 6)) {
        snprintf(ws.err, sizeof ws.err, "wss:// is not supported");
        return -1;
    }
    p = ws_url;
    if (!strncmp(p, "ws://", 5)) p += 5;
    slash = strchr(p, '/');
    alen = slash ? (size_t)(slash - p) : strlen(p);
    if (alen == 0 || alen >= sizeof auth) return -1;
    memcpy(auth, p, alen);
    auth[alen] = 0;
    {
        char *colon = strrchr(auth, ':');
        if (colon) {
            *colon = 0;
            port = atoi(colon + 1);
            if (port <= 0 || port > 65535) port = CDP_DEFAULT_PORT;
        }
    }

    cdp_close();
    snprintf(ws.host, sizeof ws.host, "%s", auth[0] ? auth : "127.0.0.1");
    ws.port = port;
    snprintf(ws.path, sizeof ws.path, "%s", slash ? slash : "/");
    ws.fd = tcp_begin(ws.host, ws.port, ws.err, (int)sizeof ws.err);
    if (ws.fd < 0) {
        ws.state = CDP_ERROR;
        return -1;
    }
    ws.state = CDP_CONNECTING;
    return 0;
}

int cdp_state(void) { return ws.state; }

const char *cdp_error(void)
{
    return ws.err[0] ? ws.err : "connection error";
}

void cdp_set_handlers(cdp_reply_fn reply, cdp_event_fn event, void *ud)
{
    ws.on_reply = reply;
    ws.on_event = event;
    ws.ud = ud;
}

int cdp_send(const char *method, const char *params_json, int tag)
{
    static char buf[JSON_SCRATCH];
    int n, slot = -1, i, id;

    if (ws.state != CDP_READY || ws.fd < 0) return -1;
    for (i = 0; i < WS_SLOTS; i++) {
        if (!ws.slot[i].used) { slot = i; break; }
    }
    if (slot < 0) return -1;
    id = ws.next_id++;
    if (ws.next_id > 2000000000) ws.next_id = 1;
    if (params_json && params_json[0])
        n = snprintf(buf, sizeof buf, "{\"id\":%d,\"method\":\"%s\",\"params\":%s}",
                     id, method, params_json);
    else
        n = snprintf(buf, sizeof buf, "{\"id\":%d,\"method\":\"%s\"}", id, method);
    if (n < 0 || n >= (int)sizeof buf) return -1;
    if (ws_send_text(buf, n) < 0) return -1;
    ws.slot[slot].used = 1;
    ws.slot[slot].id = id;
    ws.slot[slot].tag = tag;
    ws.nout++;
    if (tx_flush() < 0) return -1;
    return 1;
}

int cdp_outstanding(void) { return ws.nout; }

int cdp_cancel_tag(int tag)
{
    int i, n = 0;
    for (i = 0; i < WS_SLOTS; i++) {
        if (ws.slot[i].used && ws.slot[i].tag == tag) {
            ws.slot[i].used = 0;
            n++;
        }
    }
    ws.nout -= n;
    if (ws.nout < 0) ws.nout = 0;
    return n;
}

/* build the WebSocket Upgrade request once the TCP connection is up */
static void ws_make_handshake(void)
{
    unsigned char rnd[16];
    int i;

    for (i = 0; i < 16; i++) rnd[i] = (unsigned char)(rng_next() & 0xff);
    cdp_base64_encode(rnd, 16, ws.key, (int)sizeof ws.key);
    ws.hslen = snprintf(ws.hs, sizeof ws.hs,
        "GET %s HTTP/1.1\r\n"
        "Host: %s:%d\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: %s\r\n"
        "Sec-WebSocket-Version: 13\r\n"
        "\r\n",
        ws.path, ws.host, ws.port, ws.key);
}

static int find_header_end(const unsigned char *buf, int len)
{
    int i;
    for (i = 0; i + 3 < len; i++) {
        if (buf[i] == '\r' && buf[i + 1] == '\n' &&
            buf[i + 2] == '\r' && buf[i + 3] == '\n') return i + 4;
    }
    return -1;
}

int cdp_poll(void)
{
    ws.msgs = 0;
    if (ws.state != CDP_CONNECTING && ws.state != CDP_HANDSHAKE &&
        ws.state != CDP_READY) return 0;

    if (ws.state == CDP_CONNECTING) {
        int r = tcp_connected(ws.fd, ws.err, (int)sizeof ws.err);
        if (r == 0) return 0;
        if (r < 0) { ws.state = CDP_ERROR; return 0; }
        ws_make_handshake();
        if (ws.hslen <= 0 || ws.hslen >= (int)sizeof ws.hs ||
            tx_append(ws.hs, ws.hslen) < 0) {
            ws_fail("cannot build websocket handshake");
            return 0;
        }
        ws.state = CDP_HANDSHAKE;
        tx_flush();
        return 0;
    }

    if (ws.state == CDP_HANDSHAKE) {
        int he;
        if (tx_flush() < 0) return 0;
        if (ws_read() < 0) return 0;
        he = find_header_end(ws.rx, ws.rxlen);
        if (he < 0) {
            if (ws.rxlen > 4096) ws_fail("bad websocket handshake");
            return 0;
        }
        if (ws.rxlen < 12 || memcmp(ws.rx, "HTTP/1.1 101", 12) != 0) {
            ws_fail("Chromium refused the websocket upgrade");
            return 0;
        }
        memmove(ws.rx, ws.rx + he, (size_t)(ws.rxlen - he));
        ws.rxlen -= he;
        ws.state = CDP_READY;
    }

    if (ws.state == CDP_READY) {
        if (tx_flush() < 0) return 0;
        if (ws_read() < 0) return 0;
        if (parse_frames() < 0) return 0;
        tx_flush();
    }
    return ws.msgs;
}

/* ================================================================ */
/* tiny HTTP client                                                 */
/* ================================================================ */
static struct {
    int state;
    int fd;
    char err[160];
    char host[64];
    int  port;
    char req[2048];
    int  reqlen;
    int  sent;
    unsigned char *raw;
    int rawlen, rawcap;
    int status;
    int body_off;
    int body_len;
} ht = { .fd = -1 };

void cdp_http_reset(void)
{
    if (ht.fd >= 0) close(ht.fd);
    ht.fd = -1;
    ht.state = CDP_HTTP_IDLE;
    ht.reqlen = ht.sent = ht.rawlen = 0;
    ht.status = ht.body_off = ht.body_len = 0;
    ht.err[0] = 0;
}

int cdp_http_begin_ex(const char *host, int port, const char *method, const char *path)
{
    int n;

    cdp_http_reset();
    if (!host || !method || !path || path[0] != '/') {
        snprintf(ht.err, sizeof ht.err, "bad request");
        ht.state = CDP_HTTP_ERROR;
        return -1;
    }
    snprintf(ht.host, sizeof ht.host, "%s", host);
    ht.port = port > 0 ? port : CDP_DEFAULT_PORT;
    n = snprintf(ht.req, sizeof ht.req,
                 "%s %s HTTP/1.1\r\nHost: %s:%d\r\n"
                 "Content-Length: 0\r\nConnection: close\r\n\r\n",
                 method, path, ht.host, ht.port);
    if (n <= 0 || n >= (int)sizeof ht.req) {
        snprintf(ht.err, sizeof ht.err, "request too long");
        ht.state = CDP_HTTP_ERROR;
        return -1;
    }
    ht.reqlen = n;
    ht.fd = tcp_begin(ht.host, ht.port, ht.err, (int)sizeof ht.err);
    if (ht.fd < 0) {
        ht.state = CDP_HTTP_ERROR;
        return -1;
    }
    ht.state = CDP_HTTP_BUSY;
    return 0;
}

int cdp_http_begin(const char *method, const char *path)
{
    return cdp_http_begin_ex("127.0.0.1", CDP_DEFAULT_PORT, method, path);
}

int cdp_http_state(void) { return ht.state; }
int cdp_http_status(void) { return ht.status; }
const char *cdp_http_error(void) { return ht.err[0] ? ht.err : "http error"; }

const char *cdp_http_body(void)
{
    if (ht.state != CDP_HTTP_DONE || !ht.raw || ht.body_off < 0) return "";
    return (const char *)ht.raw + ht.body_off;
}

static int http_lower_eq(const char *a, const char *b, int n)
{
    int i;
    for (i = 0; i < n; i++) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return 0;
    }
    return 1;
}

/* parse the response we collected up to EOF */
static int http_parse(void)
{
    int he = -1, i, content_len = -1, have_cl = 0;
    unsigned char *raw = ht.raw;
    int len = ht.rawlen;

    if (!raw || len <= 0) {
        snprintf(ht.err, sizeof ht.err, "empty HTTP response");
        return -1;
    }
    for (i = 0; i + 3 < len; i++) {
        if (raw[i] == '\r' && raw[i + 1] == '\n' &&
            raw[i + 2] == '\r' && raw[i + 3] == '\n') { he = i + 4; break; }
    }
    if (he < 0) {
        snprintf(ht.err, sizeof ht.err, "malformed HTTP response");
        return -1;
    }
    ht.status = 0;
    if (len > 12 && !memcmp(raw, "HTTP/", 5)) {
        int sp = -1;
        for (i = 5; i < he; i++) {
            if (raw[i] == ' ') { sp = i; break; }
        }
        if (sp > 0) ht.status = atoi((const char *)raw + sp + 1);
    }
    for (i = 0; i + 15 < he; i++) {
        if ((raw[i] == 'C' || raw[i] == 'c') &&
            http_lower_eq((const char *)raw + i, "Content-Length:", 15)) {
            int j = i + 15;
            while (j < he && (raw[j] == ' ' || raw[j] == '\t')) j++;
            content_len = 0;
            while (j < he && raw[j] >= '0' && raw[j] <= '9') {
                content_len = content_len * 10 + (raw[j] - '0');
                j++;
            }
            have_cl = 1;
            break;
        }
    }
    ht.body_off = he;
    if (have_cl) {
        ht.body_len = len - he;
        if (ht.body_len > content_len) ht.body_len = content_len;
    } else {
        ht.body_len = len - he;
    }
    if (ht.body_len < 0) ht.body_len = 0;
    if (buf_ensure(&ht.raw, &ht.rawcap, ht.body_off + ht.body_len + 1) < 0) {
        snprintf(ht.err, sizeof ht.err, "out of memory");
        return -1;
    }
    ht.raw[ht.body_off + ht.body_len] = 0;
    return 0;
}

/* Try to finish the response early: the DevTools HTTP server usually
 * sends a Content-Length, so there is no need to wait for the peer to
 * close the connection.  Returns 1 = complete, 0 = need more data. */
static int http_try_finish(void)
{
    int he = -1, i, content_len = -1, have_cl = 0;
    unsigned char *raw = ht.raw;
    int len = ht.rawlen;

    if (!raw || len <= 0) return 0;
    for (i = 0; i + 3 < len; i++) {
        if (raw[i] == '\r' && raw[i + 1] == '\n' &&
            raw[i + 2] == '\r' && raw[i + 3] == '\n') { he = i + 4; break; }
    }
    if (he < 0) return 0;
#ifdef CDP_DEBUG
    {
        static int dumped;
        if (!dumped) {
            int k;
            dumped = 1;
            DBG("[http] header block (%d bytes):\n", he);
            for (k = 0; k < he && k < 900; k++) {
                unsigned char ch = raw[k];
                if (ch == '\r') continue;
                if (ch == '\n') DBG("\n");
                else DBG("%c", ch);
            }
            DBG("\n[http] end header block\n");
        }
    }
#endif
    for (i = 0; i + 15 < he; i++) {
        if ((raw[i] == 'C' || raw[i] == 'c') &&
            http_lower_eq((const char *)raw + i, "Content-Length:", 15)) {
            int j = i + 15;
            while (j < he && (raw[j] == ' ' || raw[j] == '\t')) j++;
            content_len = 0;
            while (j < he && raw[j] >= '0' && raw[j] <= '9') {
                content_len = content_len * 10 + (raw[j] - '0');
                j++;
            }
            have_cl = 1;
            break;
        }
    }
    if (!have_cl || content_len < 0) return 0;
    if (len < he + content_len) return 0;
    if (http_parse() != 0) return -1;
    return 1;
}

int cdp_http_poll(void)
{
    unsigned char tmp[16384];
    int round;

    if (ht.state != CDP_HTTP_BUSY) return ht.state;

    if (ht.sent < ht.reqlen) {
        int r = tcp_connected(ht.fd, ht.err, (int)sizeof ht.err);
        if (r == 0) { DBG("[http] connect pending\n"); return ht.state; }
        if (r < 0) {
            DBG("[http] connect failed\n");
            ht.state = CDP_HTTP_ERROR;
            close(ht.fd);
            ht.fd = -1;
            return ht.state;
        }
        DBG("[http] connected, sending %d bytes\n", ht.reqlen);
        while (ht.sent < ht.reqlen) {
            int n = (int)send(ht.fd, ht.req + ht.sent,
                              (size_t)(ht.reqlen - ht.sent), 0);
            if (n > 0) { ht.sent += n; DBG("[http] sent %d/%d\n", ht.sent, ht.reqlen); continue; }
            if (n < 0 && errno == EINTR) continue;
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) { DBG("[http] send EAGAIN\n"); return ht.state; }
            snprintf(ht.err, sizeof ht.err, "send failed");
            ht.state = CDP_HTTP_ERROR;
            close(ht.fd);
            ht.fd = -1;
            return ht.state;
        }
    }

    for (round = 0; round < 16; round++) {
        int n = (int)recv(ht.fd, (char *)tmp, sizeof tmp, 0);
        if (n > 0) {
            DBG("[http] recv %d bytes\n", n);
            if (ht.rawlen + n > HTTP_RESP_MAX) {
                snprintf(ht.err, sizeof ht.err, "HTTP response too large");
                ht.state = CDP_HTTP_ERROR;
                close(ht.fd);
                ht.fd = -1;
                return ht.state;
            }
            if (buf_ensure(&ht.raw, &ht.rawcap, ht.rawlen + n + 1) < 0) {
                snprintf(ht.err, sizeof ht.err, "out of memory");
                ht.state = CDP_HTTP_ERROR;
                close(ht.fd);
                ht.fd = -1;
                return ht.state;
            }
            memcpy(ht.raw + ht.rawlen, tmp, (size_t)n);
            ht.rawlen += n;
            {
                int fin = http_try_finish();
                if (fin == 1) {
                    DBG("[http] complete early, status=%d\n", ht.status);
                    ht.state = CDP_HTTP_DONE;
                    close(ht.fd);
                    ht.fd = -1;
                    return ht.state;
                }
                if (fin < 0) {
                    snprintf(ht.err, sizeof ht.err, "malformed HTTP response");
                    ht.state = CDP_HTTP_ERROR;
                    close(ht.fd);
                    ht.fd = -1;
                    return ht.state;
                }
            }
            continue;
        }
        if (n == 0) {                       /* server closed: response complete */
            DBG("[http] eof after %d bytes\n", ht.rawlen);
            if (ht.rawlen == 0) {
                snprintf(ht.err, sizeof ht.err, "empty HTTP response");
                ht.state = CDP_HTTP_ERROR;
            } else if (http_parse() == 0) {
                ht.state = CDP_HTTP_DONE;
            } else {
                ht.state = CDP_HTTP_ERROR;
            }
            close(ht.fd);
            ht.fd = -1;
            return ht.state;
        }
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) return ht.state;
        snprintf(ht.err, sizeof ht.err, "receive failed");
        ht.state = CDP_HTTP_ERROR;
        close(ht.fd);
        ht.fd = -1;
        return ht.state;
    }
    return ht.state;
}

/* ================================================================ */
/* /json/list parsing                                               */
/* ================================================================ */
int cdp_parse_targets(const char *json, CdpTarget *dst, int max)
{
    int i = 0, len, n = 0;
    char type[24];

    if (!json || !dst || max <= 0) return 0;
    len = (int)strlen(json);
    i = js_skip_ws(json, len, 0);
    if (i >= len || json[i] != '[') return 0;
    i++;
    while (i < len) {
        int vst, ve, olen;
        CdpTarget t;
        i = js_skip_ws(json, len, i);
        if (i >= len || json[i] == ']') break;
        if (json[i] == ',') { i++; continue; }
        if (json[i] != '{') break;
        vst = i;
        ve = js_skip_value(json, len, i);
        olen = ve - vst;
        memset(&t, 0, sizeof t);
        type[0] = 0;
        cdp_json_get_str(json + vst, olen, "type", type, (int)sizeof type);
        if (!strcmp(type, "page")) {
            cdp_json_get_str(json + vst, olen, "id", t.id, (int)sizeof t.id);
            cdp_json_get_str(json + vst, olen, "title", t.title, (int)sizeof t.title);
            cdp_json_get_str(json + vst, olen, "url", t.url, (int)sizeof t.url);
            cdp_json_get_str(json + vst, olen, "webSocketDebuggerUrl",
                             t.ws, (int)sizeof t.ws);
            t.is_page = 1;
            if (t.id[0] && t.ws[0]) {
                dst[n] = t;
                n++;
                if (n >= max) break;
            }
        }
        i = ve;
        if (ve <= vst) break;
    }
    return n;
}
