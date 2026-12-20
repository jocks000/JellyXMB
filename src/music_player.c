#include "music_player.h"
#include "audio.h"
#include "bg.h"
#include "i18n.h"

#include <curl/curl.h>
#include <math.h>
#include <psp2/audioout.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/net/net.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define SCREEN_W         960
#define SCREEN_H         544
#define MUSIC_SR         48000
#define MUSIC_BUF_FRAMES 512
#define RING_SIZE        (128 * 1024)
#define VIS_BANDS        32
#define VIS_WAVE_PTS     128
#define STAR_COUNT       140
#define SKY_TEX_H        128

#define EARTH_MAP_W      512
#define EARTH_MAP_H      256
#define EARTH_SPHERE_SZ  360

typedef struct {
    uint8_t r, g, b;
    uint8_t cloud;
    uint8_t city;
} EarthTexel;

typedef struct {
    uint16_t lon_u;
    uint8_t  my;
    uint8_t  aa;
    uint8_t  light;
    uint8_t  rim_base;
    uint8_t  night_k;
    uint8_t  valid;
} SphereLutPx;

typedef struct {
    uint8_t  ring[RING_SIZE];
    uint32_t rd_pos;
    uint32_t wr_pos;
    SceUID   mutex;

    char     url[512];
    bool     demo_mode;
    volatile bool running;
    volatile bool paused;
    volatile bool stream_eof;
    volatile bool header_skipped;
    uint32_t wav_header_rem;
    uint64_t played_frames;

    float    dft_cos[VIS_BANDS][64];
    float    dft_sin[VIS_BANDS][64];

    float    bands[VIS_BANDS];
    float    peaks[VIS_BANDS];
    float    wave[VIS_WAVE_PTS];
    float    bass;
    float    mid;
    float    treble;
} MusicCtx;

typedef struct {
    float x, y;
    float brightness;
    float phase;
    float size;
} SpaceStar;

static uint32_t ring_used(const MusicCtx *c) {
    return (c->wr_pos - c->rd_pos + RING_SIZE) % RING_SIZE;
}

static uint32_t ring_free(const MusicCtx *c) {
    return RING_SIZE - 1 - ring_used(c);
}

static size_t curl_audio_cb(void *ptr, size_t size, size_t nmemb, void *userdata) {
    MusicCtx *c = (MusicCtx *)userdata;
    if (!c->running) return 0;

    const uint8_t *src = (const uint8_t *)ptr;
    size_t total = size * nmemb;
    size_t off = 0;

    if (!c->header_skipped) {
        if (total <= c->wav_header_rem) {
            c->wav_header_rem -= (uint32_t)total;
            if (c->wav_header_rem == 0) c->header_skipped = true;
            return total;
        }
        off = c->wav_header_rem;
        c->wav_header_rem = 0;
        c->header_skipped = true;
    }

    while (off < total && c->running) {
        sceKernelLockMutex(c->mutex, 1, NULL);
        uint32_t avail = ring_free(c);
        size_t chunk = total - off;
        if (chunk > avail) chunk = avail;
        if (chunk > 0) {
            uint32_t first = RING_SIZE - c->wr_pos;
            if (first > chunk) first = (uint32_t)chunk;
            memcpy(c->ring + c->wr_pos, src + off, first);
            if (chunk > first) memcpy(c->ring, src + off + first, chunk - first);
            c->wr_pos = (c->wr_pos + (uint32_t)chunk) % RING_SIZE;
            off += chunk;
        }
        sceKernelUnlockMutex(c->mutex, 1);
        if (chunk == 0) sceKernelDelayThread(4000);
    }
    return c->running ? total : 0;
}

static bool stream_audio_scenet(MusicCtx *c) {
    if (strncasecmp(c->url, "http://", 7) != 0) return false;
    const char *hp = c->url + 7;
    const char *slash = strchr(hp, '/');
    const char *req_path = slash ? slash : "/";
    size_t hplen = slash ? (size_t)(slash - hp) : strlen(hp);
    if (hplen == 0 || hplen >= 128) return true;

    char host[128];
    int port = 80;
    const char *col = NULL;
    for (size_t i = 0; i < hplen; i++) {
        if (hp[i] == ':') col = hp + i;
    }
    if (col) {
        size_t hl = (size_t)(col - hp);
        if (hl == 0 || hl >= sizeof(host)) return true;
        memcpy(host, hp, hl);
        host[hl] = '\0';
        port = atoi(col + 1);
        if (port <= 0 || port > 65535) port = 80;
    } else {
        memcpy(host, hp, hplen);
        host[hplen] = '\0';
    }

    SceNetInAddr ip;
    if (sceNetInetPton(SCE_NET_AF_INET, host, &ip) != 1) {
        int rid = sceNetResolverCreate("ms_dns", NULL, 0);
        if (rid < 0) return true;
        int rr = sceNetResolverStartNtoa(rid, host, &ip, 0, 0, 0);
        sceNetResolverDestroy(rid);
        if (rr < 0) return true;
    }

    int sock = sceNetSocket("ms_http", SCE_NET_AF_INET, SCE_NET_SOCK_STREAM, 0);
    if (sock < 0) return true;
    int tmo = 10000000;
    sceNetSetsockopt(sock, SCE_NET_SOL_SOCKET, SCE_NET_SO_RCVTIMEO, &tmo, sizeof(tmo));
    sceNetSetsockopt(sock, SCE_NET_SOL_SOCKET, SCE_NET_SO_SNDTIMEO, &tmo, sizeof(tmo));

    SceNetSockaddrIn sa;
    memset(&sa, 0, sizeof(sa));
    sa.sin_len = sizeof(sa);
    sa.sin_family = SCE_NET_AF_INET;
    sa.sin_port = sceNetHtons((uint16_t)port);
    sa.sin_addr = ip;

    if (sceNetConnect(sock, (const SceNetSockaddr *)&sa, sizeof(sa)) < 0) {
        sceNetSocketClose(sock);
        return true;
    }

    char req[1024];
    int rlen = snprintf(req, sizeof(req),
        "GET %s HTTP/1.1\r\nHost: %s:%d\r\nAccept: */*\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
        req_path, host, port);
    size_t sent = 0;
    while (sent < (size_t)rlen) {
        int r = sceNetSend(sock, req + sent, (unsigned int)((size_t)rlen - sent), 0);
        if (r <= 0) { sceNetSocketClose(sock); return true; }
        sent += (size_t)r;
    }

    char hdr[2048];
    size_t hlen = 0;
    int hdr_end = -1;
    while (hlen + 1 < sizeof(hdr) && c->running) {
        int r = sceNetRecv(sock, hdr + hlen, (unsigned int)(sizeof(hdr) - 1 - hlen), 0);
        if (r <= 0) break;
        hlen += (size_t)r;
        hdr[hlen] = '\0';
        char *eoh = strstr(hdr, "\r\n\r\n");
        if (eoh) { hdr_end = (int)(eoh - hdr) + 4; break; }
    }
    if (hdr_end < 0) { sceNetSocketClose(sock); return true; }

    bool chunked = false;
    char *te = strstr(hdr, "Transfer-Encoding:");
    if (!te) te = strstr(hdr, "transfer-encoding:");
    if (te && te < hdr + hdr_end) {
        char *chk = strstr(te, "chunked");
        if (chk && chk < hdr + hdr_end) chunked = true;
    }

    int cstate = 0;
    size_t crem = 0, chex_len = 0;
    char chex[20];
    bool cdone = false;

    uint8_t tmp[4096];
    const uint8_t *first_ptr = (const uint8_t *)(hdr + hdr_end);
    size_t first_len = hlen - (size_t)hdr_end;
    bool first = true;

    while (c->running && !cdone) {
        const uint8_t *buf;
        size_t blen;
        if (first) {
            first = false;
            buf = first_ptr;
            blen = first_len;
            if (blen == 0) continue;
        } else {
            int r = sceNetRecv(sock, tmp, sizeof(tmp), 0);
            if (r <= 0) break;
            buf = tmp;
            blen = (size_t)r;
        }
        if (!chunked) {
            if (curl_audio_cb((void *)buf, 1, blen, c) == 0) break;
        } else {
            size_t i = 0;
            while (i < blen && !cdone && c->running) {
                if (cstate == 0) {
                    char ch = (char)buf[i++];
                    if (ch == '\n') {
                        chex[chex_len] = '\0';
                        crem = (size_t)strtoul(chex, NULL, 16);
                        chex_len = 0;
                        if (crem == 0) cdone = true;
                        else cstate = 1;
                    } else if (ch != '\r' && chex_len + 1 < sizeof(chex)) {
                        chex[chex_len++] = ch;
                    }
                } else if (cstate == 1) {
                    size_t take = (blen - i) < crem ? (blen - i) : crem;
                    if (take > 0) {
                        if (curl_audio_cb((void *)(buf + i), 1, take, c) == 0) { cdone = true; break; }
                        i += take;
                        crem -= take;
                    }
                    if (crem == 0) cstate = 2;
                } else {
                    if ((char)buf[i++] == '\n') cstate = 0;
                }
            }
        }
    }
    sceNetSocketClose(sock);
    return true;
}

static int net_stream_thread(SceSize args, void *argp) {
    (void)args;
    MusicCtx *c = *(MusicCtx **)argp;

    if (!stream_audio_scenet(c)) {
        CURL *curl = curl_easy_init();
        if (curl) {
            curl_easy_setopt(curl, CURLOPT_URL, c->url);
            curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_audio_cb);
            curl_easy_setopt(curl, CURLOPT_WRITEDATA, c);
            curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
            curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
            curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 8L);
            curl_easy_perform(curl);
            curl_easy_cleanup(curl);
        }
    }
    c->stream_eof = true;
    return sceKernelExitDeleteThread(0);
}

static void init_dft_luts(MusicCtx *c) {
    for (int b = 0; b < VIS_BANDS; b++) {
        float freq = 1.0f + (float)b * 0.92f;
        for (int n = 0; n < 64; n++) {
            float ang = (6.2831853f * freq * (float)n) * (1.0f / 64.0f);
            float win = (0.5f - 0.5f * cosf((6.2831853f * (float)n) * (1.0f / 64.0f))) * 0.17f;
            c->dft_cos[b][n] = cosf(ang) * win;
            c->dft_sin[b][n] = sinf(ang) * win;
        }
    }
}

static void analyze_pcm(MusicCtx *c, const int16_t *pcm, int frames) {
    float mono64[64];
    int step_w = frames / VIS_WAVE_PTS;
    if (step_w < 1) step_w = 1;

    for (int i = 0; i < VIS_WAVE_PTS; i++) {
        int idx = i * step_w;
        if (idx >= frames) idx = frames - 1;
        float s = ((float)pcm[idx * 2] + (float)pcm[idx * 2 + 1]) * (0.5f / 32768.0f);
        c->wave[i] = c->wave[i] * 0.50f + s * 0.50f;
        if ((i & 1) == 0) mono64[i >> 1] = s;
    }

    float b_sum = 0.0f, m_sum = 0.0f, t_sum = 0.0f;
    for (int b = 0; b < VIS_BANDS; b++) {
        const float *cc = c->dft_cos[b];
        const float *cs = c->dft_sin[b];
        float re = 0.0f, im = 0.0f;
        for (int n = 0; n < 64; n++) {
            float v = mono64[n];
            re += v * cc[n];
            im -= v * cs[n];
        }
        float mag = sqrtf(re * re + im * im);
        if (mag > 1.0f) mag = 1.0f;

        float smooth = (mag > c->bands[b]) ? 0.58f : 0.14f;
        c->bands[b] += (mag - c->bands[b]) * smooth;
        if (c->bands[b] > c->peaks[b]) c->peaks[b] = c->bands[b];
        else                           c->peaks[b] *= 0.975f;

        if (b < 6)       b_sum += c->bands[b];
        else if (b < 18) m_sum += c->bands[b];
        else             t_sum += c->bands[b];
    }

    c->bass   = b_sum * (1.0f / 6.0f);
    c->mid    = m_sum * (1.0f / 12.0f);
    c->treble = t_sum * (1.0f / (float)(VIS_BANDS - 18));
}

static void synth_ambient_demo(int16_t *pcm, int frames, uint64_t start_frame) {
    static const float chords[4][4] = {
        { 130.81f, 196.00f, 246.94f, 293.66f },
        { 110.00f, 164.81f, 220.00f, 246.94f },
        {  87.31f, 130.81f, 164.81f, 220.00f },
        {  98.00f, 146.83f, 196.00f, 246.94f },
    };
    static const float arp[8] = { 523.25f, 659.25f, 783.99f, 987.77f, 783.99f, 659.25f, 587.33f, 493.88f };

    const double inv_sr = 1.0 / (double)MUSIC_SR;
    for (int i = 0; i < frames; i++) {
        double t = (double)(start_frame + (uint64_t)i) * inv_sr;
        int chord_idx = ((int)(t * 0.25)) & 3;
        float beat = (float)fmod(t, 1.0);
        float sub_env = expf(-beat * 5.2f);

        float pad = 0.0f;
        for (int k = 0; k < 4; k++) {
            float f = chords[chord_idx][k];
            float a = (float)(6.2831853 * f * t);
            pad += sinf(a) * 0.12f + sinf(a * 1.003f + 0.7f) * 0.06f;
        }
        float bass = sinf((float)(6.2831853 * (chords[chord_idx][0] * 0.5f) * t)) * (0.26f * sub_env);

        int arp_idx = ((int)(t * 2.0)) & 7;
        float arp_env = expf((float)(-fmod(t * 2.0, 1.0) * 6.0));
        float chime = sinf((float)(6.2831853 * arp[arp_idx] * t)) * (0.10f * arp_env);

        float l = pad + bass + chime * 0.85f;
        float r = pad * 0.96f + bass + chime * 1.15f;
        if (l > 0.95f) l = 0.95f;
        if (l < -0.95f) l = -0.95f;
        if (r > 0.95f) r = 0.95f;
        if (r < -0.95f) r = -0.95f;

        pcm[i * 2]     = (int16_t)(l * 26000.0f);
        pcm[i * 2 + 1] = (int16_t)(r * 26000.0f);
    }
}

static int playback_thread(SceSize args, void *argp) {
    (void)args;
    MusicCtx *c = *(MusicCtx **)argp;

    int port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, MUSIC_BUF_FRAMES, MUSIC_SR, SCE_AUDIO_OUT_MODE_STEREO);
    if (port < 0) return sceKernelExitDeleteThread(0);

    int vol[2] = { SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB };
    sceAudioOutSetVolume(port, SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH, vol);

    int16_t pcm[MUSIC_BUF_FRAMES * 2];
    const uint32_t need_bytes = MUSIC_BUF_FRAMES * 4;

    while (c->running) {
        if (c->paused) {
            memset(pcm, 0, sizeof(pcm));
            analyze_pcm(c, pcm, MUSIC_BUF_FRAMES);
            sceAudioOutOutput(port, pcm);
            continue;
        }

        if (c->demo_mode) {
            synth_ambient_demo(pcm, MUSIC_BUF_FRAMES, c->played_frames);
            c->played_frames += MUSIC_BUF_FRAMES;
            analyze_pcm(c, pcm, MUSIC_BUF_FRAMES);
            sceAudioOutOutput(port, pcm);
            continue;
        }

        uint32_t got = 0;
        sceKernelLockMutex(c->mutex, 1, NULL);
        if (ring_used(c) >= need_bytes) {
            uint32_t first = RING_SIZE - c->rd_pos;
            if (first > need_bytes) first = need_bytes;
            memcpy(pcm, c->ring + c->rd_pos, first);
            if (need_bytes > first) memcpy(((uint8_t *)pcm) + first, c->ring, need_bytes - first);
            c->rd_pos = (c->rd_pos + need_bytes) % RING_SIZE;
            got = need_bytes;
        }
        sceKernelUnlockMutex(c->mutex, 1);

        if (got == need_bytes) {
            c->played_frames += MUSIC_BUF_FRAMES;
            analyze_pcm(c, pcm, MUSIC_BUF_FRAMES);
            sceAudioOutOutput(port, pcm);
        } else if (c->stream_eof) {
            break;
        } else {
            memset(pcm, 0, sizeof(pcm));
            sceAudioOutOutput(port, pcm);
        }
    }

    sceAudioOutReleasePort(port);
    return sceKernelExitDeleteThread(0);
}

static EarthTexel *bake_hd_earth_map(void) {
    EarthTexel *map = (EarthTexel *)calloc((size_t)EARTH_MAP_W * EARTH_MAP_H, sizeof(EarthTexel));
    if (!map) return NULL;

    vita2d_texture *et = assets_load_image_file("app0:assets/visualizers/gaia_earth.png");
    vita2d_texture *ct = assets_load_image_file("app0:assets/visualizers/gaia_clouds.png");
    vita2d_texture *st = assets_load_image_file("app0:assets/visualizers/gaia_specular.png");

    if (et) {
        const uint32_t *ep = (const uint32_t *)vita2d_texture_get_datap(et);
        unsigned int ew = vita2d_texture_get_width(et);
        unsigned int eh = vita2d_texture_get_height(et);
        unsigned int es = vita2d_texture_get_stride(et) >> 2;
        const uint32_t *cp = ct ? (const uint32_t *)vita2d_texture_get_datap(ct) : NULL;
        unsigned int cw = ct ? vita2d_texture_get_width(ct) : 0;
        unsigned int ch = ct ? vita2d_texture_get_height(ct) : 0;
        unsigned int cs = ct ? (vita2d_texture_get_stride(ct) >> 2) : 0;
        const uint32_t *sp = st ? (const uint32_t *)vita2d_texture_get_datap(st) : NULL;
        unsigned int sw = st ? vita2d_texture_get_width(st) : 0;
        unsigned int sh = st ? vita2d_texture_get_height(st) : 0;
        unsigned int ss = st ? (vita2d_texture_get_stride(st) >> 2) : 0;

        for (int y = 0; y < EARTH_MAP_H; y++) {
            unsigned int ey = (unsigned int)y * eh / EARTH_MAP_H;
            unsigned int cy = ch ? ((unsigned int)y * ch / EARTH_MAP_H) : 0;
            unsigned int sy = sh ? ((unsigned int)y * sh / EARTH_MAP_H) : 0;
            for (int x = 0; x < EARTH_MAP_W; x++) {
                unsigned int ex = (unsigned int)x * ew / EARTH_MAP_W;
                uint32_t p = ep[ey * es + ex];
                EarthTexel *tx = &map[y * EARTH_MAP_W + x];
                tx->r = (uint8_t)(p & 0xFF);
                tx->g = (uint8_t)((p >> 8) & 0xFF);
                tx->b = (uint8_t)((p >> 16) & 0xFF);
                if (cp && cw) {
                    unsigned int cx = (unsigned int)x * cw / EARTH_MAP_W;
                    tx->cloud = (uint8_t)((cp[cy * cs + cx] >> 24) & 0xFF);
                }
                if (sp && sw) {
                    unsigned int sx = (unsigned int)x * sw / EARTH_MAP_W;
                    uint8_t sm = (uint8_t)(sp[sy * ss + sx] & 0xFF);
                    tx->city = (sm < 40 && (tx->r + tx->g) > 130) ? (uint8_t)((tx->r + tx->g) >> 1) : 0;
                }
            }
        }
    }
    if (et) vita2d_free_texture(et);
    if (ct) vita2d_free_texture(ct);
    if (st) vita2d_free_texture(st);
    return map;
}

static SphereLutPx *bake_sphere_lut(void) {
    SphereLutPx *lut = (SphereLutPx *)calloc((size_t)EARTH_SPHERE_SZ * EARTH_SPHERE_SZ, sizeof(SphereLutPx));
    if (!lut) return NULL;

    const float half    = (float)EARTH_SPHERE_SZ * 0.5f;
    const float rad     = half - 4.0f;
    const float inv_rad = 1.0f / rad;
    const float lx = -0.62f, ly = -0.30f, lz = 0.72f;
    const float inv_2pi = 1.0f / 6.2831853f;
    const float inv_pi  = 1.0f / 3.1415926f;

    for (int py = 0; py < EARTH_SPHERE_SZ; py++) {
        float ny = ((float)py - half) * inv_rad;
        float ny2 = ny * ny;
        if (ny2 >= 1.0f) continue;

        int my = (int)((asinf(ny) * inv_pi + 0.5f) * (float)(EARTH_MAP_H - 1));
        if (my < 0) my = 0;
        if (my >= EARTH_MAP_H) my = EARTH_MAP_H - 1;

        for (int px = 0; px < EARTH_SPHERE_SZ; px++) {
            float nx = ((float)px - half) * inv_rad;
            float r2 = nx * nx + ny2;
            if (r2 >= 1.0f) continue;

            float nz    = sqrtf(1.0f - r2);
            float edge  = sqrtf(r2);
            float aa    = (edge > 0.985f) ? ((1.0f - edge) * (1.0f / 0.015f)) : 1.0f;
            float ndotl = nx * lx + ny * ly + nz * lz;
            float light = (ndotl > 0.0f) ? (0.11f + 0.94f * ndotl) : 0.06f;
            if (light > 1.0f) light = 1.0f;
            float rim_b = powf(1.0f - nz, 2.8f);
            float nk    = (ndotl < -0.04f) ? fminf(1.0f, (-ndotl - 0.04f) * 3.5f) : 0.0f;

            SphereLutPx *p = &lut[py * EARTH_SPHERE_SZ + px];
            p->lon_u    = (uint16_t)(((atan2f(nx, nz) * inv_2pi + 0.5f) * (float)EARTH_MAP_W)) & (EARTH_MAP_W - 1);
            p->my       = (uint8_t)my;
            p->aa       = (uint8_t)(aa * 255.0f);
            p->light    = (uint8_t)(light * 255.0f);
            p->rim_base = (uint8_t)(rim_b * 255.0f);
            p->night_k  = (uint8_t)(nk * 255.0f);
            p->valid    = 1;
        }
    }
    return lut;
}

static void render_hd_earth_sphere_fast(vita2d_texture *tex, const EarthTexel *map, const SphereLutPx *lut, float spin, float bass) {
    uint32_t *pix = (uint32_t *)vita2d_texture_get_datap(tex);
    unsigned int stride = vita2d_texture_get_stride(tex) >> 2;
    const float inv_2pi = 1.0f / 6.2831853f;

    const int spin_px  = (int)(spin * inv_2pi * (float)EARTH_MAP_W) & (EARTH_MAP_W - 1);
    const int cloud_px = (int)(spin * 1.32f * inv_2pi * (float)EARTH_MAP_W) & (EARTH_MAP_W - 1);
    const int rim_mul  = (int)((0.72f + bass * 0.78f) * 256.0f);
    const int city_mul = (int)((0.75f + bass * 0.65f) * 256.0f);

    for (int py = 0; py < EARTH_SPHERE_SZ; py++) {
        uint32_t *out_row = pix + py * stride;
        const SphereLutPx *lut_row = lut + py * EARTH_SPHERE_SZ;
        for (int px = 0; px < EARTH_SPHERE_SZ; px++) {
            const SphereLutPx *sp = &lut_row[px];
            if (!sp->valid) {
                out_row[px] = 0;
                continue;
            }
            const EarthTexel *row = map + ((int)sp->my * EARTH_MAP_W);
            const EarthTexel *tl  = &row[(sp->lon_u + spin_px)  & (EARTH_MAP_W - 1)];
            const EarthTexel *tc  = &row[(sp->lon_u + cloud_px) & (EARTH_MAP_W - 1)];

            int ca = tc->cloud;
            int br = tl->r + (((246 - tl->r) * ca) >> 8);
            int bg = tl->g + (((250 - tl->g) * ca) >> 8);
            int bb = tl->b + (((255 - tl->b) * ca) >> 8);

            int lt  = sp->light;
            int rim = (sp->rim_base * rim_mul) >> 8;

            int rr = ((br * lt) >> 8) + ((58  * rim) >> 8);
            int gg = ((bg * lt) >> 8) + ((155 * rim) >> 8);
            int bl = ((bb * lt) >> 8) + ((255 * rim) >> 8);

            if (sp->night_k && tl->city && ca < 115) {
                int glow = (((tl->city * sp->night_k) >> 8) * city_mul) >> 8;
                rr += (255 * glow) >> 8;
                gg += (192 * glow) >> 8;
                bl += (85  * glow) >> 8;
            }

            if (rr > 255) rr = 255;
            if (gg > 255) gg = 255;
            if (bl > 255) bl = 255;
            out_row[px] = RGBA8((uint8_t)rr, (uint8_t)gg, (uint8_t)bl, sp->aa);
        }
    }
}

static void fill_space_sky_tex(vita2d_texture *tex) {
    uint32_t *pix = (uint32_t *)vita2d_texture_get_datap(tex);
    unsigned int stride = vita2d_texture_get_stride(tex) >> 2;
    for (int y = 0; y < SKY_TEX_H; y++) {
        float k = (float)y / (float)(SKY_TEX_H - 1);
        uint32_t col = RGBA8((uint8_t)(2 + k * 6), (uint8_t)(4 + k * 14), (uint8_t)(12 + k * 32), 255);
        uint32_t *row = pix + y * stride;
        row[0] = col; row[1] = col; row[2] = col; row[3] = col;
    }
}

static void fill_canyon_sky_tex(vita2d_texture *tex, float bass, float mid) {
    uint32_t *pix = (uint32_t *)vita2d_texture_get_datap(tex);
    unsigned int stride = vita2d_texture_get_stride(tex) >> 2;
    for (int y = 0; y < SKY_TEX_H; y++) {
        float k = (float)y / (float)(SKY_TEX_H - 1);
        float glow = (k > 0.30f) ? (1.0f - fabsf(k - 0.54f) * 2.1f) : 0.0f;
        if (glow < 0.0f) glow = 0.0f;
        float rf = 22.0f + k * 68.0f + glow * (130.0f + bass * 62.0f);
        float gf = 14.0f + k * 34.0f + glow * (78.0f  + mid  * 42.0f);
        float bf = 46.0f + (1.0f - k) * 62.0f + glow * 26.0f;
        uint32_t col = RGBA8((uint8_t)(rf > 255 ? 255 : rf), (uint8_t)(gf > 255 ? 255 : gf), (uint8_t)(bf > 255 ? 255 : bf), 255);
        uint32_t *row = pix + y * stride;
        row[0] = col; row[1] = col; row[2] = col; row[3] = col;
    }
}

static void draw_vis_gaia(const JellyXMBAssets *assets, const MusicCtx *c, vita2d_texture *sky_tex, vita2d_texture *earth, const SpaceStar *stars, float t) {
    if (sky_tex) {
        vita2d_draw_texture_scale(sky_tex, 0.0f, 0.0f, (float)SCREEN_W / 4.0f, (float)SCREEN_H / (float)SKY_TEX_H);
    }

    vita2d_texture *spark = assets->icons[ICON_PARTICLE_SPARK];
    for (int i = 0; i < STAR_COUNT; i++) {
        float tw = 0.45f + 0.55f * sinf(t * 2.2f + stars[i].phase);
        float af = (stars[i].brightness * tw + c->treble * 0.45f) * 235.0f;
        uint8_t a = (uint8_t)(af > 255.0f ? 255.0f : af);
        if (spark && stars[i].size > 0.42f) {
            float s = stars[i].size * (0.65f + c->treble * 0.45f);
            vita2d_draw_texture_tint_scale(spark, stars[i].x - 16 * s, stars[i].y - 16 * s, s, s, RGBA8(220, 238, 255, a));
        } else {
            vita2d_draw_fill_circle(stars[i].x, stars[i].y, 1.0f + stars[i].size * 0.8f, RGBA8(225, 240, 255, a));
        }
    }

    float cx = SCREEN_W * 0.5f;
    float cy = SCREEN_H * 0.47f;
    float scale = 1.00f + c->bass * 0.055f;
    float r_base = ((float)EARTH_SPHERE_SZ * 0.5f - 4.0f) * scale;

    for (int k = 10; k >= 1; k--) {
        float fk = (float)k * 0.1f;
        float rad = r_base + fk * (44.0f + c->bass * 32.0f);
        float alpha_f = (1.0f - fk) * (1.0f - fk) * (26.0f + c->bass * 26.0f);
        vita2d_draw_fill_circle(cx, cy, rad, RGBA8(68, 162, 255, (uint8_t)alpha_f));
    }

    if (earth) {
        float dw = (float)EARTH_SPHERE_SZ * scale;
        vita2d_draw_texture_scale(earth, cx - dw * 0.5f, cy - dw * 0.5f, scale, scale);
    }

    if (spark) {
        for (int i = 0; i < VIS_BANDS; i++) {
            float ang = ((float)i / (float)VIS_BANDS) * 6.283185f + t * 0.22f;
            float e = c->bands[i];
            float rx = cx + cosf(ang) * (r_base + 54.0f + e * 42.0f);
            float ry = cy + sinf(ang) * (r_base * 0.34f + e * 18.0f);
            float s = 0.24f + e * 0.44f;
            vita2d_draw_texture_tint_scale(spark, rx - 16 * s, ry - 16 * s, s, s, RGBA8(170, 225, 255, (uint8_t)(85 + e * 170)));
        }
    }
}

static void draw_vis_canyon(const JellyXMBAssets *assets, const MusicCtx *c, vita2d_texture *canyon_sky, float t) {
    if (canyon_sky) {
        fill_canyon_sky_tex(canyon_sky, c->bass, c->mid);
        vita2d_draw_texture_scale(canyon_sky, 0.0f, 0.0f, (float)SCREEN_W / 4.0f, (float)SCREEN_H / (float)SKY_TEX_H);
    }

    const int segs = 96;
    const float dx = (float)SCREEN_W / (float)segs;
    for (int layer = 0; layer < 8; layer++) {
        float depth  = (float)layer / 7.0f;
        float base_y = 212.0f + depth * 238.0f;
        float amp    = 26.0f + depth * 76.0f;
        float rf     = 192.0f - depth * 134.0f + c->bass * 36.0f;
        float gf     = 114.0f - depth * 82.0f  + c->mid  * 26.0f;
        float bf     = 74.0f  - depth * 48.0f;
        uint32_t ridge_col = RGBA8((uint8_t)(rf > 255 ? 255 : rf), (uint8_t)(gf > 255 ? 255 : gf), (uint8_t)(bf < 12 ? 12 : bf), 232);
        uint32_t rim_col   = RGBA8(255, (uint8_t)(212 - depth * 68), (uint8_t)(128 - depth * 44), (uint8_t)(145 + c->bass * 105));

        float freq = 0.0055f + depth * 0.0042f;
        float spd  = 0.48f + depth * 0.42f;
        float w_amp = 16.0f + depth * 20.0f;

        float a1 = t * spd + (float)layer;
        float s1 = sinf(a1), c1 = cosf(a1);
        float ds1 = sinf(freq * dx), dc1 = cosf(freq * dx);

        float a2 = -t * 0.3f;
        float s2 = sinf(a2), c2 = cosf(a2);
        float ds2 = sinf(0.003f * dx), dc2 = cosf(0.003f * dx);

        float prev_e = c->bands[(layer * 3) % VIS_BANDS];
        float prev_y = base_y - (s1 * w_amp + c2 * 9.0f + prev_e * amp);

        for (int s = 0; s < segs; s++) {
            float ns1 = s1 * dc1 + c1 * ds1;
            float nc1 = c1 * dc1 - s1 * ds1;
            s1 = ns1; c1 = nc1;

            float ns2 = s2 * dc2 + c2 * ds2;
            float nc2 = c2 * dc2 - s2 * ds2;
            s2 = ns2; c2 = nc2;

            float fb = fmodf(((float)(s + 1) / (float)segs) * (float)VIS_BANDS + (float)layer * 2.5f, (float)VIS_BANDS);
            int idx = (int)fb;
            float frac = fb - (float)idx;
            float e2 = c->bands[idx % VIS_BANDS] * (1.0f - frac) + c->bands[(idx + 1) % VIS_BANDS] * frac;

            float x1 = (float)s * dx;
            float y2 = base_y - (s1 * w_amp + c2 * 9.0f + e2 * amp);
            float y_top = (prev_y < y2) ? prev_y : y2;

            vita2d_draw_rectangle(x1, y_top, dx + 0.8f, (float)SCREEN_H - y_top, ridge_col);
            vita2d_draw_line(x1, prev_y, x1 + dx, y2, rim_col);
            prev_y = y2;
        }
    }

    vita2d_texture *spark = assets->icons[ICON_PARTICLE_SPARK];
    if (spark) {
        for (int i = 0; i < 28; i++) {
            float sx = fmodf((float)(i * 59) + t * (16.0f + (i % 6) * 5.0f), (float)SCREEN_W);
            float sy = 135.0f + sinf(t * 0.85f + i * 1.1f) * 95.0f;
            float sc = 0.22f + c->treble * 0.45f;
            vita2d_draw_texture_tint_scale(spark, sx - 16 * sc, sy - 16 * sc, sc, sc, RGBA8(255, 228, 172, 165));
        }
    }
}

static void draw_vis_classic(const JellyXMBAssets *assets, const MusicCtx *c, float t) {
    bg_update_and_draw(assets, 0.016f, 0.96f);

    uint8_t ar, ag, ab;
    bg_get_accent_rgb(&ar, &ag, &ab);

    const int fine_bars = 64;
    const float bar_w = (float)(SCREEN_W - 128) / (float)fine_bars;
    for (int i = 0; i < fine_bars; i++) {
        float fi = (float)i * 0.5f;
        int b0 = (int)fi;
        int b1 = (b0 + 1 < VIS_BANDS) ? (b0 + 1) : b0;
        float frac = fi - (float)b0;
        float val  = c->bands[b0] * (1.0f - frac) + c->bands[b1] * frac;
        float peak = c->peaks[b0] * (1.0f - frac) + c->peaks[b1] * frac;

        float h  = 8.0f + val * 182.0f;
        float ph = 8.0f + peak * 182.0f;
        float bx = 64.0f + i * bar_w;

        vita2d_draw_rectangle(bx + 1.5f, 350.0f - h, bar_w - 3.0f, h, RGBA8(ar, ag, ab, 108));
        vita2d_draw_rectangle(bx + 1.5f, 350.0f - ph - 3.0f, bar_w - 3.0f, 3.0f, RGBA8(245, 250, 255, 215));
        vita2d_draw_rectangle(bx + 1.5f, 350.0f, bar_w - 3.0f, h * 0.34f, RGBA8(ar, ag, ab, 34));
    }

    float step_x = (float)SCREEN_W / (float)(VIS_WAVE_PTS - 1);
    for (int layer = 0; layer < 4; layer++) {
        float base_y = 240.0f + (layer - 1.5f) * 28.0f;
        float gain   = 122.0f - layer * 18.0f;
        float s_amp  = 14.0f + c->bass * 26.0f;
        uint32_t core = RGBA8(248, 251, 255, (uint8_t)(225 - layer * 42));
        uint32_t halo = RGBA8(ar, ag, ab, (uint8_t)(115 - layer * 22));

        float a = t * (1.7f + layer * 0.45f);
        float sw = sinf(a), cw = cosf(a);
        float dsw = sinf(0.0075f * step_x), dcw = cosf(0.0075f * step_x);

        float prev_y = base_y + c->wave[0] * gain + sw * s_amp;
        for (int i = 0; i < VIS_WAVE_PTS - 1; i++) {
            float nsw = sw * dcw + cw * dsw;
            float ncw = cw * dcw - sw * dsw;
            sw = nsw; cw = ncw;

            float x1 = (float)i * step_x;
            float y2 = base_y + c->wave[i + 1] * gain + sw * s_amp;
            vita2d_draw_line(x1, prev_y - 1.5f, x1 + step_x, y2 - 1.5f, halo);
            vita2d_draw_line(x1, prev_y,        x1 + step_x, y2,        core);
            vita2d_draw_line(x1, prev_y + 1.5f, x1 + step_x, y2 + 1.5f, halo);
            prev_y = y2;
        }
    }
}

static void format_sec(uint64_t sec, char *dst, size_t sz) {
    snprintf(dst, sz, "%02llu:%02llu", (unsigned long long)(sec / 60), (unsigned long long)(sec % 60));
}

void music_player_run(
    const JellyXMBAssets *assets,
    const char          *title,
    const char          *subtitle,
    const char          *stream_url,
    vita2d_texture      *cover_art
) {
    MusicCtx *ctx = (MusicCtx *)calloc(1, sizeof(MusicCtx));
    if (!ctx) return;

    init_dft_luts(ctx);
    ctx->mutex          = sceKernelCreateMutex("JellyXMBMusicMutex", 0, 0, NULL);
    ctx->running        = true;
    ctx->paused         = false;
    ctx->wav_header_rem = 44;
    ctx->demo_mode      = (stream_url == NULL || stream_url[0] == '\0');
    if (!ctx->demo_mode) snprintf(ctx->url, sizeof(ctx->url), "%s", stream_url);

    SpaceStar stars[STAR_COUNT];
    uint32_t rng = 0x505333u;
    for (int i = 0; i < STAR_COUNT; i++) {
        rng = rng * 1664525u + 1013904223u; stars[i].x = (float)((rng >> 8) % SCREEN_W);
        rng = rng * 1664525u + 1013904223u; stars[i].y = (float)((rng >> 8) % SCREEN_H);
        rng = rng * 1664525u + 1013904223u; stars[i].brightness = 0.35f + (float)((rng >> 8) & 255) * (1.0f / 380.0f);
        rng = rng * 1664525u + 1013904223u; stars[i].phase = (float)((rng >> 8) & 255) * 0.05f;
        rng = rng * 1664525u + 1013904223u; stars[i].size = 0.22f + (float)((rng >> 8) & 255) * (1.0f / 420.0f);
    }

    EarthTexel  *earth_map = bake_hd_earth_map();
    SphereLutPx *earth_lut = bake_sphere_lut();
    vita2d_texture *earth_tex   = vita2d_create_empty_texture_format(EARTH_SPHERE_SZ, EARTH_SPHERE_SZ, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
    vita2d_texture *space_sky   = vita2d_create_empty_texture_format(4, SKY_TEX_H, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);
    vita2d_texture *canyon_sky  = vita2d_create_empty_texture_format(4, SKY_TEX_H, SCE_GXM_TEXTURE_FORMAT_A8B8G8R8);

    if (space_sky) {
        vita2d_texture_set_filters(space_sky, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
        fill_space_sky_tex(space_sky);
    }
    if (canyon_sky) {
        vita2d_texture_set_filters(canyon_sky, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
    }
    if (earth_tex && earth_map && earth_lut) {
        vita2d_texture_set_filters(earth_tex, SCE_GXM_TEXTURE_FILTER_LINEAR, SCE_GXM_TEXTURE_FILTER_LINEAR);
        render_hd_earth_sphere_fast(earth_tex, earth_map, earth_lut, 0.0f, 0.0f);
    }

    MusicCtx *ctx_ptr = ctx;
    SceUID net_th = -1;
    if (!ctx->demo_mode) {
        net_th = sceKernelCreateThread("JellyXMBMusicNet", net_stream_thread, 0x10000100, 0x18000, 0, 0, NULL);
        if (net_th >= 0) sceKernelStartThread(net_th, sizeof(ctx_ptr), &ctx_ptr);
    }
    SceUID play_th = sceKernelCreateThread("JellyXMBMusicOut", playback_thread, 0x10000100, 0x8000, 0, 0, NULL);
    if (play_th >= 0) sceKernelStartThread(play_th, sizeof(ctx_ptr), &ctx_ptr);

    Ps3VisualizerMode vis = PS3_VIS_GAIA;
    int hud_timer = 300;
    float t = 0.0f;
    float earth_spin = 0.0f;
    int frame_cnt = 0;

    SceCtrlData pad, old_pad;
    sceCtrlPeekBufferPositive(0, &old_pad, 1);

    while (ctx->running) {
        if ((frame_cnt & 63) == 0) sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
        sceCtrlPeekBufferPositive(0, &pad, 1);
        uint32_t pressed = pad.buttons & ~old_pad.buttons;
        old_pad = pad;

        if (pressed & SCE_CTRL_CIRCLE) {
            audio_play(XMB_SND_CANCEL);
            break;
        }
        if (pressed & (SCE_CTRL_CROSS | SCE_CTRL_START)) {
            ctx->paused = !ctx->paused;
            audio_play(XMB_SND_DECIDE);
            hud_timer = 300;
        }
        if (pressed & (SCE_CTRL_SQUARE | SCE_CTRL_RIGHT)) {
            vis = (Ps3VisualizerMode)(((int)vis + 1) % PS3_VIS_COUNT);
            audio_play(XMB_SND_OPTION);
            hud_timer = 300;
        }
        if (pressed & SCE_CTRL_LEFT) {
            vis = (Ps3VisualizerMode)(((int)vis + PS3_VIS_COUNT - 1) % PS3_VIS_COUNT);
            audio_play(XMB_SND_OPTION);
            hud_timer = 300;
        }
        if (pressed & SCE_CTRL_TRIANGLE) {
            hud_timer = (hud_timer > 0) ? 0 : 300;
            audio_play(XMB_SND_CURSOR);
        }

        t += 0.016f;
        frame_cnt++;

        if (vis == PS3_VIS_GAIA && earth_tex && earth_map && earth_lut && (frame_cnt & 1) == 0) {
            earth_spin += 0.012f + ctx->bass * 0.008f;
            render_hd_earth_sphere_fast(earth_tex, earth_map, earth_lut, earth_spin, ctx->bass);
        }

        vita2d_start_drawing();
        vita2d_clear_screen();

        if (vis == PS3_VIS_GAIA)        draw_vis_gaia(assets, ctx, space_sky, earth_tex, stars, t);
        else if (vis == PS3_VIS_CANYON) draw_vis_canyon(assets, ctx, canyon_sky, t);
        else                            draw_vis_classic(assets, ctx, t);

        if (hud_timer > 0) {
            hud_timer--;
            vita2d_draw_rectangle(0, 0, SCREEN_W, 56, RGBA8(0, 0, 0, 145));
            vita2d_draw_rectangle(0, SCREEN_H - 112, SCREEN_W, 112, RGBA8(0, 0, 0, 175));

            bg_draw_brand_logo(assets, 24.0f, 12.0f, 26.0f, 20, 0.90f);

            const char *vis_lbl = i18n_str(vis == PS3_VIS_GAIA ? STR_VIS_GAIA : (vis == PS3_VIS_CANYON ? STR_VIS_CANYON : STR_VIS_CLASSIC));
            if (assets->font_light) {
                int vw = vita2d_font_text_width(assets->font_light, 17, vis_lbl);
                vita2d_font_draw_text(assets->font_light, SCREEN_W - 26 - vw, 34, RGBA8(190, 225, 255, 235), 17, vis_lbl);
            }

            vita2d_texture *art = cover_art ? cover_art : assets->icons[ICON_CAT_MUSIC];
            if (art) {
                float aw = (float)vita2d_texture_get_width(art);
                float ah = (float)vita2d_texture_get_height(art);
                float sc = fminf(78.0f / aw, 78.0f / ah);
                vita2d_draw_texture_scale(art, 28.0f, SCREEN_H - 96.0f, sc, sc);
            }

            vita2d_texture *ico = ctx->paused ? assets->icons[ICON_PLAYER_PAUSE] : assets->icons[ICON_PLAYER_PLAY];
            if (ico) vita2d_draw_texture_scale(ico, 120.0f, SCREEN_H - 88.0f, 0.85f, 0.85f);

            if (assets->font_bold) {
                vita2d_font_draw_text(assets->font_bold, 172, SCREEN_H - 68, RGBA8(255, 255, 255, 250), 21, title);
            }
            if (assets->font_light && subtitle && subtitle[0]) {
                vita2d_font_draw_text(assets->font_light, 172, SCREEN_H - 44, RGBA8(185, 215, 245, 220), 16, subtitle);
            }

            char t_str[24];
            format_sec(ctx->played_frames / MUSIC_SR, t_str, sizeof(t_str));
            if (assets->font_regular) {
                int tw = vita2d_font_text_width(assets->font_regular, 19, t_str);
                vita2d_font_draw_text(assets->font_regular, SCREEN_W - 28 - tw, SCREEN_H - 66, RGBA8(245, 248, 255, 240), 19, t_str);
                vita2d_font_draw_text(assets->font_regular, 172, SCREEN_H - 16, RGBA8(175, 195, 220, 210), 14, i18n_str(STR_MUSIC_CONTROLS));
            }
        }

        vita2d_end_drawing();
        vita2d_swap_buffers();
    }

    ctx->running = false;
    if (play_th >= 0) sceKernelWaitThreadEnd(play_th, NULL, NULL);
    if (net_th  >= 0) sceKernelWaitThreadEnd(net_th,  NULL, NULL);
    if (ctx->mutex >= 0) sceKernelDeleteMutex(ctx->mutex);

    vita2d_wait_rendering_done();
    if (earth_tex)  vita2d_free_texture(earth_tex);
    if (space_sky)  vita2d_free_texture(space_sky);
    if (canyon_sky) vita2d_free_texture(canyon_sky);
    free(earth_lut);
    free(earth_map);
    free(ctx);
}
