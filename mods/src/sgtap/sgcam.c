/* sgcam: camera relay of the printer's own RTSP server -> fragmented MP4 over HTTP, one viewer, printer idle only.
 *
 *   sgcam [-p HTTPPORT] [-u UDPPORT] [-r RTSPHOST] [-l LIVEDIR]
 *
 * It listens on HTTPPORT (default 8091) and does NOTHING with the camera until a viewer asks:
 *   GET /cam[?print=1]  the stream; without print=1 only while the printer is idle, with it also during a print ("let's try")
 *   (GET /cam         the stream (video/mp4, chunked): init segment, then one fragment per frame, from the first key frame on.
 *                    The answer headers carry X-Codec (avc1.PPCCLL) for MediaSource.addSourceBuffer.
 *   GET /status      {"idle":0|1,"busy":0}
 *   GET /            a small test page (MediaSource player)
 * Rules: without ?print=1 live only while the printer is idle (live.json job.active = 0, checked every second: a print
 * that starts ends the stream); with ?print=1 the stream also runs during a print; ONE viewer (a second one gets 409), the RTSP session is always closed with TEARDOWN
 * (viewer gone, print started, error, SIGTERM / SIGINT), nothing runs without a viewer.
 * The app's RTSP server (chitu, 127.0.0.1:554) only accepts "Transport: RTP/AVP/UDP;unicast;client_port=A-B" and sends UDP RTP
 * to that port; the packets are an Annex-B byte stream cut into fake FU-A packets (CAMERA): the bytes are
 * rebuilt, a frame ends when the RTP timestamp changes. Build: tools/build_sgcam.sh (printer glibc 2.28). */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop;
static const char *g_live = "/tmp/sgweb";
static const char *g_rtsp = NULL;        /* default: the printer's own address as the viewer reached it (the loopback does not work on this printer) */
static int g_allow_print;               /* set per viewer from the request */
static int g_http = 8091, g_udp = 40100, g_ls = -1;
static const char *g_csvdir = "/media/mmcblk0p2/sglog";
/* the timelapse files: a hidden folder on the big files partition (6 GB; the log partition has ~230 MB). The total of all .h264 files in it is
 * kept under TL_LIMIT_BYTES (2 GiB, the user's value): before each picture the OLDEST files (names start with the job's date, so name order = time order) are
 * deleted until the total fits; the file of the running job is never deleted. If the partition is not there the log folder is used. */
static const char *g_tldir = "/media/mmcblk0p3/.timelapse";
static const char *g_updir = "/media/mmcblk0p3";
#define TL_LIMIT_BYTES 2147483648LL
static unsigned g_tl_deleted;                  /* files deleted by the limit since sgcam started */
static char g_tl_lastdel[160];
static char g_host[48] = "";            /* the printer's own address as a viewer reached it (cached for the timelapse pictures) */
#define TL_PORT 8092

static int to_int(const char *s)       /* no atoi / strtol: GCC 15 maps them to __isoc23_* (missing in glibc 2.28) */
{
    int v = 0;
    while (*s == ' ')
        s++;
    while (*s >= '0' && *s <= '9')
        v = v * 10 + (*s++ - '0');
    return v;
}

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void on_sig(int s)
{
    (void)s;
    g_stop = 1;
}

/* 1 = a print job is active, 0 = idle, -1 = unknown (live.json missing / unreadable) */
static int printing(void)
{
    char path[200], buf[16384];
    FILE *f;
    size_t n;
    char *p;
    snprintf(path, sizeof path, "%s/live.json", g_live);
    if (!(f = fopen(path, "r")))
        return -1;
    n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    if (!(p = strstr(buf, "\"job\":{\"active\":")))
        return -1;
    return p[16] == '1';
}

/* ---- growing buffer + MP4 boxes ---- */
typedef struct {
    uint8_t *p;
    size_t n, cap;
} buf_t;

static void bgrow(buf_t *b, size_t add)
{
    if (b->n + add > b->cap) {
        size_t c = b->cap ? b->cap : 4096;
        while (c < b->n + add)
            c *= 2;
        b->p = realloc(b->p, c);
        if (!b->p)
            abort();
        b->cap = c;
    }
}
static void b8(buf_t *b, unsigned v)
{
    bgrow(b, 1);
    b->p[b->n++] = (uint8_t)v;
}
static void b16(buf_t *b, unsigned v)
{
    b8(b, v >> 8);
    b8(b, v);
}
static void b32(buf_t *b, uint32_t v)
{
    b16(b, v >> 16);
    b16(b, v & 0xffff);
}
static void bcopy_(buf_t *b, const void *d, size_t n)
{
    bgrow(b, n);
    memcpy(b->p + b->n, d, n);
    b->n += n;
}
static void bzero_n(buf_t *b, size_t n)
{
    while (n--)
        b8(b, 0);
}
static size_t box_begin(buf_t *b, const char *type)
{
    size_t pos = b->n;
    b32(b, 0);
    bcopy_(b, type, 4);
    return pos;
}
static void box_end(buf_t *b, size_t pos)
{
    uint32_t sz = (uint32_t)(b->n - pos);
    b->p[pos] = (uint8_t)(sz >> 24);
    b->p[pos + 1] = (uint8_t)(sz >> 16);
    b->p[pos + 2] = (uint8_t)(sz >> 8);
    b->p[pos + 3] = (uint8_t)sz;
}
static size_t full_box(buf_t *b, const char *type, unsigned ver, unsigned flags)
{
    size_t pos = box_begin(b, type);
    b8(b, ver);
    b8(b, flags >> 16);
    b8(b, flags >> 8);
    b8(b, flags);
    return pos;
}
static void matrix(buf_t *b)
{
    static const uint32_t m[9] = {0x00010000, 0, 0, 0, 0x00010000, 0, 0, 0, 0x40000000};
    for (int i = 0; i < 9; i++)
        b32(b, m[i]);
}

/* ---- SPS parsing (picture size) ---- */
typedef struct {
    const uint8_t *d;
    size_t n, pos;
} bits_t;
static unsigned rbit(bits_t *b)
{
    unsigned v = 0;
    if (b->pos / 8 < b->n)
        v = (b->d[b->pos / 8] >> (7 - b->pos % 8)) & 1;
    b->pos++;
    return v;
}
static unsigned rbits(bits_t *b, int n)
{
    unsigned v = 0;
    while (n--)
        v = (v << 1) | rbit(b);
    return v;
}
static unsigned rue(bits_t *b)
{
    int z = 0;
    while (!rbit(b) && z < 32 && b->pos / 8 < b->n)
        z++;
    return z ? (1u << z) - 1 + rbits(b, z) : 0;
}

/* nal = SPS including its header byte; 1 = size found */
static int sps_size(const uint8_t *nal, size_t len, int *w, int *h)
{
    uint8_t rb[256];
    size_t n = 0;
    if (len < 5 || len > 255)
        return 0;
    for (size_t i = 1; i < len; i++) {                    /* remove emulation prevention bytes */
        if (n >= 2 && rb[n - 1] == 0 && rb[n - 2] == 0 && nal[i] == 3)
            continue;
        rb[n++] = nal[i];
    }
    bits_t b = {rb, n, 0};
    unsigned prof = rbits(&b, 8);
    rbits(&b, 8);
    rbits(&b, 8);
    rue(&b);
    unsigned chroma = 1;
    if (prof == 100 || prof == 110 || prof == 122 || prof == 244 || prof == 44 || prof == 83 || prof == 86 || prof == 118 || prof == 128) {
        chroma = rue(&b);
        if (chroma == 3)
            rbit(&b);
        rue(&b);
        rue(&b);
        rbit(&b);
        if (rbit(&b))
            return 0;                                      /* scaling matrices: not parsed */
    }
    rue(&b);
    unsigned poc = rue(&b);
    if (poc == 0)
        rue(&b);
    else if (poc == 1)
        return 0;
    rue(&b);
    rbit(&b);
    unsigned wm = rue(&b) + 1, hm = rue(&b) + 1, fmo = rbit(&b);
    if (!fmo)
        rbit(&b);
    rbit(&b);
    unsigned cl = 0, cr = 0, ct = 0, cb = 0;
    if (rbit(&b)) {
        cl = rue(&b);
        cr = rue(&b);
        ct = rue(&b);
        cb = rue(&b);
    }
    unsigned cux = chroma == 0 || chroma == 3 ? 1 : 2, cuy = (chroma == 1 ? 2 : 1) * (2 - fmo);
    *w = (int)(wm * 16 - cux * (cl + cr));
    *h = (int)((2 - fmo) * hm * 16 - cuy * (ct + cb));
    return *w > 15 && *h > 15 && *w < 8192 && *h < 8192;
}

/* ---- the stream state ---- */
typedef struct {
    uint8_t sps[256], pps[256];
    int sps_n, pps_n, w, h;
    int init_sent;
    uint64_t dts;                                          /* decode time of the pending sample */
    uint32_t last_ts;
    int pend_n, pend_sync;                                 /* pending sample (waits for the next timestamp for its duration) */
    uint8_t *pend;
    size_t pend_cap;
    uint32_t seq;
    unsigned long frames, keys;
    int client;
    char codec[16];
    int failed;
} cam_t;

static int send_all(int fd, const void *d, size_t n)
{
    const uint8_t *p = d;
    while (n) {
        ssize_t r = send(fd, p, n, MSG_NOSIGNAL);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return 0;
        p += r;
        n -= (size_t)r;
    }
    return 1;
}

/* the same for a regular file (send only works on sockets: the timelapse file writes failed with ENOTSOCK) */
static int write_all(int fd, const void *d, size_t n)
{
    const uint8_t *p = d;
    while (n) {
        ssize_t r = write(fd, p, n);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            return 0;
        p += r;
        n -= (size_t)r;
    }
    return 1;
}

static int send_chunk(int fd, const void *d, size_t n)
{
    char h[24];
    int hl = snprintf(h, sizeof h, "%zx\r\n", n);
    return send_all(fd, h, (size_t)hl) && send_all(fd, d, n) && send_all(fd, "\r\n", 2);
}

static void build_init(cam_t *c, buf_t *o)
{
    size_t ftyp = box_begin(o, "ftyp"), moov, t, tk, md, mi, st, sd, av, ac;
    bcopy_(o, "isom", 4);
    b32(o, 512);
    bcopy_(o, "isomiso5avc1mp41", 16);
    box_end(o, ftyp);
    moov = box_begin(o, "moov");
    t = full_box(o, "mvhd", 0, 0);
    b32(o, 0); b32(o, 0); b32(o, 90000); b32(o, 0); b32(o, 0x00010000); b16(o, 0x0100); bzero_n(o, 10);
    matrix(o);
    bzero_n(o, 24);
    b32(o, 2);
    box_end(o, t);
    tk = box_begin(o, "trak");
    t = full_box(o, "tkhd", 0, 3);
    b32(o, 0); b32(o, 0); b32(o, 1); b32(o, 0); b32(o, 0); bzero_n(o, 8); b16(o, 0); b16(o, 0); b16(o, 0); b16(o, 0);
    matrix(o);
    b32(o, (uint32_t)c->w << 16); b32(o, (uint32_t)c->h << 16);
    box_end(o, t);
    md = box_begin(o, "mdia");
    t = full_box(o, "mdhd", 0, 0);
    b32(o, 0); b32(o, 0); b32(o, 90000); b32(o, 0); b16(o, 0x55c4); b16(o, 0);
    box_end(o, t);
    t = full_box(o, "hdlr", 0, 0);
    b32(o, 0); bcopy_(o, "vide", 4); bzero_n(o, 12); bcopy_(o, "Video\0", 6);
    box_end(o, t);
    mi = box_begin(o, "minf");
    t = full_box(o, "vmhd", 0, 1);
    b16(o, 0); bzero_n(o, 6);
    box_end(o, t);
    t = box_begin(o, "dinf");
    {
        size_t dr = full_box(o, "dref", 0, 0), u;
        b32(o, 1);
        u = full_box(o, "url ", 0, 1);
        box_end(o, u);
        box_end(o, dr);
    }
    box_end(o, t);
    st = box_begin(o, "stbl");
    sd = full_box(o, "stsd", 0, 0);
    b32(o, 1);
    av = box_begin(o, "avc1");
    bzero_n(o, 6); b16(o, 1); bzero_n(o, 16);
    b16(o, (unsigned)c->w); b16(o, (unsigned)c->h);
    b32(o, 0x00480000); b32(o, 0x00480000); b32(o, 0); b16(o, 1);
    bzero_n(o, 32);
    b16(o, 0x0018); b16(o, 0xffff);
    ac = box_begin(o, "avcC");
    b8(o, 1); b8(o, c->sps[1]); b8(o, c->sps[2]); b8(o, c->sps[3]); b8(o, 0xff);
    b8(o, 0xe1); b16(o, (unsigned)c->sps_n); bcopy_(o, c->sps, (size_t)c->sps_n);
    b8(o, 1); b16(o, (unsigned)c->pps_n); bcopy_(o, c->pps, (size_t)c->pps_n);
    box_end(o, ac);
    box_end(o, av);
    box_end(o, sd);
    {
        static const char *const empty[] = {"stts", "stsc", "stco"};
        for (int i = 0; i < 3; i++) {
            t = full_box(o, empty[i], 0, 0);
            b32(o, 0);
            box_end(o, t);
        }
    }
    t = full_box(o, "stsz", 0, 0);
    b32(o, 0); b32(o, 0);
    box_end(o, t);
    box_end(o, st);
    box_end(o, mi);
    box_end(o, md);
    box_end(o, tk);
    t = box_begin(o, "mvex");
    {
        size_t tr = full_box(o, "trex", 0, 0);
        b32(o, 1); b32(o, 1); b32(o, 0); b32(o, 0); b32(o, 0);
        box_end(o, tr);
    }
    box_end(o, t);
    box_end(o, moov);
}

/* one fragment for the pending sample with the given duration */
static int emit_fragment(cam_t *c, uint32_t dur)
{
    buf_t o = {0};
    size_t moof = box_begin(&o, "moof"), t, traf, off_pos, md;
    t = full_box(&o, "mfhd", 0, 0);
    b32(&o, ++c->seq);
    box_end(&o, t);
    traf = box_begin(&o, "traf");
    t = full_box(&o, "tfhd", 0, 0x020000);
    b32(&o, 1);
    box_end(&o, t);
    t = full_box(&o, "tfdt", 1, 0);
    b32(&o, (uint32_t)(c->dts >> 32)); b32(&o, (uint32_t)c->dts);
    box_end(&o, t);
    t = full_box(&o, "trun", 0, 0x000701);
    b32(&o, 1);
    off_pos = o.n;
    b32(&o, 0);
    b32(&o, dur);
    b32(&o, (uint32_t)c->pend_n);
    b32(&o, c->pend_sync ? 0x02000000u : 0x01010000u);
    box_end(&o, t);
    box_end(&o, traf);
    box_end(&o, moof);
    uint32_t doff = (uint32_t)(o.n + 8);
    o.p[off_pos] = (uint8_t)(doff >> 24); o.p[off_pos + 1] = (uint8_t)(doff >> 16);
    o.p[off_pos + 2] = (uint8_t)(doff >> 8); o.p[off_pos + 3] = (uint8_t)doff;
    md = box_begin(&o, "mdat");
    bcopy_(&o, c->pend, (size_t)c->pend_n);
    box_end(&o, md);
    int ok = send_chunk(c->client, o.p, o.n);
    free(o.p);
    c->dts += dur;
    c->frames++;
    return ok;
}

/* a complete access unit (Annex-B bytes): SPS / PPS are kept, the slices become one AVCC sample */
static void on_frame(cam_t *c, const uint8_t *d, size_t n, uint32_t ts, int corrupt)
{
    uint8_t *sample = malloc(n + 16);
    size_t sn = 0, i = 0;
    int idr = 0, vcl = 0;
    if (!sample)
        return;
    while (i + 3 < n) {
        size_t sc = 0;
        if (d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1)
            sc = 3;
        else if (i + 4 < n && d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 0 && d[i + 3] == 1)
            sc = 4;
        if (!sc) {
            i++;
            continue;
        }
        size_t s = i + sc, e = s;
        while (e + 2 < n && !(d[e] == 0 && d[e + 1] == 0 && (d[e + 2] == 1 || (d[e + 2] == 0 && e + 3 < n && d[e + 3] == 1))))
            e++;
        if (e + 2 >= n)
            e = n;
        if (e > s) {
            int type = d[s] & 0x1f;
            size_t len = e - s;
            if (type == 7 && len < sizeof c->sps) {
                if (!c->init_sent) { memcpy(c->sps, d + s, len); c->sps_n = (int)len; }
            } else if (type == 8 && len < sizeof c->pps) {
                if (!c->init_sent) { memcpy(c->pps, d + s, len); c->pps_n = (int)len; }
            } else if (type == 5 || type == 1) {
                sample[sn++] = (uint8_t)(len >> 24); sample[sn++] = (uint8_t)(len >> 16);
                sample[sn++] = (uint8_t)(len >> 8); sample[sn++] = (uint8_t)len;
                memcpy(sample + sn, d + s, len);
                sn += len;
                vcl = 1;
                if (type == 5)
                    idr = 1;
            }
        }
        i = e > i ? e : i + 1;
    }
    if (!vcl || (corrupt && idr)) {
        free(sample);
        return;
    }
    if (!c->init_sent) {                                   /* wait for the first key frame with SPS + PPS known */
        if (!idr || !c->sps_n || !c->pps_n) {
            free(sample);
            return;
        }
        if (!sps_size(c->sps, (size_t)c->sps_n, &c->w, &c->h)) {
            c->w = 1280;
            c->h = 720;
        }
        snprintf(c->codec, sizeof c->codec, "avc1.%02x%02x%02x", c->sps[1], c->sps[2], c->sps[3]);
        c->init_sent = 1;                                  /* the HTTP headers + init segment go out from the caller */
    }
    if (c->pend_n) {                                       /* the pending sample's duration = this timestamp - its own */
        uint32_t dur = ts - c->last_ts;
        if (dur == 0 || dur > 90000)
            dur = 3000;
        if (!emit_fragment(c, dur))
            c->failed = 1;
    }
    if (sn > c->pend_cap) {
        c->pend = realloc(c->pend, sn);
        c->pend_cap = sn;
    }
    memcpy(c->pend, sample, sn);
    c->pend_n = (int)sn;
    c->pend_sync = idr;
    c->last_ts = ts;
    if (idr)
        c->keys++;
    free(sample);
}

/* ---- RTSP client ---- */
static int rtsp_cmd(int fd, const char *method, const char *url, int cseq, const char *sess, const char *hdr, char *resp, size_t rn)
{
    char req[600];
    int n;
    if (sess && sess[0])
        n = snprintf(req, sizeof req, "%s %s RTSP/1.0\r\nCSeq: %d\r\nSession: %s\r\n%s\r\n", method, url, cseq, sess, hdr);
    else
        n = snprintf(req, sizeof req, "%s %s RTSP/1.0\r\nCSeq: %d\r\n%s\r\n", method, url, cseq, hdr);
    if (!send_all(fd, req, (size_t)n))
        return 0;
    fprintf(stderr, "sgcam: -> %s\n", method);
    size_t got = 0;
    double t0 = now_s();
    resp[0] = 0;
    while (now_s() - t0 < 3.0 && got < rn - 1) {
        struct pollfd pf = {fd, POLLIN, 0};
        if (poll(&pf, 1, 200) <= 0)
            continue;
        ssize_t r = recv(fd, resp + got, rn - 1 - got, 0);
        if (r <= 0)
            return 0;
        got += (size_t)r;
        resp[got] = 0;
        char *he = strstr(resp, "\r\n\r\n");
        if (he) {
            char *cl = strcasestr(resp, "Content-Length:");
            size_t body = cl && cl < he ? (size_t)to_int(cl + 15) : 0;
            if (got >= (size_t)(he - resp) + 4 + body) {
                char *eol = strchr(resp, '\r');
                fprintf(stderr, "sgcam: <- %.*s\n", eol ? (int)(eol - resp) : 40, resp);
                return 1;
            }
        }
    }
    return strstr(resp, "\r\n\r\n") != NULL;
}

static void fail(int cli, const char *line, const char *msg)
{
    char h[300];
    int n = snprintf(h, sizeof h, "HTTP/1.1 %s\r\nConnection: close\r\nAccess-Control-Allow-Origin: *\r\nContent-Length: %zu\r\n\r\n%s", line, strlen(msg), msg);
    send_all(cli, h, (size_t)n);
}

static int g_ts = -1;                          /* trigger socket */
static pid_t g_child;
static char tl_base[200] = "";
static unsigned tl_frames, tl_skipped, tl_failed;
static int tl_layer = -1;
static double g_ideal;                         /* viewer path: the moment the picture should show (now_s clock); 0 = none */
static uint8_t *g_cand;                        /* viewer path: the last key frame before g_ideal (SPS+PPS+IDR), kept in case it is nearer than the next one */
static size_t g_cand_n;
static double g_cand_t;
static double g_trig_t;                        /* child path: when the trigger datagram arrived (for the lag log) */
static long g_lead_ms;                         /* the lead of the last datagram: ms from the datagram to the moment the picture should show */
static int g_pend;                             /* a timelapse trigger waits for the next key frame of a running viewer stream */
static const char *tl_dir(void);               /* the timelapse folder */
static void tl_path(char *out, size_t n);       /* <timelapse folder>/<job>.h264 */
static long long tl_total(int enforce);        /* total bytes of the timelapse files; enforce = delete the oldest ones above the limit */
static int tl_parse(char *m, ssize_t r);       /* "T <layer> <lead_ms> <base>" -> tl_base / tl_layer (job change resets the counters); 1 = valid */
static int au_scan(const uint8_t *d, size_t n, uint8_t *hdr, size_t *hn, size_t hcap);
static void tl_status(char *out, size_t n);
static int send_all(int fd, const void *d, size_t n);
static int read_request(int fd, char *req, size_t n, double maxs);
static void http_reply(int fd, int code, const char *type, const char *body);

/* a second viewer while one is streaming: 409 at once (checked from the stream loop); /status still answers (busy = 1) */
static void reject_others(void)
{
    struct pollfd pf = {g_ls, POLLIN, 0};
    while (poll(&pf, 1, 0) > 0) {
        int x = accept(g_ls, NULL, NULL);
        char rq[512] = "";
        if (x < 0)
            break;
        struct timeval tv = {1, 0};
        setsockopt(x, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        if (read_request(x, rq, sizeof rq, 0.25) && strncmp(rq, "GET /status ", 12) == 0)
            http_reply(x, 200, "application/json", "{\"idle\":0,\"busy\":1}");
        else if (strncmp(rq, "GET /tl ", 8) == 0) {
            char j[600];
            tl_status(j, sizeof j);
            http_reply(x, 200, "application/json", j);
        }
        else if (strncmp(rq, "OPTIONS ", 8) == 0)
            http_reply(x, 204, "text/plain", "");
        else
            fail(x, "409 Conflict", "another viewer is already watching");
        close(x);
    }
}

static void serve_stream(int cli)
{
    cam_t c;
    char url[80], turl[100], resp[2048], sess[80] = "", hdr[160];
    int rt = -1, us = -1, cseq = 1, playing = 0;
    uint8_t *frame = NULL;
    size_t fn = 0, fcap = 0;
    memset(&c, 0, sizeof c);
    c.client = cli;
    char host[48];
    if (g_rtsp) {
        snprintf(host, sizeof host, "%s", g_rtsp);
    } else {
        struct sockaddr_in la;
        socklen_t ll = sizeof la;
        if (getsockname(cli, (struct sockaddr *)&la, &ll) != 0 || !inet_ntop(AF_INET, &la.sin_addr, host, sizeof host))
            snprintf(host, sizeof host, "127.0.0.1");
    }
    snprintf(g_host, sizeof g_host, "%s", host);
    snprintf(url, sizeof url, "rtsp://%s:554/video", host);
    us = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    int up = g_udp, bound = 0;
    for (int k = 0; k < 20 && !bound; k++, up += 2) {
        a.sin_port = htons((uint16_t)up);
        bound = bind(us, (struct sockaddr *)&a, sizeof a) == 0;
    }
    up -= 2;
    int rcvbuf = 1 << 20;
    setsockopt(us, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof rcvbuf);
    if (!bound) {
        fail(cli, "500 Internal Server Error", "no free UDP port");
        goto out;
    }
    fprintf(stderr, "sgcam: viewer: udp port %d\n", up);
    rt = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in ra = {0};
    ra.sin_family = AF_INET;
    ra.sin_port = htons(554);
    inet_pton(AF_INET, host, &ra.sin_addr);
    int cr = connect(rt, (struct sockaddr *)&ra, sizeof ra);
    fprintf(stderr, "sgcam: connect %d\n", cr);
    if (cr != 0 || !rtsp_cmd(rt, "OPTIONS", url, cseq++, NULL, "", resp, sizeof resp) ||
        !rtsp_cmd(rt, "DESCRIBE", url, cseq++, NULL, "Accept: application/sdp\r\n", resp, sizeof resp) || !strstr(resp, "H264")) {
        fail(cli, "502 Bad Gateway", "camera server did not answer");
        goto out;
    }
    snprintf(hdr, sizeof hdr, "Transport: RTP/AVP/UDP;unicast;client_port=%d-%d\r\n", up, up + 1);
    snprintf(turl, sizeof turl, "%s/track0", url);
    if (!rtsp_cmd(rt, "SETUP", turl, cseq++, NULL, hdr, resp, sizeof resp) || !strstr(resp, " 200")) {
        fail(cli, "502 Bad Gateway", "SETUP failed");
        goto out;
    }
    char *s = strcasestr(resp, "Session:");
    if (s) {
        s += 8;
        while (*s == ' ')
            s++;
        size_t k = 0;
        while (s[k] && s[k] != '\r' && s[k] != ';' && k < sizeof sess - 1) {
            sess[k] = s[k];
            k++;
        }
        sess[k] = 0;
    }
    playing = 1;                                           /* from here a TEARDOWN is owed, whatever PLAY answers */
    if (!rtsp_cmd(rt, "PLAY", url, cseq++, sess, "", resp, sizeof resp)) {
        fail(cli, "502 Bad Gateway", "PLAY failed");
        goto out;
    }
    double t_play = now_s(), t_chk = t_play, t_last_rx = t_play;
    int hdr_sent = 0, lastseq = -1, corrupt = 0, haveTs = 0;
    uint32_t lastTs = 0;
    unsigned long lost = 0, pk = 0;
    uint8_t dg[2048];
    while (!g_stop && !c.failed) {
        double t = now_s();
        reject_others();
        if (t - t_chk >= 1.0) {                            /* idle only; a viewer that closed the page is seen by the send failing (30 fps) */
            t_chk = t;
            if (!g_allow_print && printing() != 0) {
                fprintf(stderr, "sgcam: printer not idle: stream ends\n");
                break;
            }
        }
        if (!hdr_sent && t - t_play > 8.0) {
            fail(cli, "504 Gateway Timeout", "no key frame from the camera in 8 s");
            break;
        }
        if (t - t_last_rx > 5.0) {
            fprintf(stderr, "sgcam: no packets for 5 s: stream ends\n");
            if (!hdr_sent)
                fail(cli, "504 Gateway Timeout", "the camera sends nothing");
            break;
        }
        struct pollfd pfv[2] = {{us, POLLIN, 0}, {g_ts, POLLIN, 0}};
        if (poll(pfv, g_ts >= 0 ? 2 : 1, 200) <= 0)
            continue;
        if (g_ts >= 0 && (pfv[1].revents & POLLIN)) {      /* timelapse triggers while watching: the picture comes from THIS stream */
            char tm[300];
            ssize_t tr;
            while ((tr = recv(g_ts, tm, sizeof tm - 1, MSG_DONTWAIT)) > 0) {
                if (!tl_parse(tm, tr))
                    continue;
                if (g_pend)
                    tl_skipped++;
                else {
                    tl_total(1);
                    g_pend = 1;
                    g_ideal = t + (double)g_lead_ms / 1000.0;
                    g_cand_n = 0;
                }
            }
        }
        if (!(pfv[0].revents & POLLIN))
            continue;
        ssize_t r = recv(us, dg, sizeof dg, 0);
        if (r < 14)
            continue;
        t_last_rx = t;
        pk++;
        int seq = (dg[2] << 8) | dg[3];
        if (lastseq >= 0 && seq != ((lastseq + 1) & 0xffff)) {
            lost += (unsigned long)((seq - lastseq - 1) & 0xffff);
            corrupt = 1;
        }
        lastseq = seq;
        uint32_t ts = ((uint32_t)dg[4] << 24) | ((uint32_t)dg[5] << 16) | ((uint32_t)dg[6] << 8) | dg[7];
        if (haveTs && ts != lastTs) {
            if (g_pend && fn && c.init_sent && !corrupt) {     /* the pending timelapse picture = the key frame of this stream nearest to the ideal moment */
                uint8_t hb[600], sh[600];
                size_t hn = 0, shn = 0;
                int m = au_scan(frame, fn, hb, &hn, sizeof hb);
                if (m & 1) {
                    static const uint8_t sc4[4] = {0, 0, 0, 1};
                    const uint8_t *wp = NULL;
                    size_t wn = 0;
                    if (!(m & 2) || !(m & 4)) {
                        memcpy(sh, sc4, 4); memcpy(sh + 4, c.sps, (size_t)c.sps_n); shn = 4 + (size_t)c.sps_n;
                        memcpy(sh + shn, sc4, 4); memcpy(sh + shn + 4, c.pps, (size_t)c.pps_n); shn += 4 + (size_t)c.pps_n;
                    }
                    if (t < g_ideal) {                              /* too early: keep it as the candidate and wait for the next one */
                        if (!g_cand)
                            g_cand = malloc((size_t)1 << 21);
                        if (g_cand && shn + fn <= ((size_t)1 << 21)) {
                            memcpy(g_cand, sh, shn);
                            memcpy(g_cand + shn, frame, fn);
                            g_cand_n = shn + fn;
                            g_cand_t = t;
                        }
                    } else {
                        char path[320];
                        int ok = 0, fd;
                        if (g_cand_n && (g_ideal - g_cand_t) < (t - g_ideal)) {
                            wp = g_cand;                            /* the earlier key frame is nearer */
                            wn = g_cand_n;
                        }
                        tl_path(path, sizeof path);
                        fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
                        if (fd >= 0) {
                            ok = wp ? write_all(fd, wp, wn) : ((!shn || write_all(fd, sh, shn)) && write_all(fd, frame, fn));
                            close(fd);
                        }
                        fprintf(stderr, "sgcam: timelapse picture %s from the live view, %+.0f ms from the ideal moment\n", ok ? "saved" : "FAILED",
                                (wp ? g_cand_t - g_ideal : t - g_ideal) * 1000.0);
                        if (ok)
                            tl_frames++;
                        else
                            tl_failed++;
                        g_pend = 0;
                        g_cand_n = 0;
                    }
                }
            }
            on_frame(&c, frame, fn, lastTs, corrupt);
            fn = 0;
            corrupt = 0;
            if (c.init_sent && !hdr_sent) {                /* first key frame seen: headers + init segment */
                char h[400];
                int hl = snprintf(h, sizeof h,
                                  "HTTP/1.1 200 OK\r\nContent-Type: video/mp4\r\nTransfer-Encoding: chunked\r\nCache-Control: no-store\r\n"
                                  "Access-Control-Allow-Origin: *\r\nAccess-Control-Expose-Headers: X-Codec, X-Size\r\nX-Codec: %s\r\nX-Size: %dx%d\r\n"
                                  "Connection: close\r\n\r\n",
                                  c.codec, c.w, c.h);
                buf_t init = {0};
                build_init(&c, &init);
                int ok = send_all(cli, h, (size_t)hl) && send_chunk(cli, init.p, init.n);
                free(init.p);
                if (!ok)
                    break;
                hdr_sent = 1;
                fprintf(stderr, "sgcam: stream started (%s %dx%d) %.2f s after PLAY\n", c.codec, c.w, c.h, now_s() - t_play);
            }
        }
        lastTs = ts;
        haveTs = 1;
        int off = 12 + 4 * (dg[0] & 15);
        const uint8_t *src = dg + off;
        size_t add = (size_t)r - (size_t)off;
        int first = 0;
        if (dg[off] == 0x1c && r > off + 2) {              /* the app's fake FU-A: rebuild the original byte stream */
            first = (dg[off + 1] & 0x80) != 0;
            src = dg + off + 2;
            add -= 2;
        }
        if (fn + add + 1 > fcap) {
            if (fn + add + 1 > ((size_t)1 << 21)) {        /* a frame above 2 MB cannot be right */
                fn = 0;
                continue;
            }
            fcap = (fn + add + 1) * 2;
            frame = realloc(frame, fcap);
            if (!frame)
                abort();
        }
        if (first)
            frame[fn++] = (uint8_t)((dg[off] & 0xe0) | (dg[off + 1] & 0x1f));
        memcpy(frame + fn, src, add);
        fn += add;
    }
    fprintf(stderr, "sgcam: viewer done: %lu frames, %lu key frames, %lu packets, %lu lost\n", c.frames, c.keys, pk, lost);
out:
    if (rt >= 0) {
        if (playing) {                                     /* ALWAYS close the camera session */
            rtsp_cmd(rt, "TEARDOWN", url, cseq++, sess, "", resp, sizeof resp);
            fprintf(stderr, "sgcam: TEARDOWN sent\n");
        }
        close(rt);
    }
    if (us >= 0)
        close(us);
    free(frame);
    free(c.pend);
}


/* ---- TIMELAPSE: libsgtap sends "T <layer> <job base>" to 127.0.0.1:8092 in the wait after each retract (only when the switch was on at the
 * job start and the plate is above 40 mm). A child process (nice 19, hard 6 s alarm) takes the next key frame of the camera stream and appends it to
 * <csvdir>/<job base>.h264 (an all-intra Annex-B file: SPS + PPS + IDR per picture; ffmpeg -framerate 30 -i X.h264 -c copy X.mp4). Nothing waits for it:
 * a trigger that comes while the previous picture is still being taken is counted as skipped. The camera session is always closed with TEARDOWN. */

static int own_host(char *host, size_t n)
{
    struct sockaddr_in a, l;
    socklen_t ll = sizeof l;
    int s2;
    if (g_host[0] && strcmp(g_host, "127.0.0.1") != 0) {
        snprintf(host, n, "%s", g_host);
        return 1;
    }
    s2 = socket(AF_INET, SOCK_DGRAM, 0);
    if (s2 < 0)
        return 0;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons(9);
    inet_pton(AF_INET, "192.0.2.1", &a.sin_addr);       /* nothing is sent: connect only picks the source address */
    if (connect(s2, (struct sockaddr *)&a, sizeof a) != 0 || getsockname(s2, (struct sockaddr *)&l, &ll) != 0 ||
        !inet_ntop(AF_INET, &l.sin_addr, host, (socklen_t)n)) {
        close(s2);
        return 0;
    }
    close(s2);
    return 1;
}

/* NAL types of an access unit: bit 7 / 8 / 5; the SPS / PPS NALs (with start codes) are appended to hdr */
static int au_scan(const uint8_t *d, size_t n, uint8_t *hdr, size_t *hn, size_t hcap)
{
    size_t i = 0;
    int mask = 0;
    while (i + 3 < n) {
        size_t sc = 0;
        if (d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 1)
            sc = 3;
        else if (i + 4 < n && d[i] == 0 && d[i + 1] == 0 && d[i + 2] == 0 && d[i + 3] == 1)
            sc = 4;
        if (!sc) {
            i++;
            continue;
        }
        size_t s = i + sc, e = s;
        while (e + 2 < n && !(d[e] == 0 && d[e + 1] == 0 && (d[e + 2] == 1 || (d[e + 2] == 0 && e + 3 < n && d[e + 3] == 1))))
            e++;
        if (e + 2 >= n)
            e = n;
        if (e > s) {
            int type = d[s] & 0x1f;
            if (type == 5)
                mask |= 1;
            if ((type == 7 || type == 8) && *hn + 4 + (e - s) <= hcap) {
                mask |= type == 7 ? 2 : 4;
                hdr[(*hn)++] = 0; hdr[(*hn)++] = 0; hdr[(*hn)++] = 0; hdr[(*hn)++] = 1;
                memcpy(hdr + *hn, d + s, e - s);
                *hn += e - s;
            }
        }
        i = e > i ? e : i + 1;
    }
    return mask;
}

/* one picture: 0 = saved, else failed */
static int grab_frame(const char *outpath)
{
    char host[48], url[80], turl[100], resp[2048], sess[80] = "", hdr[160];
    int rt = -1, us = -1, cseq = 1, playing = 0, result = 1;
    uint8_t *frame = NULL, dg[2048], sh[600];
    size_t fn = 0, fcap = 0, shn = 0;
    int haveTs = 0, corrupt = 0, lastseq = -1, n_au = 0, n_idr = 0, n_bad = 0, n_pk = 0;
    uint32_t lastTs = 0;
    if (!own_host(host, sizeof host))
        return 1;
    snprintf(url, sizeof url, "rtsp://%s:554/video", host);
    us = socket(AF_INET, SOCK_DGRAM, 0);
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    int up = g_udp + 40, bound = 0;                          /* own port range: never the viewer's */
    for (int k = 0; k < 20 && !bound; k++, up += 2) {
        a.sin_port = htons((uint16_t)up);
        bound = bind(us, (struct sockaddr *)&a, sizeof a) == 0;
    }
    up -= 2;
    if (!bound)
        goto out;
    {
        int rcv = 1 << 20;                                   /* a low-priority process must not lose the big key frame burst */
        setsockopt(us, SOL_SOCKET, SO_RCVBUF, &rcv, sizeof rcv);
    }
    rt = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in ra;
    memset(&ra, 0, sizeof ra);
    ra.sin_family = AF_INET;
    ra.sin_port = htons(554);
    inet_pton(AF_INET, host, &ra.sin_addr);
    if (connect(rt, (struct sockaddr *)&ra, sizeof ra) != 0 || !rtsp_cmd(rt, "OPTIONS", url, cseq++, NULL, "", resp, sizeof resp) ||
        !rtsp_cmd(rt, "DESCRIBE", url, cseq++, NULL, "Accept: application/sdp\r\n", resp, sizeof resp) || !strstr(resp, "H264"))
        goto out;
    snprintf(hdr, sizeof hdr, "Transport: RTP/AVP/UDP;unicast;client_port=%d-%d\r\n", up, up + 1);
    snprintf(turl, sizeof turl, "%s/track0", url);
    if (!rtsp_cmd(rt, "SETUP", turl, cseq++, NULL, hdr, resp, sizeof resp) || !strstr(resp, " 200"))
        goto out;
    char *p = strcasestr(resp, "Session:");
    if (p) {
        p += 8;
        while (*p == ' ')
            p++;
        size_t k = 0;
        while (p[k] && p[k] != '\r' && p[k] != ';' && k < sizeof sess - 1) {
            sess[k] = p[k];
            k++;
        }
        sess[k] = 0;
    }
    playing = 1;
    if (!rtsp_cmd(rt, "PLAY", url, cseq++, sess, "", resp, sizeof resp))
        goto out;
    double t0 = now_s();
    while (now_s() - t0 < 8.0 && result) {
        struct pollfd pf = {us, POLLIN, 0};
        if (poll(&pf, 1, 200) <= 0)
            continue;
        ssize_t r = recv(us, dg, sizeof dg, 0);
        if (r < 14)
            continue;
        int seq = (dg[2] << 8) | dg[3];
        n_pk++;
        if (lastseq >= 0 && seq != ((lastseq + 1) & 0xffff))
            corrupt = 1;
        lastseq = seq;
        uint32_t ts = ((uint32_t)dg[4] << 24) | ((uint32_t)dg[5] << 16) | ((uint32_t)dg[6] << 8) | dg[7];
        if (haveTs && ts != lastTs) {                        /* a whole access unit */
            size_t hn = 0;
            uint8_t hb[600];
            int m = fn ? au_scan(frame, fn, hb, &hn, sizeof hb) : 0;
            n_au++;
            n_idr += m & 1;
            n_bad += (m & 1) && corrupt;
            if (m & 6) {                                     /* keep the newest SPS + PPS */
                memcpy(sh, hb, hn);
                shn = hn;
            }
            if ((m & 1) && !corrupt && shn) {
                int fd = open(outpath, O_WRONLY | O_CREAT | O_APPEND, 0644);
                if (fd >= 0) {
                    int ok = 1;
                    if (!(m & 2) || !(m & 4))
                        ok = write_all(fd, sh, shn);
                    ok = ok && write_all(fd, frame, fn);
                    close(fd);
                    result = ok ? 0 : 1;
                    if (result == 0)
                        break;
                }
            }
            fn = 0;
            corrupt = 0;
        }
        lastTs = ts;
        haveTs = 1;
        int off = 12 + 4 * (dg[0] & 15);
        const uint8_t *src = dg + off;
        size_t add = (size_t)r - (size_t)off;
        int first = 0;
        if (dg[off] == 0x1c && r > off + 2) {
            first = (dg[off + 1] & 0x80) != 0;
            src = dg + off + 2;
            add -= 2;
        }
        if (fn + add + 1 > fcap) {
            if (fn + add + 1 > ((size_t)1 << 21)) {
                fn = 0;
                continue;
            }
            fcap = (fn + add + 1) * 2;
            frame = realloc(frame, fcap);
            if (!frame)
                abort();
        }
        if (first)
            frame[fn++] = (uint8_t)((dg[off] & 0xe0) | (dg[off + 1] & 0x1f));
        memcpy(frame + fn, src, add);
        fn += add;
    }
out:
    fprintf(stderr, "sgcam: timelapse picture %s %.0f ms after the trigger (pk %d, au %d, key %d, damaged key %d)\n", result ? "FAILED" : "saved",
            (now_s() - g_trig_t) * 1000.0, n_pk, n_au, n_idr, n_bad);
    if (rt >= 0) {
        if (playing)
            rtsp_cmd(rt, "TEARDOWN", url, cseq++, sess, "", resp, sizeof resp);
        close(rt);
    }
    if (us >= 0)
        close(us);
    free(frame);
    return result;
}

static const char *tl_dir(void)
{
    static int ok = -1;
    static double chk;
    double t = now_s();
    if (ok < 0 || t - chk > 30) {
        struct statvfs sv;
        chk = t;
        ok = 0;
        if ((mkdir(g_tldir, 0755) == 0 || errno == EEXIST) && statvfs(g_tldir, &sv) == 0 &&
            (long long)sv.f_blocks * (long long)sv.f_frsize > (100LL << 20))
            ok = 1;
    }
    return ok ? g_tldir : g_csvdir;
}

static void tl_path(char *out, size_t n)
{
    snprintf(out, n, "%s/%s.h264", tl_dir(), tl_base);
}

static long long tl_total(int enforce)
{
    static char names[400][128];
    static long long sz[400];
    char path[320], cur[260];
    int n = 0;
    long long total = 0;
    struct dirent *e;
    DIR *d = opendir(tl_dir());
    if (!d)
        return 0;
    while ((e = readdir(d)) != NULL && n < 400) {
        size_t l = strlen(e->d_name);
        if (l <= 5 || l >= 127 || strcmp(e->d_name + l - 5, ".h264") != 0)
            continue;
        snprintf(path, sizeof path, "%s/%s", tl_dir(), e->d_name);
        int fd = open(path, O_RDONLY);
        off_t end = 0;
        if (fd >= 0) {
            end = lseek(fd, 0, SEEK_END);
            close(fd);
        }
        sz[n] = end > 0 ? (long long)end : 0;
        total += sz[n];
        memcpy(names[n], e->d_name, l + 1);
        n++;
    }
    closedir(d);
    if (!enforce)
        return total;
    snprintf(cur, sizeof cur, "%s.h264", tl_base);
    while (total > TL_LIMIT_BYTES) {
        int pick = -1;
        for (int i = 0; i < n; i++)
            if (names[i][0] && strcmp(names[i], cur) != 0 && (pick < 0 || strcmp(names[i], names[pick]) < 0))
                pick = i;
        if (pick < 0)
            break;                                      /* only the running job is left: nothing more to delete */
        snprintf(path, sizeof path, "%s/%s", tl_dir(), names[pick]);
        if (unlink(path) != 0)
            break;
        fprintf(stderr, "sgcam: timelapse limit: deleted the oldest file %s (%lld bytes)\n", names[pick], sz[pick]);
        total -= sz[pick];
        g_tl_deleted++;
        snprintf(g_tl_lastdel, sizeof g_tl_lastdel, "%s", names[pick]);
        names[pick][0] = 0;
    }
    return total;
}

static void tl_reap(void)
{
    int st;
    if (g_child > 0 && waitpid(g_child, &st, WNOHANG) == g_child) {
        g_child = 0;
        if (WIFEXITED(st) && WEXITSTATUS(st) == 0)
            tl_frames++;
        else
            tl_failed++;
    }
}

static int tl_parse(char *m, ssize_t r)
{
    int layer = 0;
    long lead;
    const char *p, *b;
    m[r] = 0;
    if (m[0] != 'T' || m[1] != ' ')
        return 0;
    p = m + 2;
    while (*p >= '0' && *p <= '9')
        layer = layer * 10 + (*p++ - '0');
    if (*p++ != ' ' || !*p)
        return 0;
    lead = 0;
    {
        const char *q = p;                                  /* "<lead_ms> " is optional (the old library sends none) */
        long v = 0;
        while (*q >= '0' && *q <= '9')
            v = v * 10 + (*q++ - '0');
        if (q > p && *q == ' ' && q[1]) {
            lead = v;
            p = q + 1;
        }
    }
    b = p;
    for (const char *q = b; *q; q++)
        if (*q == '/' || *q == '"' || *q == '\\' || (unsigned char)*q < 32)
            return 0;
    if (strcmp(b, tl_base) != 0) {                          /* a new job */
        snprintf(tl_base, sizeof tl_base, "%s", b);
        tl_frames = tl_skipped = tl_failed = 0;
    }
    tl_layer = layer;
    g_lead_ms = lead;
    return 1;
}

static void tl_trigger(void)
{
    char m[300], path[320];
    ssize_t r;
    while ((r = recv(g_ts, m, sizeof m - 1, MSG_DONTWAIT)) > 0) {
        if (!tl_parse(m, r))
            continue;
        tl_reap();
        if (g_child > 0) {
            tl_skipped++;
            continue;
        }
        tl_path(path, sizeof path);
        tl_total(1);
        g_trig_t = now_s();
        g_child = fork();
        if (g_child == 0) {
            if (nice(19) < 0) {}
            alarm(10);
            _exit(grab_frame(path) == 0 ? 0 : 1);
        }
        if (g_child < 0) {
            g_child = 0;
            tl_failed++;
        }
    }
}

static void tl_status(char *out, size_t n)
{
    struct statvfs sv;
    char path[320];
    long long bytes = 0, freemb = -1;
    tl_path(path, sizeof path);
    if (tl_base[0]) {                                       /* no stat: glibc 2.28 has it only in libc_nonshared */
        int fd = open(path, O_RDONLY);
        if (fd >= 0) {
            off_t e = lseek(fd, 0, SEEK_END);
            bytes = e > 0 ? (long long)e : 0;
            close(fd);
        }
    }
    if (statvfs(tl_dir(), &sv) == 0)
        freemb = (long long)sv.f_bavail * (long long)sv.f_frsize / 1048576;
    char fp[320];
    snprintf(fp, sizeof fp, "%s/TIMELAPSE", g_csvdir);
    snprintf(out, n, "{\"on\":%d,\"job\":\"%s\",\"frames\":%u,\"skipped\":%u,\"failed\":%u,\"layer\":%d,\"bytes\":%lld,\"free_mb\":%lld,\"busy\":%d,"
             "\"dir\":\"%s\",\"total_mb\":%lld,\"limit_mb\":%lld,\"deleted\":%u,\"last_deleted\":\"%s\"}",
             access(fp, F_OK) == 0, tl_base, tl_frames, tl_skipped, tl_failed, tl_layer, bytes, freemb, g_child > 0,
             tl_dir(), tl_total(0) / 1048576, TL_LIMIT_BYTES / 1048576, g_tl_deleted, g_tl_lastdel);
}

/* ---- 64-bit chunked file upload (POST /upload) for >2 GB .ctb/.goo files ----
 * Stock chitu's /uploadFile/upload parses TotalSize/Offset with 32-bit strtol() (max 2048 MB - 1).
 * This endpoint writes chunks with open64/lseek64/O_LARGEFILE directly to /media/mmcblk0p3/.up_<uuid>.tmp,
 * verifies MD5 in C on completion, and atomically renames to /media/mmcblk0p3/<name>. Authenticated via
 * sgwebd (127.0.0.1:8080 GET /api/session with X-SG-Token). */
static char g_up_tok[48];
static double g_up_tok_t;
static char g_up_uuid[48];
static double g_up_t;
static uint8_t g_up_buf[65536];

static int parse_u64(const char *s, uint64_t *out)
{
    uint64_t v = 0;
    if (!s || *s < '0' || *s > '9')
        return 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9')
            return 0;
        uint64_t d = (uint64_t)(*s - '0');
        if (v > (UINT64_MAX - d) / 10u)
            return 0;
        v = v * 10u + d;
    }
    *out = v;
    return 1;
}

static int hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int is_lower_hex(const char *s, size_t minl, size_t maxl)
{
    size_t n = strlen(s);
    if (n < minl || n > maxl)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (!((s[i] >= '0' && s[i] <= '9') || (s[i] >= 'a' && s[i] <= 'f')))
            return 0;
    return 1;
}

static int up_name_ok(const char *n)
{
    size_t l = strlen(n);
    if (l < 5 || l > 180 || n[0] == '.')
        return 0;
    for (size_t i = 0; i < l; i++) {
        unsigned char c = (unsigned char)n[i];
        if (c < 0x20 || c == 0x7f || c == '/' || c == '\\')
            return 0;
    }
    if (strstr(n, ".."))
        return 0;
    const char *ext = n + l - 4;
    return strcasecmp(ext, ".ctb") == 0 || strcasecmp(ext, ".goo") == 0;
}

static int q_param(const char *q, const char *key, char *out, size_t cap)
{
    size_t kl = strlen(key);
    const char *p = q;
    while (p && *p) {
        const char *amp = strchr(p, '&');
        size_t len = amp ? (size_t)(amp - p) : strlen(p);
        if (len > kl && strncmp(p, key, kl) == 0 && p[kl] == '=') {
            const char *v = p + kl + 1;
            size_t vl = len - kl - 1, o = 0;
            for (size_t i = 0; i < vl && o + 1 < cap; i++) {
                if (v[i] == '%' && i + 2 < vl) {
                    int h1 = hex_val(v[i + 1]), h2 = hex_val(v[i + 2]);
                    if (h1 >= 0 && h2 >= 0) {
                        out[o++] = (char)((h1 << 4) | h2);
                        i += 2;
                        continue;
                    }
                } else if (v[i] == '+') {
                    out[o++] = ' ';
                    continue;
                }
                out[o++] = v[i];
            }
            out[o] = 0;
            return 1;
        }
        p = amp ? amp + 1 : NULL;
    }
    return 0;
}

static int hdr_val(const char *req, size_t hdr_len, const char *name, char *out, size_t cap)
{
    size_t nl = strlen(name);
    const char *p = req, *end = req + hdr_len;
    while (p < end) {
        const char *eol = strstr(p, "\r\n");
        if (!eol || eol > end)
            break;
        if ((size_t)(eol - p) > nl && strncasecmp(p, name, nl) == 0 && p[nl] == ':') {
            const char *v = p + nl + 1;
            while (v < eol && (*v == ' ' || *v == '\t'))
                v++;
            size_t vl = (size_t)(eol - v);
            if (vl >= cap)
                vl = cap - 1;
            memcpy(out, v, vl);
            out[vl] = 0;
            return 1;
        }
        p = eol + 2;
    }
    return 0;
}

/* Verify X-SG-Token against sgwebd (127.0.0.1:8080 GET /api/session); cache valid token for 30 s */
static int up_auth_ok(const char *req, size_t hdr_len)
{
    char tok[48];
    if (!hdr_val(req, hdr_len, "X-SG-Token", tok, sizeof tok) || !is_lower_hex(tok, 32, 32))
        return 0;
    double now = now_s();
    if (g_up_tok[0] && strcmp(g_up_tok, tok) == 0 && now - g_up_tok_t < 30.0)
        return 1;
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0)
        return 0;
    struct timeval tv = {2, 0};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    struct sockaddr_in sa = {0};
    sa.sin_family = AF_INET;
    sa.sin_port = htons(8080);
    sa.sin_addr.s_addr = htonl(0x7f000001u);
    int ok = 0;
    if (connect(s, (struct sockaddr *)&sa, sizeof sa) == 0) {
        char q[192], resp[512];
        int ql = snprintf(q, sizeof q, "GET /api/session HTTP/1.1\r\nHost: 127.0.0.1\r\nX-SG-Token: %s\r\nConnection: close\r\n\r\n", tok);
        if (send_all(s, q, (size_t)ql) == 0) {
            size_t got = 0;
            while (got < sizeof resp - 1) {
                ssize_t r = recv(s, resp + got, sizeof resp - 1 - got, 0);
                if (r <= 0)
                    break;
                got += (size_t)r;
            }
            resp[got] = 0;
            if (strstr(resp, "\"in\":true")) {
                snprintf(g_up_tok, sizeof g_up_tok, "%s", tok);
                g_up_tok_t = now;
                ok = 1;
            }
        }
    }
    close(s);
    return ok;
}

/* RFC 1321 MD5 (64-bit length safe) */
typedef struct { uint32_t h[4]; uint64_t len; uint8_t blk[64]; size_t fill; } md5_ctx_t;
static const uint32_t MD5_K[64] = {
    0xd76aa478u,0xe8c7b756u,0x242070dbu,0xc1bdceeeu,0xf57c0fafu,0x4787c62au,0xa8304613u,0xfd469501u,
    0x698098d8u,0x8b44f7afu,0xffff5bb1u,0x895cd7beu,0x6b901122u,0xfd987193u,0xa679438eu,0x49b40821u,
    0xf61e2562u,0xc040b340u,0x265e5a51u,0xe9b6c7aau,0xd62f105du,0x02441453u,0xd8a1e681u,0xe7d3fbc8u,
    0x21e1cde6u,0xc33707d6u,0xf4d50d87u,0x455a14edu,0xa9e3e905u,0xfcefa3f8u,0x676f02d9u,0x8d2a4c8au,
    0xfffa3942u,0x8771f681u,0x6d9d6122u,0xfde5380cu,0xa4beea44u,0x4bdecfa9u,0xf6bb4b60u,0xbebfbc70u,
    0x289b7ec6u,0xeaa127fau,0xd4ef3085u,0x04881d05u,0xd9d4d039u,0xe6db99e5u,0x1fa27cf8u,0xc4ac5665u,
    0xf4292244u,0x432aff97u,0xab9423a7u,0xfc93a039u,0x655b59c3u,0x8f0ccc92u,0xffeff47du,0x85845dd1u,
    0x6fa87e4fu,0xfe2ce6e0u,0xa3014314u,0x4e0811a1u,0xf7537e82u,0xbd3af235u,0x2ad7d2bbu,0xeb86d391u,
};
static const uint8_t MD5_R[64] = {
    7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22, 5,9,14,20,5,9,14,20,5,9,14,20,5,9,14,20,
    4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23, 6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21,
};

static void md5_block(md5_ctx_t *m, const uint8_t b[64])
{
    uint32_t w[16], a = m->h[0], bb = m->h[1], c = m->h[2], d = m->h[3];
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)b[i * 4] | ((uint32_t)b[i * 4 + 1] << 8) | ((uint32_t)b[i * 4 + 2] << 16) | ((uint32_t)b[i * 4 + 3] << 24);
    for (int i = 0; i < 64; i++) {
        uint32_t f, g;
        if (i < 16) { f = (bb & c) | (~bb & d); g = (uint32_t)i; }
        else if (i < 32) { f = (d & bb) | (~d & c); g = (uint32_t)(5 * i + 1) & 15u; }
        else if (i < 48) { f = bb ^ c ^ d; g = (uint32_t)(3 * i + 5) & 15u; }
        else { f = c ^ (bb | ~d); g = (uint32_t)(7 * i) & 15u; }
        uint32_t t = d, x = a + f + MD5_K[i] + w[g], s = MD5_R[i];
        d = c; c = bb; bb += (x << s) | (x >> (32 - s)); a = t;
    }
    m->h[0] += a; m->h[1] += bb; m->h[2] += c; m->h[3] += d;
}

static void md5_update(md5_ctx_t *m, const uint8_t *p, size_t n)
{
    size_t i = 0;
    m->len += n;
    if (m->fill) {
        while (m->fill < 64 && i < n)
            m->blk[m->fill++] = p[i++];
        if (m->fill < 64)
            return;
        md5_block(m, m->blk);
        m->fill = 0;
    }
    for (; i + 64 <= n; i += 64)
        md5_block(m, p + i);
    while (i < n)
        m->blk[m->fill++] = p[i++];
}

static int md5_file(const char *path, char hex[33])
{
    md5_ctx_t m = {{0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u}, 0, {0}, 0};
    int fd = open64(path, O_RDONLY | O_LARGEFILE | O_CLOEXEC);
    if (fd < 0)
        return 0;
    for (;;) {
        ssize_t r = read(fd, g_up_buf, sizeof g_up_buf);
        if (r < 0) {
            if (errno == EINTR)
                continue;
            close(fd);
            return 0;
        }
        if (r == 0)
            break;
        md5_update(&m, g_up_buf, (size_t)r);
    }
    close(fd);
    uint64_t bits = m.len * 8u;
    uint8_t pad[128] = {0};
    size_t plen = (m.fill < 56 ? 56 - m.fill : 120 - m.fill) + 8;
    pad[0] = 0x80;
    for (int i = 0; i < 8; i++)
        pad[plen - 8 + (size_t)i] = (uint8_t)((bits >> (8 * i)) & 0xffu);
    md5_update(&m, pad, plen);
    for (int i = 0; i < 4; i++)
        snprintf(hex + i * 8, 9, "%02x%02x%02x%02x", m.h[i] & 0xffu, (m.h[i] >> 8) & 0xffu, (m.h[i] >> 16) & 0xffu, (m.h[i] >> 24) & 0xffu);
    return 1;
}

static int write_all_fd(int fd, const uint8_t *p, size_t n)
{
    while (n > 0) {
        ssize_t w = write(fd, p, n);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        p += (size_t)w;
        n -= (size_t)w;
    }
    return 0;
}

static void up_cleanup_stale(const char *keep_uuid)
{
    DIR *d = opendir(g_updir);
    struct dirent *e;
    if (!d)
        return;
    while ((e = readdir(d))) {
        if (strncmp(e->d_name, ".up_", 4) != 0)
            continue;
        size_t l = strlen(e->d_name);
        if (l <= 8 || strcmp(e->d_name + l - 4, ".tmp") != 0)
            continue;
        if (keep_uuid && strncmp(e->d_name + 4, keep_uuid, l - 8) == 0 && strlen(keep_uuid) == l - 8)
            continue;
        char fp[320];
        snprintf(fp, sizeof fp, "%s/%s", g_updir, e->d_name);
        unlink(fp);
    }
    closedir(d);
}

static void http_reply(int fd, int code, const char *type, const char *body);

static void handle_upload(int cli, const char *req, size_t hdr_len, size_t got)
{
    if (!up_auth_ok(req, hdr_len)) {
        http_reply(cli, 401, "application/json", "{\"error\":\"login required\"}");
        return;
    }
    const char *q = strchr(req, '?'), *sp = strchr(req + 5, ' ');
    if (!q || !sp || q > sp) {
        http_reply(cli, 400, "application/json", "{\"error\":\"missing query parameters\"}");
        return;
    }
    char qbuf[512];
    size_t ql = (size_t)(sp - (q + 1));
    if (ql >= sizeof qbuf) {
        http_reply(cli, 400, "application/json", "{\"error\":\"query too long\"}");
        return;
    }
    memcpy(qbuf, q + 1, ql);
    qbuf[ql] = 0;

    char uuid[48] = "", ab[8] = "";
    if (!q_param(qbuf, "uuid", uuid, sizeof uuid) || !is_lower_hex(uuid, 8, 40)) {
        http_reply(cli, 400, "application/json", "{\"error\":\"bad uuid\"}");
        return;
    }
    char tmp[320];
    snprintf(tmp, sizeof tmp, "%s/.up_%s.tmp", g_updir, uuid);
    if (q_param(qbuf, "abort", ab, sizeof ab) && ab[0] == '1') {
        unlink(tmp);
        if (strcmp(g_up_uuid, uuid) == 0)
            g_up_uuid[0] = 0;
        http_reply(cli, 200, "application/json", "{\"ok\":true}");
        return;
    }

    char name[200] = "", md5[40] = "", s_off[32] = "", s_tot[32] = "", s_cl[32] = "";
    uint64_t off = 0, total = 0, clen = 0;
    if (!q_param(qbuf, "name", name, sizeof name) || !up_name_ok(name) ||
        !q_param(qbuf, "md5", md5, sizeof md5) || !is_lower_hex(md5, 32, 32) ||
        !q_param(qbuf, "offset", s_off, sizeof s_off) || !parse_u64(s_off, &off) ||
        !q_param(qbuf, "total", s_tot, sizeof s_tot) || !parse_u64(s_tot, &total) ||
        !hdr_val(req, hdr_len, "Content-Length", s_cl, sizeof s_cl) || !parse_u64(s_cl, &clen)) {
        http_reply(cli, 400, "application/json", "{\"error\":\"bad upload parameters\"}");
        return;
    }
    if (clen > (4ULL << 20) || off > total || clen > total - off) {
        http_reply(cli, 400, "application/json", "{\"error\":\"chunk out of range\"}");
        return;
    }

    char dst[320];
    snprintf(dst, sizeof dst, "%s/%s", g_updir, name);
    struct timeval rtv = {20, 0}, stv = {15, 0};
    setsockopt(cli, SOL_SOCKET, SO_RCVTIMEO, &rtv, sizeof rtv);
    setsockopt(cli, SOL_SOCKET, SO_SNDTIMEO, &stv, sizeof stv);

    int fd;
    if (off == 0) {
        if (!g_up_uuid[0] || now_s() - g_up_t > 600.0 || strcmp(g_up_uuid, uuid) != 0)
            up_cleanup_stale(uuid);
        struct statvfs sv;
        if (statvfs(g_updir, &sv) == 0) {
            uint64_t avail = (uint64_t)sv.f_bavail * (uint64_t)sv.f_frsize;
            int ofd = open64(dst, O_RDONLY | O_LARGEFILE | O_CLOEXEC);
            if (ofd >= 0) {
                off64_t osz = lseek64(ofd, 0, SEEK_END);
                if (osz > 0)
                    avail += (uint64_t)osz;
                close(ofd);
            }
            if (avail < total + (4ULL << 20)) {
                http_reply(cli, 507, "application/json", "{\"error\":\"not enough free space on printer\"}");
                return;
            }
        }
        fd = open64(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_LARGEFILE | O_CLOEXEC, 0644);
    } else {
        fd = open64(tmp, O_WRONLY | O_LARGEFILE | O_CLOEXEC, 0644);
        if (fd >= 0) {
            off64_t cur = lseek64(fd, 0, SEEK_END);
            if (cur != (off64_t)off) {
                close(fd);
                http_reply(cli, 409, "application/json", "{\"error\":\"offset mismatch\"}");
                return;
            }
        }
    }
    if (fd < 0) {
        http_reply(cli, 500, "application/json", "{\"error\":\"could not open upload file\"}");
        return;
    }

    snprintf(g_up_uuid, sizeof g_up_uuid, "%s", uuid);
    g_up_t = now_s();

    uint64_t rem = clen;
    size_t pre = got > hdr_len ? got - hdr_len : 0;
    if (pre > rem)
        pre = (size_t)rem;
    if (pre > 0) {
        if (write_all_fd(fd, (const uint8_t *)(req + hdr_len), pre) != 0) {
            close(fd);
            http_reply(cli, 500, "application/json", "{\"error\":\"write failed\"}");
            return;
        }
        rem -= pre;
    }
    while (rem > 0) {
        size_t want = rem < sizeof g_up_buf ? (size_t)rem : sizeof g_up_buf;
        ssize_t r = recv(cli, g_up_buf, want, 0);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0) {
            close(fd);
            http_reply(cli, 408, "application/json", "{\"error\":\"incomplete chunk\"}");
            return;
        }
        if (write_all_fd(fd, g_up_buf, (size_t)r) != 0) {
            close(fd);
            http_reply(cli, 500, "application/json", "{\"error\":\"write failed (disk full?)\"}");
            return;
        }
        rem -= (uint64_t)r;
    }

    if (off + clen == total) {
        fsync(fd);
        close(fd);
        char got_md5[33];
        if (!md5_file(tmp, got_md5) || strcmp(got_md5, md5) != 0) {
            unlink(tmp);
            g_up_uuid[0] = 0;
            http_reply(cli, 400, "application/json", "{\"error\":\"md5 mismatch\"}");
            return;
        }
        if (rename(tmp, dst) != 0) {
            unlink(tmp);
            g_up_uuid[0] = 0;
            http_reply(cli, 500, "application/json", "{\"error\":\"could not save final file\"}");
            return;
        }
        g_up_uuid[0] = 0;
        char resp[96];
        snprintf(resp, sizeof resp, "{\"ok\":true,\"done\":true,\"size\":%llu}", (unsigned long long)total);
        http_reply(cli, 200, "application/json", resp);
        return;
    }
    close(fd);
    char resp[96];
    snprintf(resp, sizeof resp, "{\"ok\":true,\"done\":false,\"written\":%llu}", (unsigned long long)(off + clen));
    http_reply(cli, 200, "application/json", resp);
}

/* ---- HTTP front ---- */
static const char PAGE[] =
    "<!doctype html><meta charset=utf-8><title>sgcam</title><body style=\"background:#000;color:#ccc;font:14px sans-serif\">"
    "<video id=v autoplay muted playsinline controls style=\"max-width:100%\"></video><div id=m>connecting...</div><script>"
    "const v=document.getElementById('v'),m=document.getElementById('m');"
    "(async()=>{const r=await fetch('/cam');if(!r.ok){m.textContent='error '+r.status+' '+await r.text();return}"
    "const codec=r.headers.get('X-Codec'),ms=new MediaSource();v.src=URL.createObjectURL(ms);await new Promise(o=>ms.addEventListener('sourceopen',o,{once:true}));"
    "const sb=ms.addSourceBuffer('video/mp4; codecs=\"'+codec+'\"'),q=[];let busy=false;"
    "const pump=()=>{if(busy||!q.length||sb.updating)return;busy=true;try{sb.appendBuffer(q.shift())}catch(e){busy=false;m.textContent='append: '+e}};"
    "sb.addEventListener('updateend',()=>{busy=false;if(v.buffered.length){const e=v.buffered.end(v.buffered.length-1),s=v.buffered.start(0);"
    "if(e-v.currentTime>1.5)v.currentTime=e-0.3;if(e-s>20&&!sb.updating){try{sb.remove(s,e-10)}catch(x){}}}pump()});"
    "const rd=r.body.getReader();m.textContent=codec;for(;;){const{done,value}=await rd.read();if(done)break;q.push(value);pump()}m.textContent='ended'})();"
    "</script>";

static void http_reply(int fd, int code, const char *type, const char *body)
{
    char h[420];
    int hl = snprintf(h, sizeof h,
                      "HTTP/1.1 %d X\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
                      "Access-Control-Allow-Origin: *\r\nAccess-Control-Allow-Methods: GET, POST, OPTIONS\r\n"
                      "Access-Control-Allow-Headers: Content-Type, X-SG-Token\r\nConnection: close\r\n\r\n",
                      code, type, strlen(body));
    send_all(fd, h, (size_t)hl);
    send_all(fd, body, strlen(body));
}

static int read_request_ex(int fd, char *req, size_t n, double maxs, size_t *hdr_len, size_t *got_out)
{
    size_t got = 0;
    double t0 = now_s();
    while (now_s() - t0 < maxs && got < n - 1) {
        struct pollfd pf = {fd, POLLIN, 0};
        if (poll(&pf, 1, 200) <= 0)
            continue;
        ssize_t r = recv(fd, req + got, n - 1 - got, 0);
        if (r <= 0)
            return 0;
        got += (size_t)r;
        req[got] = 0;
        char *eoh = strstr(req, "\r\n\r\n");
        if (eoh) {
            if (hdr_len)
                *hdr_len = (size_t)((eoh + 4) - req);
            if (got_out)
                *got_out = got;
            return 1;
        }
    }
    return 0;
}

static int read_request(int fd, char *req, size_t n, double maxs)
{
    return read_request_ex(fd, req, n, maxs, NULL, NULL);
}

int main(int argc, char **argv)
{
    int ch;
    while ((ch = getopt(argc, argv, "p:u:r:l:c:t:d:")) != -1) {
        if (ch == 'p')
            g_http = to_int(optarg);
        else if (ch == 'u')
            g_udp = to_int(optarg);
        else if (ch == 'r')
            g_rtsp = optarg;
        else if (ch == 'l')
            g_live = optarg;
        else if (ch == 'c')
            g_csvdir = optarg;
        else if (ch == 'd')
            g_tldir = optarg;
        else if (ch == 't')                    /* test: take one timelapse picture into the file and exit (0 = saved) */
            return grab_frame(optarg);
        else
            return 2;
    }
    if (nice(19) < 0) {}                       /* the whole relay: the stream never competes with the printer app; the capture child inherits it */
    struct sigaction sa = {0};
    sa.sa_handler = on_sig;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    g_ls = socket(AF_INET, SOCK_STREAM, 0);
    int one = 1;
    setsockopt(g_ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons((uint16_t)g_http);
    if (bind(g_ls, (struct sockaddr *)&a, sizeof a) != 0 || listen(g_ls, 4) != 0) {
        perror("sgcam: listen");
        return 1;
    }
    fprintf(stderr, "sgcam: listening on %d\n", g_http);
    g_ts = socket(AF_INET, SOCK_DGRAM, 0);
    {
        struct sockaddr_in ta;
        memset(&ta, 0, sizeof ta);
        ta.sin_family = AF_INET;
        ta.sin_addr.s_addr = htonl(0x7f000001u);
        ta.sin_port = htons(TL_PORT);
        if (g_ts >= 0 && bind(g_ts, (struct sockaddr *)&ta, sizeof ta) != 0) {
            close(g_ts);
            g_ts = -1;
        }
    }
    while (!g_stop) {
        struct pollfd pf[2] = {{g_ls, POLLIN, 0}, {g_ts, POLLIN, 0}};
        int pr = poll(pf, g_ts >= 0 ? 2 : 1, 500);
        tl_reap();
        if (pr > 0 && g_ts >= 0 && (pf[1].revents & POLLIN))
            tl_trigger();
        if (pr <= 0 || !(pf[0].revents & POLLIN))
            continue;
        int cli = accept(g_ls, NULL, NULL);
        if (cli < 0)
            continue;
        struct timeval tv = {3, 0};
        setsockopt(cli, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        char req[2048];
        size_t hdr_len = 0, got = 0;
        if (read_request_ex(cli, req, sizeof req, 2.0, &hdr_len, &got)) {
            if (strncmp(req, "OPTIONS ", 8) == 0) {
                http_reply(cli, 204, "text/plain", "");
            } else if (strncmp(req, "POST /upload?", 13) == 0) {
                handle_upload(cli, req, hdr_len, got);
            } else if (strncmp(req, "GET /cam ", 9) == 0 || strncmp(req, "GET /cam?", 9) == 0) {
                int pr = printing();
                g_allow_print = strncmp(req, "GET /cam?print=1 ", 17) == 0;
                if (!g_allow_print && pr != 0)
                    http_reply(cli, 503, "text/plain", pr < 0 ? "printer state unknown" : "printer is printing: live view only when idle");
                else {
                    if (g_child > 0) {                      /* a timelapse picture is being taken: never two camera sessions */
                        int st;
                        waitpid(g_child, &st, 0);
                        g_child = 0;
                    }
                    serve_stream(cli);
                    g_pend = 0;
                    while (g_ts >= 0 && recv(g_ts, req, sizeof req, MSG_DONTWAIT) > 0)   /* triggers of the viewing time are stale */
                        ;
                }
            } else if (strncmp(req, "GET /tl ", 8) == 0) {
                char j[600];
                tl_status(j, sizeof j);
                http_reply(cli, 200, "application/json", j);
            } else if (strncmp(req, "GET /status ", 12) == 0) {
                char j[60];
                snprintf(j, sizeof j, "{\"idle\":%d,\"busy\":0}", printing() == 0);
                http_reply(cli, 200, "application/json", j);
            } else if (strncmp(req, "GET / ", 6) == 0) {
                http_reply(cli, 200, "text/html", PAGE);
            } else {
                http_reply(cli, 404, "text/plain", "not found");
            }
        }
        shutdown(cli, SHUT_RDWR);
        close(cli);
    }
    return 0;
}
