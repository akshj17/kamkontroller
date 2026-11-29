/* Minimal streaming Matroska (MKV) muxer for a single video track. Plain C99.
 *
 * File layout:
 *   EBML header
 *   Segment (size: 8-byte "unknown" marker, patched at close)
 *     Void      (reserved; replaced by SeekHead + Void at close)
 *     Info      (Duration slot is a Void at first, replaced at close)
 *     Tracks
 *     Cluster*  (size: 8-byte "unknown" marker, patched when the cluster ends)
 *     Cues      (written at close)
 *
 * Every size that is only known later starts out as the EBML "unknown size"
 * marker, so a file truncated by a crash still parses as a live stream.
 */
#if !defined(_POSIX_C_SOURCE) || _POSIX_C_SOURCE < 200112L
#undef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200112L /* fseeko/ftello */
#endif

#include "mkv_writer.h"

#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

/* ---- Element IDs ---- */
#define ID_EBML               0x1A45DFA3u
#define ID_EBMLVERSION        0x4286u
#define ID_EBMLREADVERSION    0x42F7u
#define ID_EBMLMAXIDLENGTH    0x42F2u
#define ID_EBMLMAXSIZELENGTH  0x42F3u
#define ID_DOCTYPE            0x4282u
#define ID_DOCTYPEVERSION     0x4287u
#define ID_DOCTYPEREADVERSION 0x4285u
#define ID_SEGMENT            0x18538067u
#define ID_SEEKHEAD           0x114D9B74u
#define ID_SEEK               0x4DBBu
#define ID_SEEKID             0x53ABu
#define ID_SEEKPOSITION       0x53ACu
#define ID_INFO               0x1549A966u
#define ID_TIMESTAMPSCALE     0x2AD7B1u
#define ID_MUXINGAPP          0x4D80u
#define ID_WRITINGAPP         0x5741u
#define ID_DURATION           0x4489u
#define ID_TRACKS             0x1654AE6Bu
#define ID_TRACKENTRY         0xAEu
#define ID_TRACKNUMBER        0xD7u
#define ID_TRACKUID           0x73C5u
#define ID_TRACKTYPE          0x83u
#define ID_FLAGLACING         0x9Cu
#define ID_DEFAULTDURATION    0x23E383u
#define ID_CODECID            0x86u
#define ID_CODECPRIVATE       0x63A2u
#define ID_VIDEO              0xE0u
#define ID_PIXELWIDTH         0xB0u
#define ID_PIXELHEIGHT        0xBAu
#define ID_CLUSTER            0x1F43B675u
#define ID_TIMESTAMP          0xE7u
#define ID_SIMPLEBLOCK        0xA3u
#define ID_CUES               0x1C53BB6Bu
#define ID_CUEPOINT           0xBBu
#define ID_CUETIME            0xB3u
#define ID_CUETRACKPOSITIONS  0xB7u
#define ID_CUETRACK           0xF7u
#define ID_CUECLUSTERPOSITION 0xF1u
#define ID_VOID               0xECu

/* ---- Tunables ---- */
#define APP_NAME            "KamKontroller"
#define IO_BUF_SIZE         (1u << 20)        /* stdio buffer */
#define CLUSTER_MIN_MS      1000              /* split on keyframe after this */
#define CLUSTER_MAX_REL_MS  32767             /* int16 relative timestamp limit */
#define CLUSTER_MAX_BYTES   (5u * 1024 * 1024)
#define SEEKHEAD_RESERVE    128               /* Void reserved for the SeekHead */
#define DURATION_SLOT       11                /* 2 id + 1 size + 8 float */

/* ---- Small growable byte buffer used to build elements in memory ---- */
typedef struct {
    uint8_t *p;
    size_t len, cap;
    int oom;
} mbuf;

static void mb_put(mbuf *b, const void *data, size_t n)
{
    if (b->oom)
        return;
    if (b->len + n > b->cap) {
        size_t cap = b->cap ? b->cap : 64;
        uint8_t *np;
        while (cap < b->len + n)
            cap *= 2;
        np = realloc(b->p, cap);
        if (!np) {
            b->oom = 1;
            return;
        }
        b->p = np;
        b->cap = cap;
    }
    memcpy(b->p + b->len, data, n);
    b->len += n;
}

static void mb_free(mbuf *b)
{
    free(b->p);
    b->p = NULL;
    b->len = b->cap = 0;
}

/* Element IDs are stored with their length marker, so just emit the significant bytes. */
static void mb_id(mbuf *b, uint32_t id)
{
    uint8_t t[4];
    int n = id > 0xFFFFFFu ? 4 : id > 0xFFFFu ? 3 : id > 0xFFu ? 2 : 1;
    int i;
    for (i = 0; i < n; i++)
        t[i] = (uint8_t)(id >> (8 * (n - 1 - i)));
    mb_put(b, t, (size_t)n);
}

/* EBML variable-size integer. len == 0 picks the shortest encoding. */
static void mb_vsize(mbuf *b, uint64_t v, int len)
{
    uint8_t t[8];
    int i;
    if (len == 0) {
        len = 1;
        while (len < 8 && v >= ((uint64_t)1 << (7 * len)) - 1)
            len++;
    }
    for (i = 0; i < len; i++)
        t[i] = (uint8_t)(v >> (8 * (len - 1 - i)));
    t[0] |= (uint8_t)(0x80 >> (len - 1));
    mb_put(b, t, (size_t)len);
}

static void mb_uint(mbuf *b, uint32_t id, uint64_t v)
{
    uint8_t t[8];
    int n = 1, i;
    while (n < 8 && (v >> (8 * n)) != 0)
        n++;
    for (i = 0; i < n; i++)
        t[i] = (uint8_t)(v >> (8 * (n - 1 - i)));
    mb_id(b, id);
    mb_vsize(b, (uint64_t)n, 0);
    mb_put(b, t, (size_t)n);
}

/* Unsigned integer with a fixed 8-byte payload (so its size never changes). */
static void mb_uint8(mbuf *b, uint32_t id, uint64_t v)
{
    uint8_t t[8];
    int i;
    for (i = 0; i < 8; i++)
        t[i] = (uint8_t)(v >> (8 * (7 - i)));
    mb_id(b, id);
    mb_vsize(b, 8, 0);
    mb_put(b, t, 8);
}

static void mb_float(mbuf *b, uint32_t id, double d)
{
    uint64_t v;
    uint8_t t[8];
    int i;
    memcpy(&v, &d, sizeof v);
    for (i = 0; i < 8; i++)
        t[i] = (uint8_t)(v >> (8 * (7 - i)));
    mb_id(b, id);
    mb_vsize(b, 8, 0);
    mb_put(b, t, 8);
}

static void mb_bin(mbuf *b, uint32_t id, const void *data, size_t n)
{
    mb_id(b, id);
    mb_vsize(b, (uint64_t)n, 0);
    mb_put(b, data, n);
}

static void mb_str(mbuf *b, uint32_t id, const char *s)
{
    mb_bin(b, id, s, strlen(s));
}

/* Appends child as the payload of a master element, then empties child. */
static void mb_master(mbuf *b, uint32_t id, mbuf *child)
{
    if (child->oom)
        b->oom = 1;
    mb_id(b, id);
    mb_vsize(b, (uint64_t)child->len, 0);
    mb_put(b, child->p, child->len);
    child->len = 0;
}

/* Void element occupying exactly n bytes in total (n >= 2). */
static void mb_void(mbuf *b, size_t n)
{
    static const uint8_t zeros[64];
    size_t pay;
    mb_id(b, ID_VOID);
    if (n - 2 < 127) {
        pay = n - 2;
        mb_vsize(b, pay, 1);
    } else {
        pay = n - 9;
        mb_vsize(b, pay, 8);
    }
    while (pay > 0) {
        size_t c = pay < sizeof zeros ? pay : sizeof zeros;
        mb_put(b, zeros, c);
        pay -= c;
    }
}

/* ---- Writer ---- */
typedef struct {
    int64_t time_ms;
    uint64_t cluster_pos; /* relative to segment data start */
} mkv_cue;

struct mkv_writer {
    FILE *f;
    char *iobuf;
    int failed;
    mkv_codec codec;
    double fps;

    off_t segment_size_pos;  /* offset of the Segment's 8-byte size field */
    off_t segment_data;      /* offset of the first byte of Segment payload */
    off_t seekhead_pos;      /* reserved Void for the SeekHead */
    off_t duration_pos;      /* reserved Void for Duration inside Info */
    off_t info_pos, tracks_pos;

    int in_cluster;
    off_t cluster_size_pos;  /* offset of the open Cluster's 8-byte size field */
    off_t cluster_data;      /* first byte of the open Cluster's payload */
    int64_t cluster_ts;      /* open Cluster's Timestamp (ms) */
    uint64_t cluster_bytes;

    int have_frame;
    int64_t last_ts;         /* last block timestamp (ms) */
    int64_t frame_dur_ms;

    mkv_cue *cues;
    size_t ncues, cap_cues;
};

static int w_write(mkv_writer *w, const void *data, size_t n)
{
    if (w->failed)
        return -1;
    if (n && fwrite(data, 1, n, w->f) != n) {
        w->failed = 1;
        return -1;
    }
    return 0;
}

static int w_write_mb(mkv_writer *w, mbuf *b)
{
    if (b->oom) {
        w->failed = 1;
        return -1;
    }
    return w_write(w, b->p, b->len);
}

static int w_tell(mkv_writer *w, off_t *pos)
{
    if (w->failed)
        return -1;
    *pos = ftello(w->f);
    if (*pos < 0) {
        w->failed = 1;
        return -1;
    }
    return 0;
}

static int w_seek(mkv_writer *w, off_t pos)
{
    if (w->failed)
        return -1;
    if (fseeko(w->f, pos, SEEK_SET) != 0) {
        w->failed = 1;
        return -1;
    }
    return 0;
}

/* Overwrites an 8-byte size field at pos, then returns to the end of the file. */
static int w_patch_size(mkv_writer *w, off_t pos, uint64_t size)
{
    mbuf b = {0};
    int r;
    off_t end;
    if (w_tell(w, &end) < 0)
        return -1;
    mb_vsize(&b, size, 8);
    r = w_seek(w, pos) == 0 && w_write_mb(w, &b) == 0 && w_seek(w, end) == 0 ? 0 : -1;
    mb_free(&b);
    return r;
}

static int64_t round_div(int64_t a, int64_t b)
{
    return a >= 0 ? (a + b / 2) / b : -((-a + b / 2) / b);
}

/* Closes the open cluster by patching its size. */
static int close_cluster(mkv_writer *w)
{
    off_t end;
    if (!w->in_cluster)
        return 0;
    w->in_cluster = 0;
    if (w_tell(w, &end) < 0)
        return -1;
    return w_patch_size(w, w->cluster_size_pos, (uint64_t)(end - w->cluster_data));
}

static int add_cue(mkv_writer *w, int64_t ts, off_t cluster_pos)
{
    if (w->ncues == w->cap_cues) {
        size_t cap = w->cap_cues ? w->cap_cues * 2 : 64;
        mkv_cue *nc = realloc(w->cues, cap * sizeof *nc);
        if (!nc) {
            w->failed = 1;
            return -1;
        }
        w->cues = nc;
        w->cap_cues = cap;
    }
    w->cues[w->ncues].time_ms = ts;
    w->cues[w->ncues].cluster_pos = (uint64_t)(cluster_pos - w->segment_data);
    w->ncues++;
    return 0;
}

static int open_cluster(mkv_writer *w, int64_t ts, int keyframe)
{
    mbuf b = {0};
    off_t pos;
    int r;
    if (w_tell(w, &pos) < 0)
        return -1;
    mb_id(&b, ID_CLUSTER);
    mb_vsize(&b, 0x00FFFFFFFFFFFFFFull, 8); /* unknown size until closed */
    mb_uint(&b, ID_TIMESTAMP, (uint64_t)ts);
    r = w_write_mb(w, &b);
    mb_free(&b);
    if (r < 0)
        return -1;
    w->in_cluster = 1;
    w->cluster_size_pos = pos + 4;
    w->cluster_data = pos + 12;
    w->cluster_ts = ts;
    w->cluster_bytes = 0;
    return keyframe ? add_cue(w, ts, pos) : 0;
}

static void set_err(char *err, size_t err_len, const char *what, const char *path, int e)
{
    if (err && err_len)
        snprintf(err, err_len, "%s '%s': %s", what, path, strerror(e));
}

mkv_writer *mkv_open(const char *path, mkv_codec codec, int width, int height, double fps,
                     const uint8_t *codec_private, size_t codec_private_len,
                     char *err, size_t err_len)
{
    mkv_writer *w;
    mbuf b = {0}, c = {0}, d = {0};
    uint64_t uid;
    off_t pos;

    if (!path || width <= 0 || height <= 0 || (codec != MKV_CODEC_MJPEG && codec != MKV_CODEC_H264)) {
        if (err && err_len)
            snprintf(err, err_len, "mkv_open: invalid arguments");
        return NULL;
    }
    if (!(fps > 0.0) || fps > 1000.0)
        fps = 30.0;

    w = calloc(1, sizeof *w);
    if (!w) {
        set_err(err, err_len, "cannot allocate writer for", path, ENOMEM);
        return NULL;
    }
    w->codec = codec;
    w->fps = fps;
    w->frame_dur_ms = (int64_t)llround(1000.0 / fps);

    w->f = fopen(path, "wb");
    if (!w->f) {
        set_err(err, err_len, "cannot open", path, errno);
        free(w);
        return NULL;
    }
    w->iobuf = malloc(IO_BUF_SIZE);
    if (w->iobuf)
        setvbuf(w->f, w->iobuf, _IOFBF, IO_BUF_SIZE);

    /* EBML header */
    mb_uint(&c, ID_EBMLVERSION, 1);
    mb_uint(&c, ID_EBMLREADVERSION, 1);
    mb_uint(&c, ID_EBMLMAXIDLENGTH, 4);
    mb_uint(&c, ID_EBMLMAXSIZELENGTH, 8);
    mb_str(&c, ID_DOCTYPE, "matroska");
    mb_uint(&c, ID_DOCTYPEVERSION, 4);
    mb_uint(&c, ID_DOCTYPEREADVERSION, 2);
    mb_master(&b, ID_EBML, &c);

    /* Segment header with unknown size */
    mb_id(&b, ID_SEGMENT);
    w->segment_size_pos = (off_t)b.len;
    mb_vsize(&b, 0x00FFFFFFFFFFFFFFull, 8);
    w->segment_data = (off_t)b.len;

    /* Space for the SeekHead */
    w->seekhead_pos = (off_t)b.len;
    mb_void(&b, SEEKHEAD_RESERVE);

    /* Info; Duration is a Void placeholder of identical size */
    w->info_pos = (off_t)b.len;
    mb_uint(&c, ID_TIMESTAMPSCALE, 1000000);
    mb_str(&c, ID_MUXINGAPP, APP_NAME);
    mb_str(&c, ID_WRITINGAPP, APP_NAME);
    {
        size_t dur_off = c.len;
        mb_void(&c, DURATION_SLOT);
        mb_id(&b, ID_INFO);
        mb_vsize(&b, (uint64_t)c.len, 0);
        w->duration_pos = (off_t)(b.len + dur_off);
        mb_put(&b, c.p, c.len);
        c.len = 0;
    }

    /* Tracks */
    w->tracks_pos = (off_t)b.len;
    uid = ((uint64_t)time(NULL) << 20) ^ (uint64_t)getpid() ^ (uint64_t)(uintptr_t)w;
    uid &= 0x00FFFFFFFFFFFFFFull;
    if (uid == 0)
        uid = 1;
    mb_uint(&d, ID_TRACKNUMBER, 1);
    mb_uint(&d, ID_TRACKUID, uid);
    mb_uint(&d, ID_TRACKTYPE, 1);
    mb_uint(&d, ID_FLAGLACING, 0);
    mb_uint(&d, ID_DEFAULTDURATION, (uint64_t)llround(1e9 / fps));
    mb_str(&d, ID_CODECID, codec == MKV_CODEC_H264 ? "V_MPEG4/ISO/AVC" : "V_MJPEG");
    if (codec_private && codec_private_len)
        mb_bin(&d, ID_CODECPRIVATE, codec_private, codec_private_len);
    mb_uint(&c, ID_PIXELWIDTH, (uint64_t)width);
    mb_uint(&c, ID_PIXELHEIGHT, (uint64_t)height);
    mb_master(&d, ID_VIDEO, &c);
    mb_master(&c, ID_TRACKENTRY, &d);
    mb_master(&b, ID_TRACKS, &c);

    if (b.oom || c.oom || d.oom) {
        set_err(err, err_len, "out of memory writing", path, ENOMEM);
        goto fail;
    }
    if (w_write_mb(w, &b) < 0 || w_tell(w, &pos) < 0 || fflush(w->f) != 0) {
        set_err(err, err_len, "cannot write", path, errno ? errno : EIO);
        goto fail;
    }
    mb_free(&b);
    mb_free(&c);
    mb_free(&d);
    return w;

fail:
    mb_free(&b);
    mb_free(&c);
    mb_free(&d);
    fclose(w->f);
    free(w->iobuf);
    free(w);
    return NULL;
}

int mkv_write_frame(mkv_writer *w, const uint8_t *data, size_t len, int64_t pts_us, int keyframe)
{
    uint8_t hdr[4 + 8 + 4];
    mbuf b = {0};
    int64_t ts, rel;
    int r;

    if (!w || w->failed || (!data && len))
        return -1;
    if (w->codec == MKV_CODEC_MJPEG)
        keyframe = 1;

    /* microseconds -> milliseconds, clamped to be non-decreasing and non-negative */
    ts = round_div(pts_us, 1000);
    if (ts < 0)
        ts = 0;
    if (w->have_frame && ts < w->last_ts)
        ts = w->last_ts;

    /* Cluster splitting */
    if (w->in_cluster) {
        rel = ts - w->cluster_ts;
        if ((keyframe && rel >= CLUSTER_MIN_MS) || rel > CLUSTER_MAX_REL_MS ||
            w->cluster_bytes + len > CLUSTER_MAX_BYTES) {
            if (close_cluster(w) < 0)
                return -1;
        }
    }
    if (!w->in_cluster && open_cluster(w, ts, keyframe) < 0)
        return -1;
    rel = ts - w->cluster_ts;

    /* SimpleBlock: id, size, track vint, int16 rel timestamp, flags, data */
    mb_id(&b, ID_SIMPLEBLOCK);
    mb_vsize(&b, (uint64_t)len + 4, 0);
    hdr[0] = 0x81; /* track 1 */
    hdr[1] = (uint8_t)((uint16_t)(int16_t)rel >> 8);
    hdr[2] = (uint8_t)((uint16_t)(int16_t)rel & 0xFF);
    hdr[3] = keyframe ? 0x80 : 0x00;
    mb_put(&b, hdr, 4);
    r = w_write_mb(w, &b);
    mb_free(&b);
    if (r < 0 || w_write(w, data, len) < 0)
        return -1;

    w->cluster_bytes += len + 12;
    w->last_ts = ts;
    w->have_frame = 1;
    return 0;
}

/* Writes Cues, SeekHead, Duration and the final Segment size. */
static int finalize(mkv_writer *w)
{
    mbuf b = {0}, c = {0}, d = {0}, e = {0};
    off_t cues_pos = 0, end;
    size_t i;
    int r = -1;
    uint8_t id[4];

    if (close_cluster(w) < 0)
        return -1;

    /* Cues */
    if (w->ncues) {
        if (w_tell(w, &cues_pos) < 0)
            return -1;
        for (i = 0; i < w->ncues; i++) {
            mb_uint(&e, ID_CUETRACK, 1);
            mb_uint(&e, ID_CUECLUSTERPOSITION, w->cues[i].cluster_pos);
            mb_uint(&d, ID_CUETIME, (uint64_t)w->cues[i].time_ms);
            mb_master(&d, ID_CUETRACKPOSITIONS, &e);
            mb_master(&c, ID_CUEPOINT, &d);
        }
        mb_master(&b, ID_CUES, &c);
        if (w_write_mb(w, &b) < 0)
            goto out;
        b.len = 0;
    }
    if (w_tell(w, &end) < 0)
        goto out;

    /* SeekHead + Void filling the reserved space */
    {
        const struct { uint32_t id; off_t pos; } ent[3] = {
            { ID_INFO, w->info_pos }, { ID_TRACKS, w->tracks_pos }, { ID_CUES, cues_pos }
        };
        for (i = 0; i < 3; i++) {
            if (ent[i].id == ID_CUES && !w->ncues)
                continue;
            id[0] = (uint8_t)(ent[i].id >> 24);
            id[1] = (uint8_t)(ent[i].id >> 16);
            id[2] = (uint8_t)(ent[i].id >> 8);
            id[3] = (uint8_t)ent[i].id;
            mb_bin(&d, ID_SEEKID, id, 4);
            mb_uint8(&d, ID_SEEKPOSITION, (uint64_t)(ent[i].pos - w->segment_data));
            mb_master(&c, ID_SEEK, &d);
        }
        mb_master(&b, ID_SEEKHEAD, &c);
        if (b.len + 2 > SEEKHEAD_RESERVE) {
            w->failed = 1;
            goto out;
        }
        mb_void(&b, SEEKHEAD_RESERVE - b.len);
    }
    if (w_seek(w, w->seekhead_pos) < 0 || w_write_mb(w, &b) < 0)
        goto out;
    b.len = 0;

    /* Duration (ms, since TimestampScale is 1 ms) */
    mb_float(&b, ID_DURATION,
             w->have_frame ? (double)(w->last_ts + w->frame_dur_ms) : 0.0);
    if (w_seek(w, w->duration_pos) < 0 || w_write_mb(w, &b) < 0)
        goto out;
    b.len = 0;

    /* Segment size */
    mb_vsize(&b, (uint64_t)(end - w->segment_data), 8);
    if (w_seek(w, w->segment_size_pos) < 0 || w_write_mb(w, &b) < 0 || w_seek(w, end) < 0)
        goto out;
    r = 0;

out:
    mb_free(&b);
    mb_free(&c);
    mb_free(&d);
    mb_free(&e);
    return r;
}

int mkv_flush(mkv_writer *w)
{
    if (!w || w->failed)
        return -1;
    if (fflush(w->f) != 0) {
        w->failed = 1;
        return -1;
    }
    return 0;
}

int mkv_close(mkv_writer *w)
{
    int r;
    if (!w)
        return -1;
    r = w->failed ? -1 : finalize(w);
    if (w->failed)
        r = -1;
    if (fclose(w->f) != 0)
        r = -1;
    free(w->iobuf);
    free(w->cues);
    free(w);
    return r;
}
