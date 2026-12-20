#include "player.h"
#include "audio.h"
#include "i18n.h"

#include <curl/curl.h>
#include <psp2/audioout.h>
#include <psp2/avplayer.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <psp2/power.h>
#include <psp2/rtc.h>
#include <psp2/sysmodule.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <vita2d.h>

#define SCREEN_W      960
#define SCREEN_H      544
#define MAX_SEGMENTS  2048
#define CACHE_SLOTS   4
#define CACHE_DIR     "ux0:/data/JellyXMB/cache"

typedef struct {
    char     path[48];
    uint32_t start_ms;
    uint32_t dur_ms;
} HlsSegment;

typedef struct {
    char          origin[160];
    char          base_url[256];
    char          seg_query[1536];
    char          token[64];
    uint8_t      *init_buf;
    size_t        init_size;
    HlsSegment    segs[MAX_SEGMENTS];
    int           seg_count;
    uint64_t      total_ms;

    SceUID        mutex;
    SceUID        prefetch_th;
    volatile int  slot_seg[CACHE_SLOTS];
    volatile int  locked_slot;
    volatile int  play_seg;
    volatile bool stop_req;
    volatile int  prefetch_errors;
    volatile long last_http_code;
} HlsStream;

typedef struct {
    SceUID             mutex;
    SceAvPlayerHandle  handle;
    volatile bool      running;
    volatile bool      paused;
} AvAudioCtx;

typedef struct {
    uint8_t *data;
    size_t   size;
    size_t   cap;
} HttpBuf;

typedef struct {
    SceUID     fd;
    HlsStream *hls;
    int        target_seg;
    bool       aborted;
} FileWriteCtx;

static bool av_handle_valid(SceAvPlayerHandle h) {
    uint32_t u = (uint32_t)h;
    if (u == 0) return false;
    if ((u & 0xFF000000U) == 0x80000000U) return false;
    return true;
}

static void *av_alloc(void *arg, uint32_t alignment, uint32_t size) {
    (void)arg;
    uint32_t a = 16;
    while (a < alignment && a < 0x10000U) a <<= 1;
    if (size == 0) size = a;
    size = (size + a - 1U) & ~(a - 1U);
    return memalign(a, size);
}

static void av_dealloc(void *arg, void *ptr) {
    (void)arg;
    free(ptr);
}

static void *av_gpu_alloc(void *arg, uint32_t alignment, uint32_t size) {
    (void)arg;
    (void)alignment;
    uint32_t phy_sz = (size + 0xFFFFFU) & ~0xFFFFFU;
    if (phy_sz < 0x100000U) phy_sz = 0x100000U;
    SceUID memblock = sceKernelAllocMemBlock("AvPhy", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW, phy_sz, NULL);
    uint32_t map_sz = phy_sz;
    if (memblock < 0) {
        uint32_t cd_sz = (size + 0x3FFFFU) & ~0x3FFFFU;
        if (cd_sz < 0x40000U) cd_sz = 0x40000U;
        memblock = sceKernelAllocMemBlock("AvGpu", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, cd_sz, NULL);
        map_sz = cd_sz;
    }
    void *base = NULL;
    if (memblock >= 0) {
        sceKernelGetMemBlockBase(memblock, &base);
        if (base) {
            if (sceGxmMapMemory(base, map_sz, SCE_GXM_MEMORY_ATTRIB_READ | SCE_GXM_MEMORY_ATTRIB_WRITE) < 0) {
                sceKernelFreeMemBlock(memblock);
                return NULL;
            }
        }
    }
    return base;
}

static void av_gpu_dealloc(void *arg, void *ptr) {
    (void)arg;
    if (!ptr) return;
    SceUID memblock = sceKernelFindMemBlockByAddr(ptr, 0);
    if (memblock >= 0) {
        sceGxmUnmapMemory(ptr);
        sceKernelFreeMemBlock(memblock);
    }
}

static size_t mem_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    size_t add = size * nmemb;
    HttpBuf *hb = (HttpBuf *)userdata;
    if (hb->size + add + 1 > hb->cap) {
        size_t ncap = hb->cap ? hb->cap * 2 : 8192;
        while (ncap < hb->size + add + 1) ncap *= 2;
        if (ncap > 2 * 1024 * 1024) return 0;
        uint8_t *tmp = (uint8_t *)realloc(hb->data, ncap);
        if (!tmp) return 0;
        hb->data = tmp;
        hb->cap  = ncap;
    }
    memcpy(hb->data + hb->size, ptr, add);
    hb->size += add;
    hb->data[hb->size] = '\0';
    return add;
}

static size_t file_write_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    FileWriteCtx *fw = (FileWriteCtx *)userdata;
    if (fw->hls->stop_req || fw->target_seg < fw->hls->play_seg) {
        fw->aborted = true;
        return 0;
    }
    size_t total = size * nmemb;
    if (total == 0) return 0;
    SceSSize wr = sceIoWrite(fw->fd, ptr, total);
    if (wr < 0) {
        fw->aborted = true;
        return 0;
    }
    return (size_t)wr;
}

static int pl_resolve_v4(const char *host, SceNetInAddr *out) {
    if (sceNetInetPton(SCE_NET_AF_INET, host, out) == 1) return 0;
    int rid = sceNetResolverCreate("pl_dns", NULL, 0);
    if (rid < 0) return -1;
    int r = sceNetResolverStartNtoa(rid, host, out, 0, 0, 0);
    sceNetResolverDestroy(rid);
    return (r >= 0) ? 0 : -1;
}

static bool pl_send_all(int sock, const uint8_t *buf, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        int r = sceNetSend(sock, buf + sent, (unsigned int)(len - sent), 0);
        if (r <= 0) return false;
        sent += (size_t)r;
    }
    return true;
}

static int pl_scenet_open_http(const char *url, const char *token, long *out_code, long *out_clen, bool *out_chunked,
                               uint8_t *extra, size_t extra_cap, size_t *out_extra_len) {
    if (out_code) *out_code = -1;
    if (out_clen) *out_clen = -1;
    if (out_chunked) *out_chunked = false;
    if (out_extra_len) *out_extra_len = 0;
    if (strncasecmp(url, "http://", 7) != 0) return -2;

    const char *hp = url + 7;
    const char *slash = strchr(hp, '/');
    const char *req_path = slash ? slash : "/";
    size_t hplen = slash ? (size_t)(slash - hp) : strlen(hp);
    if (hplen == 0 || hplen >= 128) return -1;

    char host[128];
    int port = 80;
    const char *col = NULL;
    for (size_t i = 0; i < hplen; i++) {
        if (hp[i] == ':') col = hp + i;
    }
    if (col) {
        size_t hl = (size_t)(col - hp);
        if (hl == 0 || hl >= sizeof(host)) return -1;
        memcpy(host, hp, hl);
        host[hl] = '\0';
        port = atoi(col + 1);
        if (port <= 0 || port > 65535) port = 80;
    } else {
        memcpy(host, hp, hplen);
        host[hplen] = '\0';
    }

    SceNetInAddr ip;
    if (pl_resolve_v4(host, &ip) < 0) return -1;

    int sock = sceNetSocket("pl_http", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (sock < 0) return -1;

    int rtmo = 15000000;
    int stmo = 10000000;
    sceNetSetsockopt(sock, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &rtmo, sizeof(rtmo));
    sceNetSetsockopt(sock, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &stmo, sizeof(stmo));

    SceNetSockaddrIn sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = SCE_NET_AF_INET;
    sa.sin_port = sceNetHtons((uint16_t)port);
    sa.sin_addr = ip;

    if (sceNetConnect(sock, (const SceNetSockaddr *)&sa, sizeof(sa)) < 0) {
        sceNetSocketClose(sock);
        return -1;
    }

    char *req = (char *)malloc(2560);
    if (!req) {
        sceNetSocketClose(sock);
        return -1;
    }
    int rlen = snprintf(req, 2560,
        "GET %s HTTP/1.1\r\n"
        "Host: %s:%d\r\n"
        "Accept: */*\r\n"
        "Accept-Encoding: identity\r\n"
        "Connection: close\r\n",
        req_path, host, port);
    if (token && token[0] && rlen > 0 && rlen < 2350) {
        rlen += snprintf(req + rlen, (size_t)(2560 - rlen), "X-Emby-Token: %s\r\n", token);
    }
    if (rlen > 0 && rlen < 2550) {
        rlen += snprintf(req + rlen, (size_t)(2560 - rlen), "\r\n");
    }

    bool ok_s = (rlen > 0) && pl_send_all(sock, (const uint8_t *)req, (size_t)rlen);
    free(req);
    if (!ok_s) {
        sceNetSocketClose(sock);
        return -1;
    }

    char hdr[4096];
    size_t hlen = 0;
    int hdr_end = -1;
    while (hlen + 1 < sizeof(hdr)) {
        int r = sceNetRecv(sock, hdr + hlen, (unsigned int)(sizeof(hdr) - 1 - hlen), 0);
        if (r <= 0) break;
        hlen += (size_t)r;
        hdr[hlen] = '\0';
        char *eoh = strstr(hdr, "\r\n\r\n");
        if (eoh) {
            hdr_end = (int)(eoh - hdr) + 4;
            break;
        }
    }
    if (hdr_end < 0) {
        sceNetSocketClose(sock);
        return -1;
    }

    long code = 0;
    const char *sp = strchr(hdr, ' ');
    if (sp) code = atol(sp + 1);
    if (out_code) *out_code = code;

    char *eoh_ptr = hdr + hdr_end - 4;
    char *cl = strstr(hdr, "Content-Length:");
    if (!cl) cl = strstr(hdr, "content-length:");
    if (cl && cl < eoh_ptr && out_clen) *out_clen = atol(cl + 15);

    char *te = strstr(hdr, "Transfer-Encoding:");
    if (!te) te = strstr(hdr, "transfer-encoding:");
    if (te && te < eoh_ptr) {
        char *chk = strstr(te, "chunked");
        if (chk && chk < eoh_ptr && out_chunked) *out_chunked = true;
    }

    size_t rem = hlen - (size_t)hdr_end;
    if (rem > 0 && extra && extra_cap > 0) {
        if (rem > extra_cap) rem = extra_cap;
        memcpy(extra, hdr + hdr_end, rem);
        if (out_extra_len) *out_extra_len = rem;
    }
    return sock;
}

typedef struct {
    bool   active;
    int    state;
    size_t chunk_rem;
    char   hex_buf[20];
    size_t hex_len;
    bool   done;
} ChunkDec;

typedef bool (*PlSinkFn)(const uint8_t *data, size_t len, void *ctx);

static bool pl_chunk_feed(ChunkDec *cd, const uint8_t *in, size_t len, PlSinkFn sink, void *ctx) {
    if (!cd->active) return sink(in, len, ctx);
    size_t i = 0;
    while (i < len && !cd->done) {
        if (cd->state == 0) {
            char c = (char)in[i++];
            if (c == '\n') {
                cd->hex_buf[cd->hex_len] = '\0';
                cd->chunk_rem = (size_t)strtoul(cd->hex_buf, NULL, 16);
                cd->hex_len = 0;
                if (cd->chunk_rem == 0) cd->done = true;
                else cd->state = 1;
            } else if (c != '\r' && cd->hex_len + 1 < sizeof(cd->hex_buf)) {
                cd->hex_buf[cd->hex_len++] = c;
            }
        } else if (cd->state == 1) {
            size_t avail = len - i;
            size_t take = avail < cd->chunk_rem ? avail : cd->chunk_rem;
            if (take > 0) {
                if (!sink(in + i, take, ctx)) return false;
                i += take;
                cd->chunk_rem -= take;
            }
            if (cd->chunk_rem == 0) cd->state = 2;
        } else {
            char c = (char)in[i++];
            if (c == '\n') cd->state = 0;
        }
    }
    return true;
}

static bool pl_mem_sink(const uint8_t *data, size_t len, void *ctx) {
    return mem_write_cb((void *)data, 1, len, ctx) == len;
}

static bool pl_file_sink(const uint8_t *data, size_t len, void *ctx) {
    return file_write_cb((void *)data, 1, len, ctx) == len;
}

static bool http_get_mem_scenet(const char *url, const char *token, HttpBuf *out, long *out_code) {
    uint8_t extra[4096];
    size_t extra_len = 0;
    long code = 0, clen = -1;
    bool chunked = false;
    int sock = pl_scenet_open_http(url, token, &code, &clen, &chunked, extra, sizeof(extra), &extra_len);
    if (sock < 0) {
        if (out_code) *out_code = -1;
        return false;
    }
    if (out_code) *out_code = code;
    if (code < 200 || code >= 300) {
        sceNetSocketClose(sock);
        return false;
    }

    ChunkDec cd;
    memset(&cd, 0, sizeof(cd));
    cd.active = chunked;
    size_t raw_got = 0;
    bool ok = true;
    if (extra_len > 0) {
        size_t use = (clen >= 0 && (size_t)clen < extra_len) ? (size_t)clen : extra_len;
        ok = pl_chunk_feed(&cd, extra, use, pl_mem_sink, out);
        raw_got += use;
    }
    uint8_t tmp[4096];
    while (ok && !cd.done) {
        if (clen >= 0 && raw_got >= (size_t)clen) break;
        int r = sceNetRecv(sock, tmp, sizeof(tmp), 0);
        if (r <= 0) break;
        size_t use = (size_t)r;
        if (clen >= 0 && raw_got + use > (size_t)clen) use = (size_t)clen - raw_got;
        ok = pl_chunk_feed(&cd, tmp, use, pl_mem_sink, out);
        raw_got += use;
    }
    sceNetSocketClose(sock);
    if (!ok || !out->data || out->size == 0) {
        free(out->data);
        out->data = NULL;
        out->size = 0;
        return false;
    }
    return true;
}

static bool http_get_file_scenet(const char *url, const char *token, FileWriteCtx *fw, long *out_code) {
    uint8_t extra[4096];
    size_t extra_len = 0;
    long code = 0, clen = -1;
    bool chunked = false;
    int sock = pl_scenet_open_http(url, token, &code, &clen, &chunked, extra, sizeof(extra), &extra_len);
    if (sock < 0) {
        if (out_code) *out_code = -1;
        return false;
    }
    if (out_code) *out_code = code;
    if (code < 200 || code >= 300) {
        sceNetSocketClose(sock);
        return false;
    }

    ChunkDec cd;
    memset(&cd, 0, sizeof(cd));
    cd.active = chunked;
    size_t raw_got = 0;
    bool ok = true;
    if (extra_len > 0) {
        size_t use = (clen >= 0 && (size_t)clen < extra_len) ? (size_t)clen : extra_len;
        ok = pl_chunk_feed(&cd, extra, use, pl_file_sink, fw);
        raw_got += use;
    }
    uint8_t tmp[8192];
    while (ok && !cd.done && !fw->aborted) {
        if (clen >= 0 && raw_got >= (size_t)clen) break;
        int r = sceNetRecv(sock, tmp, sizeof(tmp), 0);
        if (r <= 0) break;
        size_t use = (size_t)r;
        if (clen >= 0 && raw_got + use > (size_t)clen) use = (size_t)clen - raw_got;
        ok = pl_chunk_feed(&cd, tmp, use, pl_file_sink, fw);
        raw_got += use;
    }
    sceNetSocketClose(sock);
    return (ok && !fw->aborted && (clen < 0 || raw_got >= (size_t)clen));
}

static bool http_get_mem(CURL *curl, const char *url, const char *token, HttpBuf *out, long *out_code) {
    memset(out, 0, sizeof(*out));
    if (strncasecmp(url, "http://", 7) == 0) {
        return http_get_mem_scenet(url, token, out, out_code);
    }
    curl_easy_reset(curl);

    struct curl_slist *hdrs = NULL;
    if (token && token[0]) {
        char th[128];
        snprintf(th, sizeof(th), "X-Emby-Token: %s", token);
        hdrs = curl_slist_append(hdrs, th);
        curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
    }

    curl_easy_setopt(curl, CURLOPT_URL, url);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, mem_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, out);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);
    CURLcode res = curl_easy_perform(curl);
    long code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
    if (hdrs) curl_slist_free_all(hdrs);
    if (out_code) *out_code = (res == CURLE_OK) ? code : -(long)res;
    if (res != CURLE_OK || code < 200 || code >= 300 || !out->data || out->size == 0) {
        free(out->data);
        out->data = NULL;
        out->size = 0;
        return false;
    }
    return true;
}

static void extract_url_parts(const char *url, char *origin, size_t origin_sz, char *base, size_t base_sz) {
    const char *q = strchr(url, '?');
    size_t path_len = q ? (size_t)(q - url) : strlen(url);

    const char *scheme = strstr(url, "://");
    const char *host_end = scheme ? strchr(scheme + 3, '/') : NULL;
    if (host_end) {
        size_t olen = (size_t)(host_end - url);
        if (olen >= origin_sz) olen = origin_sz - 1;
        memcpy(origin, url, olen);
        origin[olen] = '\0';
    } else {
        snprintf(origin, origin_sz, "%.*s", (int)path_len, url);
    }

    size_t slash = path_len;
    while (slash > 0 && url[slash - 1] != '/') slash--;
    if (slash > 0) {
        if (slash >= base_sz) slash = base_sz - 1;
        memcpy(base, url, slash);
        base[slash] = '\0';
    } else {
        snprintf(base, base_sz, "%s/", origin);
    }
}

static void resolve_url(const char *origin, const char *base, const char *rel, char *dst, size_t dst_sz) {
    if (strncmp(rel, "http://", 7) == 0 || strncmp(rel, "https://", 8) == 0) {
        snprintf(dst, dst_sz, "%s", rel);
    } else if (rel[0] == '/') {
        snprintf(dst, dst_sz, "%s%s", origin, rel);
    } else {
        snprintf(dst, dst_sz, "%s%s", base, rel);
    }
}

static void slot_path(int slot, bool tmp, char *dst, size_t dst_sz) {
    snprintf(dst, dst_sz, tmp ? "%s/s%d.tmp" : "%s/s%d.mp4", CACHE_DIR, slot);
}

static void cleanup_cache_files(void) {
    char p[96];
    for (int i = 0; i < CACHE_SLOTS; i++) {
        slot_path(i, false, p, sizeof(p));
        sceIoRemove(p);
        slot_path(i, true, p, sizeof(p));
        sceIoRemove(p);
    }
}

static bool hls_load_playlist(HlsStream *hls, const char *master_url) {
    CURL *curl = curl_easy_init();
    if (!curl) return false;

    HttpBuf mb;
    long code = 0;
    if (!http_get_mem(curl, master_url, hls->token, &mb, &code)) {
        hls->last_http_code = code;
        curl_easy_cleanup(curl);
        return false;
    }

    extract_url_parts(master_url, hls->origin, sizeof(hls->origin), hls->base_url, sizeof(hls->base_url));

    if (!strstr((const char *)mb.data, "#EXTINF:")) {
        char *variant_rel = (char *)calloc(1, 1536);
        if (!variant_rel) {
            free(mb.data);
            curl_easy_cleanup(curl);
            return false;
        }
        char *p = (char *)mb.data;
        while (*p) {
            char *nl = strchr(p, '\n');
            size_t len = nl ? (size_t)(nl - p) : strlen(p);
            while (len > 0 && (p[len - 1] == '\r' || p[len - 1] == ' ')) len--;
            if (len > 0 && p[0] != '#') {
                if (len >= 1535) len = 1535;
                memcpy(variant_rel, p, len);
                variant_rel[len] = '\0';
                break;
            }
            if (!nl) break;
            p = nl + 1;
        }
        free(mb.data);
        mb.data = NULL;

        if (!variant_rel[0]) {
            free(variant_rel);
            curl_easy_cleanup(curl);
            return false;
        }

        char *media_url = (char *)malloc(2048);
        if (!media_url) {
            free(variant_rel);
            curl_easy_cleanup(curl);
            return false;
        }
        resolve_url(hls->origin, hls->base_url, variant_rel, media_url, 2048);
        free(variant_rel);
        extract_url_parts(media_url, hls->origin, sizeof(hls->origin), hls->base_url, sizeof(hls->base_url));

        bool ok = http_get_mem(curl, media_url, hls->token, &mb, &code);
        free(media_url);
        if (!ok) {
            hls->last_http_code = code;
            curl_easy_cleanup(curl);
            return false;
        }
    }

    char *init_rel = (char *)calloc(1, 1536);
    uint32_t next_dur_ms = 6000;
    uint64_t cum_ms = 0;

    char *p = (char *)mb.data;
    while (*p && hls->seg_count < MAX_SEGMENTS) {
        char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        while (len > 0 && (p[len - 1] == '\r' || p[len - 1] == ' ')) len--;

        if (len > 0) {
            if (strncmp(p, "#EXT-X-MAP:", 11) == 0 && init_rel) {
                char *line = (char *)malloc(len + 1);
                if (line) {
                    memcpy(line, p, len);
                    line[len] = '\0';
                    char *u = strstr(line, "URI=\"");
                    if (u) {
                        u += 5;
                        char *end = strchr(u, '"');
                        if (end) {
                            size_t ulen = (size_t)(end - u);
                            if (ulen >= 1535) ulen = 1535;
                            memcpy(init_rel, u, ulen);
                            init_rel[ulen] = '\0';
                        }
                    }
                    free(line);
                }
            } else if (strncmp(p, "#EXTINF:", 8) == 0) {
                float sec = strtof(p + 8, NULL);
                next_dur_ms = (sec > 0.1f) ? (uint32_t)(sec * 1000.0f + 0.5f) : 6000;
            } else if (p[0] != '#') {
                const char *q = memchr(p, '?', len);
                size_t path_len = q ? (size_t)(q - p) : len;
                if (q && !hls->seg_query[0]) {
                    size_t qlen = len - path_len;
                    if (qlen >= sizeof(hls->seg_query)) qlen = sizeof(hls->seg_query) - 1;
                    memcpy(hls->seg_query, q, qlen);
                    hls->seg_query[qlen] = '\0';
                }
                HlsSegment *seg = &hls->segs[hls->seg_count++];
                if (path_len >= sizeof(seg->path)) path_len = sizeof(seg->path) - 1;
                memcpy(seg->path, p, path_len);
                seg->path[path_len] = '\0';
                seg->start_ms = (uint32_t)cum_ms;
                seg->dur_ms   = next_dur_ms;
                cum_ms += next_dur_ms;
            }
        }

        if (!nl) break;
        p = nl + 1;
    }

    free(mb.data);
    hls->total_ms = cum_ms;

    if (init_rel && init_rel[0] && hls->seg_count > 0) {
        char *init_url = (char *)malloc(2048);
        if (init_url) {
            resolve_url(hls->origin, hls->base_url, init_rel, init_url, 2048);
            HttpBuf ib;
            if (http_get_mem(curl, init_url, hls->token, &ib, &code)) {
                hls->init_buf  = ib.data;
                hls->init_size = ib.size;
            }
            free(init_url);
        }
    }
    free(init_rel);

    curl_easy_cleanup(curl);
    return (hls->seg_count > 0);
}

static int hls_prefetch_thread(SceSize args, void *argp) {
    (void)args;
    HlsStream *hls = *(HlsStream **)argp;
    CURL *curl = curl_easy_init();
    if (!curl) return sceKernelExitDeleteThread(0);

    while (!hls->stop_req) {
        int base = hls->play_seg;
        int target = -1;

        sceKernelLockMutex(hls->mutex, 1, NULL);
        for (int off = 0; off < 3; off++) {
            int cand = base + off;
            if (cand < 0 || cand >= hls->seg_count) break;
            int sl = cand & (CACHE_SLOTS - 1);
            if (sl == hls->locked_slot) continue;
            if (hls->slot_seg[sl] != cand) {
                target = cand;
                break;
            }
        }
        sceKernelUnlockMutex(hls->mutex, 1);

        if (target < 0) {
            sceKernelDelayThread(15000);
            continue;
        }

        int sl = target & (CACHE_SLOTS - 1);
        char *rel = (char *)malloc(1600);
        char *seg_url = (char *)malloc(2048);
        if (!rel || !seg_url) {
            free(rel); free(seg_url);
            sceKernelDelayThread(50000);
            continue;
        }
        snprintf(rel, 1600, "%s%s", hls->segs[target].path, hls->seg_query);
        resolve_url(hls->origin, hls->base_url, rel, seg_url, 2048);
        free(rel);

        char tmp_p[96], fin_p[96];
        slot_path(sl, true, tmp_p, sizeof(tmp_p));
        slot_path(sl, false, fin_p, sizeof(fin_p));

        SceUID fd = sceIoOpen(tmp_p, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
        if (fd < 0) {
            free(seg_url);
            sceKernelDelayThread(50000);
            continue;
        }

        bool ok = true;
        if (hls->init_buf && hls->init_size > 0) {
            if (sceIoWrite(fd, hls->init_buf, hls->init_size) != (SceSSize)hls->init_size) ok = false;
        }

        FileWriteCtx fw = { .fd = fd, .hls = hls, .target_seg = target, .aborted = false };
        if (ok) {
            if (strncasecmp(seg_url, "http://", 7) == 0) {
                long code = 0;
                ok = http_get_file_scenet(seg_url, hls->token, &fw, &code);
                hls->last_http_code = code;
            } else {
                struct curl_slist *hdrs = NULL;
                if (hls->token[0]) {
                    char th[128];
                    snprintf(th, sizeof(th), "X-Emby-Token: %s", hls->token);
                    hdrs = curl_slist_append(hdrs, th);
                }
                curl_easy_reset(curl);
                curl_easy_setopt(curl, CURLOPT_URL, seg_url);
                if (hdrs) curl_easy_setopt(curl, CURLOPT_HTTPHEADER, hdrs);
                curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, file_write_cb);
                curl_easy_setopt(curl, CURLOPT_WRITEDATA, &fw);
                curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
                curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
                curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
                curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
                curl_easy_setopt(curl, CURLOPT_TIMEOUT, 45L);
                curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);
                CURLcode res = curl_easy_perform(curl);
                long code = 0;
                curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &code);
                if (hdrs) curl_slist_free_all(hdrs);
                hls->last_http_code = (res == CURLE_OK) ? code : -(long)res;
                if (res != CURLE_OK || code < 200 || code >= 300 || fw.aborted) ok = false;
            }
        }
        free(seg_url);

        sceIoClose(fd);

        if (ok && !hls->stop_req && target >= hls->play_seg) {
            sceKernelLockMutex(hls->mutex, 1, NULL);
            if (sl != hls->locked_slot) {
                sceIoRemove(fin_p);
                if (sceIoRename(tmp_p, fin_p) >= 0) {
                    hls->slot_seg[sl] = target;
                    hls->prefetch_errors = 0;
                } else {
                    sceIoRemove(tmp_p);
                }
            } else {
                sceIoRemove(tmp_p);
            }
            sceKernelUnlockMutex(hls->mutex, 1);
        } else {
            sceIoRemove(tmp_p);
            if (!fw.aborted && !hls->stop_req) {
                hls->prefetch_errors++;
                sceKernelDelayThread(150000);
            }
        }
    }

    curl_easy_cleanup(curl);
    return sceKernelExitDeleteThread(0);
}

static int av_audio_thread(SceSize args, void *argp) {
    (void)args;
    AvAudioCtx *ctx = *(AvAudioCtx **)argp;
    int cur_rate = 48000;
    int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, 1024, cur_rate, SCE_AUDIO_OUT_MODE_STEREO);
    if (port < 0) {
        port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, 1024, cur_rate, SCE_AUDIO_OUT_MODE_STEREO);
    }
    if (port < 0) return sceKernelExitDeleteThread(0);

    int vol[2] = { SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB };
    sceAudioOutSetVolume(port, SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH, vol);

    int16_t pcm_copy[2048];
    SceAvPlayerFrameInfo frame;
    memset(&frame, 0, sizeof(frame));
    while (ctx->running) {
        bool got = false;
        int sr = cur_rate;
        sceKernelLockMutex(ctx->mutex, 1, NULL);
        if (!ctx->paused && av_handle_valid(ctx->handle) && sceAvPlayerIsActive(ctx->handle)) {
            if (sceAvPlayerGetAudioData(ctx->handle, &frame) && frame.pData) {
                memcpy(pcm_copy, frame.pData, sizeof(pcm_copy));
                sr = (int)frame.details.audio.sampleRate;
                got = true;
            }
        }
        sceKernelUnlockMutex(ctx->mutex, 1);

        if (got) {
            if (sr >= 8000 && sr != cur_rate) {
                cur_rate = sr;
                sceAudioOutSetConfig(port, 1024, cur_rate, SCE_AUDIO_OUT_MODE_STEREO);
            }
            sceAudioOutOutput(port, pcm_copy);
        } else {
            sceKernelDelayThread(5000);
        }
    }

    sceAudioOutReleasePort(port);
    return sceKernelExitDeleteThread(0);
}

static void format_ms(uint64_t ms, char *dst, size_t dst_sz) {
    uint64_t sec = ms / 1000;
    uint64_t h = sec / 3600;
    uint64_t m = (sec % 3600) / 60;
    uint64_t s = sec % 60;
    if (h > 0) snprintf(dst, dst_sz, "%llu:%02llu:%02llu", (unsigned long long)h, (unsigned long long)m, (unsigned long long)s);
    else       snprintf(dst, dst_sz, "%02llu:%02llu", (unsigned long long)m, (unsigned long long)s);
}

static int find_seg_for_ms(const HlsStream *hls, uint64_t target_ms) {
    for (int i = 0; i < hls->seg_count; i++) {
        if ((uint64_t)hls->segs[i].start_ms + hls->segs[i].dur_ms > target_ms) return i;
    }
    return hls->seg_count - 1;
}

static void draw_player_hud(const JellyXMBAssets *assets, const char *title, bool is_direct_play,
                            bool paused, uint64_t cur_ms, uint64_t total_ms) {
    vita2d_draw_rectangle(0, 0, SCREEN_W, 64, RGBA8(0, 0, 0, 175));
    vita2d_draw_rectangle(0, SCREEN_H - 102, SCREEN_W, 102, RGBA8(0, 0, 0, 190));

    if (assets->font_bold) {
        vita2d_font_draw_text(assets->font_bold, 28, 38, RGBA8(255, 255, 255, 255), 22, title);
    }
    vita2d_font *fnt = assets->font_regular ? assets->font_regular : assets->font_light;
    if (fnt) {
        vita2d_font_draw_text(fnt, SCREEN_W - 220, 38, RGBA8(165, 212, 255, 230), 16,
                              i18n_str(is_direct_play ? STR_PLAYER_DIRECT_PLAY : STR_PLAYER_TRANSCODE));
    }

    vita2d_texture *state_ico = paused ? assets->icons[ICON_PLAYER_PAUSE] : assets->icons[ICON_PLAYER_PLAY];
    if (state_ico) vita2d_draw_texture_scale(state_ico, 28, SCREEN_H - 80, 0.9f, 0.9f);

    float prog = (total_ms > 0) ? ((float)cur_ms / (float)total_ms) : 0.0f;
    if (prog < 0.0f) prog = 0.0f;
    if (prog > 1.0f) prog = 1.0f;
    vita2d_draw_rectangle(86, SCREEN_H - 72, SCREEN_W - 120, 5, RGBA8(255, 255, 255, 45));
    vita2d_draw_rectangle(86, SCREEN_H - 72, (SCREEN_W - 120) * prog, 5, RGBA8(130, 195, 255, 235));

    char t_cur[24], t_tot[24], t_line[64];
    format_ms(cur_ms, t_cur, sizeof(t_cur));
    format_ms(total_ms, t_tot, sizeof(t_tot));
    snprintf(t_line, sizeof(t_line), "%s / %s", t_cur, t_tot);

    if (fnt) {
        vita2d_font_draw_text(fnt, 86, SCREEN_H - 46, RGBA8(255, 255, 255, 240), 17, t_line);
        vita2d_font_draw_text(fnt, 86, SCREEN_H - 20, RGBA8(185, 200, 225, 210), 15, i18n_str(STR_PLAYER_CONTROLS));
    }
}

static void show_player_error(const JellyXMBAssets *assets, const char *title, const char *msg) {
    SceCtrlData pad, old_pad;
    sceCtrlPeekBufferPositive(0, &old_pad, 1);
    for (int f = 0; f < 180; f++) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        uint32_t pressed = pad.buttons & ~old_pad.buttons;
        old_pad = pad;
        if (f > 15 && (pressed & (SCE_CTRL_CIRCLE | SCE_CTRL_CROSS))) break;

        vita2d_start_drawing();
        vita2d_clear_screen();
        vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(4, 6, 10, 255));
        if (assets->font_bold) {
            vita2d_font_draw_text(assets->font_bold, 64, 210, RGBA8(255, 160, 160, 255), 22, title);
        }
        if (assets->font_regular) {
            vita2d_font_draw_text(assets->font_regular, 64, 258, RGBA8(230, 238, 250, 240), 18, msg);
            vita2d_font_draw_text(assets->font_regular, 64, 304, RGBA8(165, 185, 215, 200), 16, i18n_str(STR_PLAYER_CONTROLS));
        }
        vita2d_end_drawing();
        vita2d_swap_buffers();
    }
}

bool player_play_movie(const JellyXMBAssets *assets, const JellyXMBConfig *cfg, const JellyfinItem *item, bool is_direct_play) {
    sceIoMkdir("ux0:/data/JellyXMB", 0777);
    sceIoMkdir(CACHE_DIR, 0777);
    cleanup_cache_files();

    vita2d_start_drawing();
    vita2d_clear_screen();
    vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 255));
    if (assets->font_regular) {
        int bw = vita2d_font_text_width(assets->font_regular, 20, i18n_str(STR_PLAYER_BUFFERING));
        vita2d_font_draw_text(assets->font_regular, (SCREEN_W - bw) / 2, 272, RGBA8(220, 232, 255, 240), 20, i18n_str(STR_PLAYER_BUFFERING));
    }
    vita2d_end_drawing();
    vita2d_swap_buffers();

    SceDateTime dt;
    sceRtcGetCurrentClockLocalTime(&dt);
    char session_id[64];
    char ms_id[64];
    snprintf(session_id, sizeof(session_id), "vf%02d%02d%02d%02d%04u",
             dt.hour, dt.minute, dt.second, dt.day, (unsigned)(dt.microsecond & 0xFFFF));

    char hls_url[768];
    jellyfin_resolve_hls(cfg, item, session_id, sizeof(session_id), ms_id, sizeof(ms_id), hls_url, sizeof(hls_url));
    jellyfin_report_playback(cfg, item->id, ms_id, session_id, true);

    HlsStream *hls = (HlsStream *)calloc(1, sizeof(HlsStream));
    if (!hls) return false;
    for (int i = 0; i < CACHE_SLOTS; i++) hls->slot_seg[i] = -1;
    hls->locked_slot = -1;
    snprintf(hls->token, sizeof(hls->token), "%s", cfg->access_token);

    if (!hls_load_playlist(hls, hls_url)) {
        char emsg[96];
        snprintf(emsg, sizeof(emsg), "Failed to load Jellyfin HLS stream (code %ld).", hls->last_http_code);
        free(hls->init_buf);
        free(hls);
        show_player_error(assets, item->name, emsg);
        return false;
    }

    sceSysmoduleLoadModule(SCE_SYSMODULE_AVPLAYER);

    hls->mutex = sceKernelCreateMutex("JellyXMBHlsMtx", 0, 0, NULL);
    HlsStream *hls_arg = hls;
    hls->prefetch_th = sceKernelCreateThread("JellyXMBHlsPrefetch", hls_prefetch_thread, 0x10000100, 0x10000, 0, 0, NULL);
    if (hls->prefetch_th >= 0) sceKernelStartThread(hls->prefetch_th, sizeof(hls_arg), &hls_arg);

    AvAudioCtx audio_ctx;
    memset(&audio_ctx, 0, sizeof(audio_ctx));
    audio_ctx.mutex   = sceKernelCreateMutex("JellyXMBAvAudMtx", 0, 0, NULL);
    audio_ctx.running = true;
    AvAudioCtx *aud_arg = &audio_ctx;
    SceUID audio_th = sceKernelCreateThread("JellyXMBAvAudio", av_audio_thread, 0x10000100, 0x8000, 0, 0, NULL);
    if (audio_th >= 0) sceKernelStartThread(audio_th, sizeof(aud_arg), &aud_arg);

    SceCtrlData pad, old_pad;
    sceCtrlPeekBufferPositive(0, &old_pad, 1);

    int hud_timer = 240;
    int tick_div  = 0;
    bool user_quit = false;
    uint64_t display_ms = 0;

    SceAvPlayerInitData init;
    memset(&init, 0, sizeof(init));
    init.memoryReplacement.allocate          = av_alloc;
    init.memoryReplacement.deallocate        = av_dealloc;
    init.memoryReplacement.allocateTexture   = av_gpu_alloc;
    init.memoryReplacement.deallocateTexture = av_gpu_dealloc;
    init.basePriority                        = 0xA0;
    init.numOutputVideoFrameBuffers          = 2;
    init.autoStart                           = 1;

    while (!user_quit && hls->play_seg < hls->seg_count) {
        int seg = hls->play_seg;
        int sl  = seg & (CACHE_SLOTS - 1);

        while (!user_quit) {
            sceKernelLockMutex(hls->mutex, 1, NULL);
            bool ready = (hls->slot_seg[sl] == seg);
            if (ready) hls->locked_slot = sl;
            sceKernelUnlockMutex(hls->mutex, 1);
            if (ready) break;

            sceCtrlPeekBufferPositive(0, &pad, 1);
            uint32_t pressed = pad.buttons & ~old_pad.buttons;
            old_pad = pad;
            if (pressed & SCE_CTRL_CIRCLE) {
                audio_play(XMB_SND_CANCEL);
                user_quit = true;
                break;
            }
            if (hls->prefetch_errors >= 5) {
                char emsg[96];
                snprintf(emsg, sizeof(emsg), "Network error downloading segment (code %ld).", hls->last_http_code);
                show_player_error(assets, item->name, emsg);
                user_quit = true;
                break;
            }

            vita2d_start_drawing();
            vita2d_clear_screen();
            vita2d_draw_rectangle(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 255));
            if (assets->font_regular) {
                int bw = vita2d_font_text_width(assets->font_regular, 20, i18n_str(STR_PLAYER_BUFFERING));
                vita2d_font_draw_text(assets->font_regular, (SCREEN_W - bw) / 2, 272, RGBA8(220, 232, 255, 240), 20, i18n_str(STR_PLAYER_BUFFERING));
            }
            draw_player_hud(assets, item->name, is_direct_play, audio_ctx.paused, display_ms, hls->total_ms);
            vita2d_end_drawing();
            vita2d_swap_buffers();
        }

        if (user_quit) break;

        char seg_file[96];
        slot_path(sl, false, seg_file, sizeof(seg_file));

        SceAvPlayerHandle handle = sceAvPlayerInit(&init);
        if (!av_handle_valid(handle)) {
            char emsg[96];
            snprintf(emsg, sizeof(emsg), "Failed to initialize SceAvPlayer (0x%08X).", (unsigned int)handle);
            hls->locked_slot = -1;
            show_player_error(assets, item->name, emsg);
            break;
        }
        int add_r = sceAvPlayerAddSource(handle, seg_file);
        if (add_r < 0) {
            char emsg[96];
            snprintf(emsg, sizeof(emsg), "SceAvPlayer rejected MP4 segment (0x%08X).", (unsigned int)add_r);
            sceAvPlayerClose(handle);
            hls->locked_slot = -1;
            show_player_error(assets, item->name, emsg);
            break;
        }

        sceKernelLockMutex(audio_ctx.mutex, 1, NULL);
        audio_ctx.handle = handle;
        sceKernelUnlockMutex(audio_ctx.mutex, 1);

        SceAvPlayerFrameInfo vframe;
        memset(&vframe, 0, sizeof(vframe));
        vita2d_texture *video_tex = NULL;
        bool started = false;
        bool seeked  = false;
        int  startup_wait = 0;
        uint64_t seg_play_ms = 0;
        uint64_t last_tick_us = sceKernelGetProcessTimeWide();
        uint64_t runtime_ms = (item->runtime_ticks > 0) ? (uint64_t)(item->runtime_ticks / 10000LL) : 0;
        uint64_t total_disp_ms = (runtime_ms > hls->total_ms) ? runtime_ms : hls->total_ms;

        while (!user_quit && !seeked) {
            if ((++tick_div & 63) == 0) sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);

            sceCtrlPeekBufferPositive(0, &pad, 1);
            uint32_t pressed = pad.buttons & ~old_pad.buttons;
            old_pad = pad;

            if (pressed & SCE_CTRL_CIRCLE) {
                audio_play(XMB_SND_CANCEL);
                user_quit = true;
                break;
            }
            if (pressed & (SCE_CTRL_CROSS | SCE_CTRL_START)) {
                audio_ctx.paused = !audio_ctx.paused;
                if (audio_ctx.paused) sceAvPlayerPause(handle);
                else                  sceAvPlayerResume(handle);
                hud_timer = 240;
            }
            if (pressed & SCE_CTRL_RTRIGGER) {
                uint64_t tgt = display_ms + 15000;
                if (tgt >= hls->total_ms) tgt = hls->total_ms > 2000 ? hls->total_ms - 2000 : 0;
                hls->play_seg = find_seg_for_ms(hls, tgt);
                display_ms = hls->segs[hls->play_seg].start_ms;
                audio_ctx.paused = false;
                hud_timer = 240;
                seeked = true;
                break;
            }
            if (pressed & SCE_CTRL_LTRIGGER) {
                uint64_t tgt = (display_ms > 15000) ? (display_ms - 15000) : 0;
                hls->play_seg = find_seg_for_ms(hls, tgt);
                display_ms = hls->segs[hls->play_seg].start_ms;
                audio_ctx.paused = false;
                hud_timer = 240;
                seeked = true;
                break;
            }
            if (pressed & SCE_CTRL_TRIANGLE) {
                hud_timer = (hud_timer > 0) ? 0 : 240;
            }

            bool active = (sceAvPlayerIsActive(handle) == SCE_TRUE);
            if (active) {
                started = true;
            } else if (started || ++startup_wait > 240) {
                break;
            }

            if (active && sceAvPlayerGetVideoData(handle, &vframe) && vframe.pData) {
                if (!video_tex && vframe.details.video.width > 0 && vframe.details.video.height > 0) {
                    video_tex = vita2d_create_empty_texture_format(
                        vframe.details.video.width,
                        vframe.details.video.height,
                        SCE_GXM_TEXTURE_FORMAT_YVU420P2_CSC1
                    );
                    if (video_tex) {
                        vita2d_texture_set_filters(video_tex, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
                    }
                }
                if (video_tex) sceGxmTextureSetData(&video_tex->gxm_tex, vframe.pData);
            }

            if (active) {
                uint64_t now_us = sceKernelGetProcessTimeWide();
                uint64_t dt_ms = (now_us > last_tick_us) ? ((now_us - last_tick_us) / 1000ULL) : 0;
                last_tick_us = now_us;
                if (!audio_ctx.paused && dt_ms < 500) {
                    seg_play_ms += dt_ms;
                    if (seg_play_ms > hls->segs[seg].dur_ms) seg_play_ms = hls->segs[seg].dur_ms;
                }
                display_ms = (uint64_t)hls->segs[seg].start_ms + seg_play_ms;
                if (total_disp_ms > 0 && display_ms > total_disp_ms) display_ms = total_disp_ms;
            } else {
                last_tick_us = sceKernelGetProcessTimeWide();
            }

            vita2d_start_drawing();
            vita2d_clear_screen();

            if (video_tex) {
                float vw = (float)vita2d_texture_get_width(video_tex);
                float vh = (float)vita2d_texture_get_height(video_tex);
                float sx = (float)SCREEN_W / vw;
                float sy = (float)SCREEN_H / vh;
                float scale = (sx < sy) ? sx : sy;
                float dw = vw * scale;
                float dh = vh * scale;
                vita2d_draw_texture_scale(video_tex, ((float)SCREEN_W - dw) * 0.5f, ((float)SCREEN_H - dh) * 0.5f, scale, scale);
            } else if (assets->font_regular) {
                int bw = vita2d_font_text_width(assets->font_regular, 20, i18n_str(STR_PLAYER_BUFFERING));
                vita2d_font_draw_text(assets->font_regular, (SCREEN_W - bw) / 2, 272, RGBA8(220, 232, 255, 240), 20, i18n_str(STR_PLAYER_BUFFERING));
            }

            if (hud_timer > 0) {
                hud_timer--;
                draw_player_hud(assets, item->name, is_direct_play, audio_ctx.paused, display_ms, total_disp_ms);
            }

            vita2d_end_drawing();
            vita2d_swap_buffers();
        }

        sceKernelLockMutex(audio_ctx.mutex, 1, NULL);
        audio_ctx.handle = 0;
        sceKernelUnlockMutex(audio_ctx.mutex, 1);

        if (video_tex) {
            vita2d_wait_rendering_done();
            vita2d_free_texture(video_tex);
        }
        sceAvPlayerStop(handle);
        sceAvPlayerClose(handle);

        sceKernelLockMutex(hls->mutex, 1, NULL);
        hls->locked_slot = -1;
        sceKernelUnlockMutex(hls->mutex, 1);

        if (!user_quit && !seeked) {
            if (!started) {
                show_player_error(assets, item->name, "Video decoder could not start segment.");
                user_quit = true;
            } else {
                hls->play_seg = seg + 1;
                if (hls->play_seg < hls->seg_count) {
                    display_ms = hls->segs[hls->play_seg].start_ms;
                }
            }
        }
    }

    audio_ctx.running = false;
    if (audio_th >= 0) sceKernelWaitThreadEnd(audio_th, NULL, NULL);
    if (audio_ctx.mutex >= 0) sceKernelDeleteMutex(audio_ctx.mutex);

    hls->stop_req = true;
    if (hls->prefetch_th >= 0) sceKernelWaitThreadEnd(hls->prefetch_th, NULL, NULL);
    if (hls->mutex >= 0) sceKernelDeleteMutex(hls->mutex);

    cleanup_cache_files();
    jellyfin_report_playback(cfg, item->id, ms_id, session_id, false);
    jellyfin_stop_transcode(cfg, session_id);
    free(hls->init_buf);
    free(hls);
    return true;
}
