#include "fmp4_remux.h"

#include <stdlib.h>
#include <string.h>

#define MAX_REMUX_TRACKS 4
#define FCC(a, b, c, d) (((uint32_t)(a) << 24) | ((uint32_t)(b) << 16) | ((uint32_t)(c) << 8) | (uint32_t)(d))

typedef struct {
    uint32_t dur;
    uint32_t size;
    int32_t  cts;
    uint8_t  sync;
    size_t   src_off;
} RmSample;

typedef struct {
    uint32_t  track_id;
    uint32_t  timescale;
    bool      is_video;
    uint32_t  def_dur;
    uint32_t  def_size;
    uint32_t  def_flags;
    const uint8_t *tkhd;
    size_t    tkhd_sz;
    const uint8_t *mdhd;
    size_t    mdhd_sz;
    const uint8_t *hdlr;
    size_t    hdlr_sz;
    const uint8_t *xmhd;
    size_t    xmhd_sz;
    const uint8_t *dinf;
    size_t    dinf_sz;
    const uint8_t *stsd;
    size_t    stsd_sz;

    RmSample *samples;
    size_t    sample_cnt;
    size_t    sample_cap;
    uint64_t  total_dur;
    uint64_t  total_bytes;
    size_t    stco_pos;
} RmTrack;

typedef struct {
    uint8_t *buf;
    size_t   len;
    size_t   cap;
} Bb;

static uint32_t rd32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint64_t rd64(const uint8_t *p) {
    return ((uint64_t)rd32(p) << 32) | (uint64_t)rd32(p + 4);
}

static uint32_t rd24(const uint8_t *p) {
    return ((uint32_t)p[0] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[2];
}

static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static bool bb_reserve(Bb *b, size_t add) {
    if (b->len + add <= b->cap) return true;
    size_t ncap = b->cap ? b->cap * 2 : 4096;
    while (ncap < b->len + add) ncap *= 2;
    uint8_t *tmp = (uint8_t *)realloc(b->buf, ncap);
    if (!tmp) return false;
    b->buf = tmp;
    b->cap = ncap;
    return true;
}

static bool bb_put(Bb *b, const void *data, size_t n) {
    if (!bb_reserve(b, n)) return false;
    if (n > 0) memcpy(b->buf + b->len, data, n);
    b->len += n;
    return true;
}

static bool bb_u32(Bb *b, uint32_t v) {
    uint8_t t[4];
    wr32(t, v);
    return bb_put(b, t, 4);
}

static size_t bb_box_begin(Bb *b, uint32_t tag) {
    size_t pos = b->len;
    bb_u32(b, 0);
    bb_u32(b, tag);
    return pos;
}

static void bb_box_end(Bb *b, size_t pos) {
    if (pos + 4 <= b->len) wr32(b->buf + pos, (uint32_t)(b->len - pos));
}

static bool find_box(const uint8_t *buf, size_t len, uint32_t tag, const uint8_t **out_ptr, size_t *out_sz) {
    size_t pos = 0;
    while (pos + 8 <= len) {
        uint32_t sz = rd32(buf + pos);
        if (sz < 8 || pos + sz > len) break;
        if (rd32(buf + pos + 4) == tag) {
            *out_ptr = buf + pos;
            *out_sz  = sz;
            return true;
        }
        pos += sz;
    }
    return false;
}

static bool track_push_sample(RmTrack *tr, const RmSample *s) {
    if (tr->sample_cnt >= tr->sample_cap) {
        size_t ncap = tr->sample_cap ? tr->sample_cap * 2 : 128;
        RmSample *tmp = (RmSample *)realloc(tr->samples, ncap * sizeof(RmSample));
        if (!tmp) return false;
        tr->samples = tmp;
        tr->sample_cap = ncap;
    }
    tr->samples[tr->sample_cnt++] = *s;
    tr->total_dur   += s->dur;
    tr->total_bytes += s->size;
    return true;
}

static RmTrack *find_track(RmTrack *tracks, int tcnt, uint32_t tid) {
    for (int i = 0; i < tcnt; i++) {
        if (tracks[i].track_id == tid) return &tracks[i];
    }
    return NULL;
}

static bool parse_init_moov(const uint8_t *init, size_t init_sz,
                            const uint8_t **out_mvhd, size_t *out_mvhd_sz, uint32_t *out_mvhd_ts,
                            RmTrack *tracks, int *out_tcnt) {
    const uint8_t *moov = NULL;
    size_t moov_sz = 0;
    if (!find_box(init, init_sz, FCC('m','o','o','v'), &moov, &moov_sz)) return false;

    *out_mvhd = NULL;
    *out_mvhd_sz = 0;
    *out_mvhd_ts = 1000;
    int tcnt = 0;

    size_t pos = 8;
    while (pos + 8 <= moov_sz) {
        uint32_t sz = rd32(moov + pos);
        if (sz < 8 || pos + sz > moov_sz) break;
        const uint8_t *bx = moov + pos;
        uint32_t typ = rd32(bx + 4);
        if (typ == FCC('m','v','h','d') && sz >= 32) {
            *out_mvhd = bx;
            *out_mvhd_sz = sz;
            uint8_t ver = bx[8];
            *out_mvhd_ts = (ver == 1 && sz >= 36) ? rd32(bx + 28) : rd32(bx + 20);
            if (*out_mvhd_ts == 0) *out_mvhd_ts = 1000;
        } else if (typ == FCC('t','r','a','k') && tcnt < MAX_REMUX_TRACKS) {
            RmTrack *tr = &tracks[tcnt];
            memset(tr, 0, sizeof(*tr));
            if (find_box(bx + 8, sz - 8, FCC('t','k','h','d'), &tr->tkhd, &tr->tkhd_sz) && tr->tkhd_sz >= 32) {
                uint8_t ver = tr->tkhd[8];
                tr->track_id = (ver == 1 && tr->tkhd_sz >= 36) ? rd32(tr->tkhd + 28) : rd32(tr->tkhd + 20);
            }
            const uint8_t *mdia = NULL;
            size_t mdia_sz = 0;
            if (find_box(bx + 8, sz - 8, FCC('m','d','i','a'), &mdia, &mdia_sz)) {
                if (find_box(mdia + 8, mdia_sz - 8, FCC('m','d','h','d'), &tr->mdhd, &tr->mdhd_sz) && tr->mdhd_sz >= 32) {
                    uint8_t ver = tr->mdhd[8];
                    tr->timescale = (ver == 1 && tr->mdhd_sz >= 36) ? rd32(tr->mdhd + 28) : rd32(tr->mdhd + 20);
                }
                if (find_box(mdia + 8, mdia_sz - 8, FCC('h','d','l','r'), &tr->hdlr, &tr->hdlr_sz) && tr->hdlr_sz >= 24) {
                    tr->is_video = (rd32(tr->hdlr + 16) == FCC('v','i','d','e'));
                }
                const uint8_t *minf = NULL;
                size_t minf_sz = 0;
                if (find_box(mdia + 8, mdia_sz - 8, FCC('m','i','n','f'), &minf, &minf_sz)) {
                    if (!find_box(minf + 8, minf_sz - 8, FCC('v','m','h','d'), &tr->xmhd, &tr->xmhd_sz)) {
                        find_box(minf + 8, minf_sz - 8, FCC('s','m','h','d'), &tr->xmhd, &tr->xmhd_sz);
                    }
                    find_box(minf + 8, minf_sz - 8, FCC('d','i','n','f'), &tr->dinf, &tr->dinf_sz);
                    const uint8_t *stbl = NULL;
                    size_t stbl_sz = 0;
                    if (find_box(minf + 8, minf_sz - 8, FCC('s','t','b','l'), &stbl, &stbl_sz)) {
                        find_box(stbl + 8, stbl_sz - 8, FCC('s','t','s','d'), &tr->stsd, &tr->stsd_sz);
                    }
                }
            }
            if (tr->track_id != 0 && tr->tkhd && tr->mdhd && tr->hdlr && tr->xmhd && tr->dinf && tr->stsd) {
                if (tr->timescale == 0) tr->timescale = 90000;
                tcnt++;
            }
        } else if (typ == FCC('m','v','e','x')) {
            size_t mp = 8;
            while (mp + 8 <= sz) {
                uint32_t msz = rd32(bx + mp);
                if (msz < 8 || mp + msz > sz) break;
                if (rd32(bx + mp + 4) == FCC('t','r','e','x') && msz >= 32) {
                    uint32_t tid = rd32(bx + mp + 12);
                    RmTrack *tr = find_track(tracks, tcnt, tid);
                    if (tr) {
                        tr->def_dur   = rd32(bx + mp + 20);
                        tr->def_size  = rd32(bx + mp + 24);
                        tr->def_flags = rd32(bx + mp + 28);
                    }
                }
                mp += msz;
            }
        }
        pos += sz;
    }

    *out_tcnt = tcnt;
    return (*out_mvhd != NULL && tcnt > 0);
}

static bool parse_moof_samples(const uint8_t *seg, size_t seg_sz, RmTrack *tracks, int tcnt) {
    size_t pos = 0;
    while (pos + 8 <= seg_sz) {
        uint32_t sz = rd32(seg + pos);
        if (sz < 8 || pos + sz > seg_sz) break;
        if (rd32(seg + pos + 4) == FCC('m','o','o','f')) {
            size_t moof_off = pos;
            const uint8_t *moof = seg + pos;
            size_t tp = 8;
            while (tp + 8 <= sz) {
                uint32_t tsz = rd32(moof + tp);
                if (tsz < 8 || tp + tsz > sz) break;
                if (rd32(moof + tp + 4) == FCC('t','r','a','f')) {
                    const uint8_t *traf = moof + tp;
                    RmTrack *tr = NULL;
                    uint64_t base_off = (uint64_t)moof_off;
                    uint32_t d_dur = 0, d_sz = 0, d_flg = 0;
                    bool has_base_off = false;

                    size_t cp = 8;
                    while (cp + 8 <= tsz) {
                        uint32_t csz = rd32(traf + cp);
                        if (csz < 8 || cp + csz > tsz) break;
                        const uint8_t *cb = traf + cp;
                        uint32_t ctyp = rd32(cb + 4);
                        if (ctyp == FCC('t','f','h','d') && csz >= 16) {
                            uint32_t flg = rd24(cb + 9);
                            uint32_t tid = rd32(cb + 12);
                            tr = find_track(tracks, tcnt, tid);
                            if (tr) {
                                d_dur = tr->def_dur;
                                d_sz  = tr->def_size;
                                d_flg = tr->def_flags;
                            }
                            size_t o = 16;
                            if ((flg & 0x000001u) && o + 8 <= csz) { base_off = rd64(cb + o); has_base_off = true; o += 8; }
                            if ((flg & 0x000002u) && o + 4 <= csz) { o += 4; }
                            if ((flg & 0x000008u) && o + 4 <= csz) { d_dur = rd32(cb + o); o += 4; }
                            if ((flg & 0x000010u) && o + 4 <= csz) { d_sz  = rd32(cb + o); o += 4; }
                            if ((flg & 0x000020u) && o + 4 <= csz) { d_flg = rd32(cb + o); o += 4; }
                            if ((flg & 0x020000u) && !has_base_off) base_off = (uint64_t)moof_off;
                        } else if (ctyp == FCC('t','r','u','n') && csz >= 16 && tr) {
                            uint32_t flg = rd24(cb + 9);
                            uint32_t cnt = rd32(cb + 12);
                            size_t o = 16;
                            int32_t data_off = 0;
                            uint32_t first_flg = d_flg;
                            bool has_first_flg = false;
                            if ((flg & 0x000001u) && o + 4 <= csz) { data_off = (int32_t)rd32(cb + o); o += 4; }
                            if ((flg & 0x000004u) && o + 4 <= csz) { first_flg = rd32(cb + o); has_first_flg = true; o += 4; }

                            int64_t cur_off = (int64_t)base_off + (int64_t)data_off;
                            for (uint32_t i = 0; i < cnt; i++) {
                                uint32_t sdur = d_dur;
                                uint32_t ssz  = d_sz;
                                uint32_t sflg = (i == 0 && has_first_flg) ? first_flg : d_flg;
                                int32_t  scts = 0;
                                if ((flg & 0x000100u) && o + 4 <= csz) { sdur = rd32(cb + o); o += 4; }
                                if ((flg & 0x000200u) && o + 4 <= csz) { ssz  = rd32(cb + o); o += 4; }
                                if ((flg & 0x000400u) && o + 4 <= csz) { sflg = rd32(cb + o); o += 4; }
                                if ((flg & 0x000800u) && o + 4 <= csz) { scts = (int32_t)rd32(cb + o); o += 4; }
                                if (cur_off >= 0 && (uint64_t)cur_off + (uint64_t)ssz <= (uint64_t)seg_sz && ssz > 0) {
                                    RmSample sm;
                                    sm.dur     = sdur;
                                    sm.size    = ssz;
                                    sm.cts     = scts;
                                    sm.sync    = tr->is_video ? (((sflg & 0x00010000u) == 0) ? 1 : 0) : 1;
                                    sm.src_off = (size_t)cur_off;
                                    if (!track_push_sample(tr, &sm)) return false;
                                }
                                cur_off += (int64_t)ssz;
                            }
                        }
                        cp += csz;
                    }
                }
                tp += tsz;
            }
        }
        pos += sz;
    }
    return true;
}

static bool write_patched_duration(Bb *b, const uint8_t *box, size_t sz, uint64_t dur, bool is_tkhd) {
    size_t start = b->len;
    if (!bb_put(b, box, sz)) return false;
    uint8_t *p = b->buf + start;
    uint8_t ver = p[8];
    if (is_tkhd) {
        if (ver == 1 && sz >= 44) {
            wr32(p + 36, (uint32_t)(dur >> 32));
            wr32(p + 40, (uint32_t)dur);
        } else if (ver == 0 && sz >= 32) {
            wr32(p + 28, (uint32_t)dur);
        }
    } else {
        if (ver == 1 && sz >= 40) {
            wr32(p + 32, (uint32_t)(dur >> 32));
            wr32(p + 36, (uint32_t)dur);
        } else if (ver == 0 && sz >= 28) {
            wr32(p + 24, (uint32_t)dur);
        }
    }
    return true;
}

bool fmp4_remux_to_mp4(const uint8_t *init_data, size_t init_size,
                       const uint8_t *seg_data, size_t seg_size,
                       uint8_t **out_data, size_t *out_size) {
    *out_data = NULL;
    *out_size = 0;
    if (!init_data || init_size < 32 || !seg_data || seg_size < 32) return false;

    const uint8_t *mvhd = NULL;
    size_t mvhd_sz = 0;
    uint32_t mvhd_ts = 1000;
    RmTrack tracks[MAX_REMUX_TRACKS];
    memset(tracks, 0, sizeof(tracks));
    int tcnt = 0;

    if (!parse_init_moov(init_data, init_size, &mvhd, &mvhd_sz, &mvhd_ts, tracks, &tcnt)) {
        return false;
    }

    bool ok = parse_moof_samples(seg_data, seg_size, tracks, tcnt);
    size_t valid_tracks = 0;
    uint64_t max_mvhd_dur = 0;
    uint64_t total_mdat_bytes = 0;
    for (int i = 0; i < tcnt; i++) {
        if (tracks[i].sample_cnt > 0) {
            valid_tracks++;
            uint64_t d_ms = (uint64_t)((double)tracks[i].total_dur * (double)mvhd_ts / (double)tracks[i].timescale + 0.5);
            if (d_ms > max_mvhd_dur) max_mvhd_dur = d_ms;
            total_mdat_bytes += tracks[i].total_bytes;
        }
    }
    if (!ok || valid_tracks == 0 || total_mdat_bytes == 0) {
        for (int i = 0; i < tcnt; i++) free(tracks[i].samples);
        return false;
    }

    Bb b;
    memset(&b, 0, sizeof(b));
    bb_reserve(&b, (size_t)total_mdat_bytes + 16384);

    size_t ftyp_p = bb_box_begin(&b, FCC('f','t','y','p'));
    bb_u32(&b, FCC('i','s','o','m'));
    bb_u32(&b, 0x00000200u);
    bb_u32(&b, FCC('i','s','o','m'));
    bb_u32(&b, FCC('i','s','o','2'));
    bb_u32(&b, FCC('a','v','c','1'));
    bb_u32(&b, FCC('m','p','4','1'));
    bb_box_end(&b, ftyp_p);

    size_t moov_p = bb_box_begin(&b, FCC('m','o','o','v'));
    write_patched_duration(&b, mvhd, mvhd_sz, max_mvhd_dur, false);

    for (int i = 0; i < tcnt; i++) {
        RmTrack *tr = &tracks[i];
        if (tr->sample_cnt == 0) continue;

        uint64_t tk_dur = (uint64_t)((double)tr->total_dur * (double)mvhd_ts / (double)tr->timescale + 0.5);
        size_t trak_p = bb_box_begin(&b, FCC('t','r','a','k'));
        write_patched_duration(&b, tr->tkhd, tr->tkhd_sz, tk_dur, true);

        size_t mdia_p = bb_box_begin(&b, FCC('m','d','i','a'));
        write_patched_duration(&b, tr->mdhd, tr->mdhd_sz, tr->total_dur, false);
        bb_put(&b, tr->hdlr, tr->hdlr_sz);

        size_t minf_p = bb_box_begin(&b, FCC('m','i','n','f'));
        bb_put(&b, tr->xmhd, tr->xmhd_sz);
        bb_put(&b, tr->dinf, tr->dinf_sz);

        size_t stbl_p = bb_box_begin(&b, FCC('s','t','b','l'));
        bb_put(&b, tr->stsd, tr->stsd_sz);

        size_t stts_p = bb_box_begin(&b, FCC('s','t','t','s'));
        bb_u32(&b, 0);
        size_t stts_cnt_pos = b.len;
        bb_u32(&b, 0);
        uint32_t stts_runs = 0;
        for (size_t s = 0; s < tr->sample_cnt; ) {
            uint32_t dur = tr->samples[s].dur;
            uint32_t run = 1;
            while (s + run < tr->sample_cnt && tr->samples[s + run].dur == dur) run++;
            bb_u32(&b, run);
            bb_u32(&b, dur);
            stts_runs++;
            s += run;
        }
        wr32(b.buf + stts_cnt_pos, stts_runs);
        bb_box_end(&b, stts_p);

        bool any_cts = false;
        int32_t min_cts = 0;
        for (size_t s = 0; s < tr->sample_cnt; s++) {
            if (tr->samples[s].cts != 0) any_cts = true;
            if (s == 0 || tr->samples[s].cts < min_cts) min_cts = tr->samples[s].cts;
        }
        if (any_cts) {
            int32_t shift = (min_cts < 0) ? -min_cts : 0;
            size_t ctts_p = bb_box_begin(&b, FCC('c','t','t','s'));
            bb_u32(&b, 0);
            size_t ctts_cnt_pos = b.len;
            bb_u32(&b, 0);
            uint32_t ctts_runs = 0;
            for (size_t s = 0; s < tr->sample_cnt; ) {
                uint32_t cv = (uint32_t)(tr->samples[s].cts + shift);
                uint32_t run = 1;
                while (s + run < tr->sample_cnt && (uint32_t)(tr->samples[s + run].cts + shift) == cv) run++;
                bb_u32(&b, run);
                bb_u32(&b, cv);
                ctts_runs++;
                s += run;
            }
            wr32(b.buf + ctts_cnt_pos, ctts_runs);
            bb_box_end(&b, ctts_p);
        }

        if (tr->is_video) {
            size_t stss_p = bb_box_begin(&b, FCC('s','t','s','s'));
            bb_u32(&b, 0);
            size_t stss_cnt_pos = b.len;
            bb_u32(&b, 0);
            uint32_t syncs = 0;
            for (size_t s = 0; s < tr->sample_cnt; s++) {
                if (tr->samples[s].sync) {
                    bb_u32(&b, (uint32_t)(s + 1));
                    syncs++;
                }
            }
            if (syncs == 0) {
                bb_u32(&b, 1);
                syncs = 1;
            }
            wr32(b.buf + stss_cnt_pos, syncs);
            bb_box_end(&b, stss_p);
        }

        size_t stsc_p = bb_box_begin(&b, FCC('s','t','s','c'));
        bb_u32(&b, 0);
        bb_u32(&b, 1);
        bb_u32(&b, 1);
        bb_u32(&b, (uint32_t)tr->sample_cnt);
        bb_u32(&b, 1);
        bb_box_end(&b, stsc_p);

        size_t stsz_p = bb_box_begin(&b, FCC('s','t','s','z'));
        bb_u32(&b, 0);
        bb_u32(&b, 0);
        bb_u32(&b, (uint32_t)tr->sample_cnt);
        for (size_t s = 0; s < tr->sample_cnt; s++) {
            bb_u32(&b, tr->samples[s].size);
        }
        bb_box_end(&b, stsz_p);

        size_t stco_p = bb_box_begin(&b, FCC('s','t','c','o'));
        bb_u32(&b, 0);
        bb_u32(&b, 1);
        tr->stco_pos = b.len;
        bb_u32(&b, 0);
        bb_box_end(&b, stco_p);

        bb_box_end(&b, stbl_p);
        bb_box_end(&b, minf_p);
        bb_box_end(&b, mdia_p);
        bb_box_end(&b, trak_p);
    }
    bb_box_end(&b, moov_p);

    size_t mdat_p = bb_box_begin(&b, FCC('m','d','a','t'));
    for (int i = 0; i < tcnt; i++) {
        RmTrack *tr = &tracks[i];
        if (tr->sample_cnt == 0) continue;
        wr32(b.buf + tr->stco_pos, (uint32_t)b.len);
        for (size_t s = 0; s < tr->sample_cnt; s++) {
            if (!bb_put(&b, seg_data + tr->samples[s].src_off, tr->samples[s].size)) {
                free(b.buf);
                for (int k = 0; k < tcnt; k++) free(tracks[k].samples);
                return false;
            }
        }
    }
    bb_box_end(&b, mdat_p);

    for (int i = 0; i < tcnt; i++) free(tracks[i].samples);
    *out_data = b.buf;
    *out_size = b.len;
    return true;
}
