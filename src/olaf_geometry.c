// SPDX-License-Identifier: AGPL-3.0-or-later

/**
 * @file olaf_geometry.c
 *
 * @brief Combines log-frequency peaks into fingerprints and aligns matches.
 */

#include "olaf_geometry.h"
#include "olaf_fp_extractor.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

enum {
    MAX_BIN = 511, MAX_SPAN = 1023, DEFAULT_FANOUT = 5, MAX_FANOUT = 10, WINDOW = 64,
    MAX_PEAKS = 512, MAX_BUCKET = 1024, MAX_HITS = 65536,
    HISTORY = 3750, /* 30 seconds with the default 8 ms hop */
    MAX_TRIALS = 96, SPARSE_LIMIT = 8
};

static bool valid_bin(int f) { return f >= 0 && f <= MAX_BIN; }

bool olaf_triplet_encode(const struct Olaf_Triplet *t, uint64_t *key) {
    if (!t || !key || !valid_bin(t->a) || !valid_bin(t->b) || !valid_bin(t->c) ||
        t->middle <= 0 || t->middle >= t->span || t->span > MAX_SPAN) return false;
    int d = t->c - t->a, e = 2*t->b - t->a - t->c;
    int r = (64*t->middle + t->span/2) / t->span;
    *key = ((uint64_t)(d+512) << 37) | ((uint64_t)(e+1024) << 26) |
           ((uint64_t)r << 19) | ((uint64_t)t->a << 10) | (uint64_t)t->span;
    return true;
}

bool olaf_triplet_decode(uint64_t key, struct Olaf_Triplet *t) {
    if (!t || (key >> 47)) return false;
    int d = (int)(key >> 37) - 512, e = (int)((key >> 26) & 2047) - 1024;
    int r = (int)((key >> 19) & 127), span = (int)(key & MAX_SPAN);
    int a = (int)((key >> 10) & MAX_BIN);
    if ((d+e)%2 || r > 64 || span < 2) return false;
    int middle = (r*span + 32)/64;
    /* Long spans can legitimately round the ratio to either endpoint. */
    if (middle < 1) middle = 1;
    if (middle >= span) middle = span-1;
    struct Olaf_Triplet decoded = {a, a+(d+e)/2, a+d, middle, span};
    uint64_t check;
    if (!olaf_triplet_encode(&decoded, &check) || check != key) return false;
    *t = decoded;
    return true;
}

/** A pending log-frequency peak: hop, band and power. */
struct Olaf_Geometry_Peak { uint32_t time; int bin; float power; };
/** Per-stream state that combines pending peaks into pair or triplet keys. */
/** @cond INTERNAL */
struct Olaf_Geometry {
    int strategy, bands, n, fanout;
    bool closed;
    Olaf_Geometry_Emit emit;
#ifdef OLAF_INSPECTOR
    Olaf_Geometry_Points observe;
#endif
    void *ctx;
    struct Olaf_Geometry_Peak peaks[MAX_PEAKS];
};
/** @endcond */

static bool valid_strategy(int strategy, int bands) {
    return strategy >= OLAF_GEOMETRY_PAIR && strategy <= OLAF_GEOMETRY_INVARIANT &&
           bands >= 1 && bands <= MAX_BIN;
}

Olaf_Geometry *olaf_geometry_new(int strategy, int bands, Olaf_Geometry_Emit emit, void *ctx) {
    if (!emit || !valid_strategy(strategy,bands)) return NULL;
    Olaf_Geometry *g = calloc(1,sizeof(*g));
    if (g) {
        g->fanout = DEFAULT_FANOUT;
        g->strategy = strategy;
        g->bands = bands;
        g->emit = emit;
        g->ctx = ctx;
    }
    return g;
}

Olaf_Geometry *olaf_geometry_invariant_new(int bands, int fanout, Olaf_Geometry_Emit emit, void *ctx) {
    if (fanout < 1 || fanout > MAX_FANOUT) return NULL;
    Olaf_Geometry *g = olaf_geometry_new(OLAF_GEOMETRY_INVARIANT, bands, emit, ctx);
    if (g) g->fanout = fanout;
    return g;
}

Olaf_Geometry *olaf_geometry_query_new(int bands, int fanout, Olaf_Geometry_Emit emit, void *ctx) {
    return olaf_geometry_invariant_new(bands,fanout,emit,ctx);
}

/** A candidate fingerprint key and its rank among an anchor's combinations.
 * Rank by relative power, favoring stable temporal baselines. Equal ranks
 * retain the deterministic input order. Each key gets a single vote. */
struct Olaf_Geometry_Candidate {
    double rank;
    uint64_t key;
#ifdef OLAF_INSPECTOR
    int middle, end;
#endif
};

#ifdef OLAF_INSPECTOR
#define CHOICE_MEMBERS(middle, end) , middle, end

void olaf_geometry_observe(Olaf_Geometry *g, Olaf_Geometry_Points callback) {
    g->observe = callback;
}
#else
/** Omit inspector coordinates in production builds. */
#define CHOICE_MEMBERS(middle, end)
#endif

static void offer(struct Olaf_Geometry_Candidate *top, int limit, struct Olaf_Geometry_Candidate candidate) {
    for (int i = 0; i < limit; ++i) {
        if (top[i].key != candidate.key) continue;
        if (top[i].rank >= candidate.rank) return;
        memmove(top+i,top+i+1,(limit-i-1)*sizeof(*top));
        top[limit-1] = (struct Olaf_Geometry_Candidate){0};
        break;
    }
    for (int i = 0; i < limit; ++i) {
        if (top[i].rank < candidate.rank) {
            memmove(top+i+1, top+i, (limit-i-1)*sizeof(*top));
            top[i] = candidate;
            return;
        }
    }
}

static bool consume_anchor(Olaf_Geometry *g) {
    const struct Olaf_Geometry_Peak a = g->peaks[0];
    struct Olaf_Geometry_Candidate top[MAX_FANOUT] = {0};
    const bool invariant = g->strategy == OLAF_GEOMETRY_INVARIANT;
    const int gap = invariant ? 4 : 2;
    for (int i = 1; i < g->n; ++i) {
        struct Olaf_Geometry_Peak b = g->peaks[i];
        int ab = (int)(b.time-a.time), df = b.bin-a.bin;
        if (ab < gap || !df || abs(df) > g->bands) continue;
        if (g->strategy == OLAF_GEOMETRY_PAIR) {
            if (ab > 33) break;
            uint64_t key = ((uint64_t)a.bin << 20) | ((uint64_t)(df+512) << 10) | (uint64_t)ab;
            offer(top,g->fanout,(struct Olaf_Geometry_Candidate){b.power,key CHOICE_MEMBERS(i,0)});
            continue;
        }
        for (int j = i+1; j < g->n; ++j) {
            struct Olaf_Geometry_Peak c = g->peaks[j];
            int ac = (int)(c.time-a.time), bc = ac-ab;
            if (bc < gap || b.bin == c.bin || abs(c.bin-b.bin) > g->bands) continue;
            uint64_t key;
            if (invariant) {
                if (abs(c.bin-a.bin) > g->bands) continue;
                struct Olaf_Triplet triple = {a.bin,b.bin,c.bin,ab,ac};
                if (!olaf_triplet_encode(&triple,&key)) return false;
            } else {
                if (ab > 33 || bc > 33 || ac > 63 || abs(df)>255 || abs(c.bin-b.bin)>255) continue;
                /* The legacy encoder only uses relative times. */
                Olaf_Fingerprint f = {.frequencyBin1=a.bin,.frequencyBin2=b.bin,
                    .frequencyBin3=c.bin,.timeIndex2=ab,.timeIndex3=ac};
                /* Bit 11 refines linear FFT gaps only. Preserve log-bin keys. */
                key = olaf_fp_extractor_hash(f) & ~(UINT64_C(1) << 11);
            }
            offer(top,g->fanout,(struct Olaf_Geometry_Candidate){(double)b.power*c.power*ac,key CHOICE_MEMBERS(i,j)});
        }
    }
    for (int i = 0; i < g->fanout && top[i].rank; ++i) {
        if (!g->emit(g->ctx,top[i].key,a.time)) return false;
#ifdef OLAF_INSPECTOR
        if (g->observe) {
            struct Olaf_Geometry_Peak b = g->peaks[top[i].middle], c = g->peaks[top[i].end];
            struct Olaf_Geometry_Point points[] = {{a.time,a.bin},{b.time,b.bin},{c.time,c.bin}};
            g->observe(g->ctx,top[i].key,points,top[i].end ? 3 : 2);
        }
#endif
    }
    --g->n;
    memmove(g->peaks,g->peaks+1,g->n*sizeof(*g->peaks));
    return true;
}

bool olaf_geometry_peak(void *ctx, int64_t frame, int bin, float power) {
    Olaf_Geometry *g = ctx;
    if (!g || g->closed || frame < 0 || frame > UINT32_MAX || !valid_bin(bin) ||
        !isfinite(power) || power <= 0 || (g->n && frame < g->peaks[g->n-1].time)) return false;
    while (g->n && frame-g->peaks[0].time > WINDOW) {
        if (!consume_anchor(g)) { g->closed = true; return false; }
    }
    for (int i=g->n-1; i>=0 && g->peaks[i].time == frame; --i) {
        if (g->peaks[i].bin == bin) return true;
    }
    if (g->n == MAX_PEAKS) return false;
    g->peaks[g->n++] = (struct Olaf_Geometry_Peak){(uint32_t)frame,bin,power};
    return true;
}

bool olaf_geometry_flush(Olaf_Geometry *g) {
    if (!g || g->closed) return false;
    g->closed = true;
    while (g->n) if (!consume_anchor(g)) return false;
    return true;
}

void olaf_geometry_destroy(Olaf_Geometry *g) { free(g); }

/** One query-reference correspondence in the bounded alignment history.
 * Keep the two non-anchor time differences so verification checks all three
 * points after fitting. */
struct Olaf_Alignment_Hit {
    uint32_t id,q,r;
    int16_t k[3], qm,rm,qs,rs;
#ifdef OLAF_INSPECTOR
    uint32_t query_fingerprint;
    uint64_t reference_key;
#endif
};
/** Bounded candidate history and lookup state for one query stream. */
/** @cond INTERNAL */
struct Olaf_Alignment {
    Olaf_DB *db;
    int strategy, bands, range;
#ifdef OLAF_INSPECTOR
    uint32_t query_fingerprint;
#endif
    size_t start, size, nanchors;
    uint64_t compact_after;
    enum Olaf_Lookup lookup;
    uint32_t anchors[HISTORY];
    struct Olaf_Alignment_Stats stats;
    struct Olaf_DB_Hit bucket[MAX_BUCKET];
    struct Olaf_Alignment_Hit history[MAX_HITS];
};
/** @endcond */

Olaf_Alignment *olaf_alignment_new(Olaf_DB *db,int strategy,int bands,int range) {
    if (!db || !valid_strategy(strategy,bands) || range < 0) return NULL;
    Olaf_Alignment *a = calloc(1,sizeof(*a));
    if (a) {
        a->db = db;
        a->strategy = strategy;
        a->bands = bands;
        a->range = range;
    }
    return a;
}

/* Under pressure retain votes from the entire window. A genuine alignment
 * repeats a recording and approximate offset across distinct anchor frames.
 * Two staggered 32-hop cells avoid hard boundaries. Hash collisions only
 * retain extra candidates, never count as verification evidence. */
static size_t vote_cell(const struct Olaf_Alignment_Hit *h, unsigned stagger) {
    uint32_t offset = h->r - h->q + stagger;
    return ((h->id * 2654435761u) ^ ((offset >> 5) * 2246822519u)) >> 14;
}

static void compact_history(Olaf_Alignment *a) {
    struct Olaf_Alignment_Cell { uint16_t last, count; };
    struct Olaf_Alignment_Cell *cells=calloc(1u<<18,sizeof(*cells));
    if (!cells) return; /* fall back to rolling eviction */
    for (size_t i=0;i<a->size;i++) {
        const struct Olaf_Alignment_Hit *h=&a->history[(a->start+i)%MAX_HITS];
        for (unsigned shift=0;shift<=16;shift+=16) {
            struct Olaf_Alignment_Cell *c=cells+vote_cell(h,shift);
            if (!c->count || c->last!=(uint16_t)h->q) {
                c->last=(uint16_t)h->q;
                c->count++;
            }
        }
    }
    size_t kept=0;
    for (size_t i=0;i<a->size;i++) {
        struct Olaf_Alignment_Hit h=a->history[(a->start+i)%MAX_HITS];
        if (cells[vote_cell(&h,0)].count>=6 || cells[vote_cell(&h,16)].count>=6)
            a->history[(a->start+kept++)%MAX_HITS]=h;
    }
    free(cells);
    a->stats.dropped_hits+=a->size-kept;
    a->size=kept;
}

bool olaf_alignment_set_lookup(Olaf_Alignment *a, enum Olaf_Lookup lookup) {
    if (!a || a->nanchors || a->strategy!=OLAF_GEOMETRY_INVARIANT ||
        (unsigned)lookup > OLAF_LOOKUP_BOUNDED) return false;
    a->lookup=lookup;
    return true;
}

bool olaf_alignment_use_anchor_window(Olaf_Alignment *a) {
    return olaf_alignment_set_lookup(a,OLAF_LOOKUP_ANCHOR_WINDOW);
}

bool olaf_alignment_use_exact_geometry(Olaf_Alignment *a) {
    return olaf_alignment_set_lookup(a,OLAF_LOOKUP_EXACT_GEOMETRY);
}

static int band_radius(const Olaf_Alignment *a) {
    return (int)(0.18*a->bands+1);
}

static bool scan(Olaf_Alignment *a, uint32_t frame, uint64_t lo, uint64_t hi,
                 const struct Olaf_Triplet *q) {
    size_t n = olaf_db_range(a->db,lo,hi,a->bucket,MAX_BUCKET);
    a->stats.scans++;
    if (n == SIZE_MAX) return false;
    if (n > MAX_BUCKET) {
        /* Do not favor the first songs returned by LMDB. */
        a->stats.suppressed_ranges++;
        return true;
    }
    a->stats.hits += n;
    for (size_t i=0; i<n; ++i) {
        struct Olaf_DB_Hit item = a->bucket[i];
        struct Olaf_Alignment_Hit h = {.id=(uint32_t)item.value, .q=frame, .r=(uint32_t)(item.value >> 32)};
#ifdef OLAF_INSPECTOR
        h.query_fingerprint = a->query_fingerprint;
        h.reference_key = item.key;
#endif
        if (q) {
            struct Olaf_Triplet ref;
            if (!olaf_triplet_decode(item.key,&ref)) return false;
            if (abs(q->a-ref.a) > band_radius(a) ||
                abs(q->span-ref.span) > 0.13*q->span+5) continue;
            h.k[0] = (int16_t)(q->a-ref.a);
            h.k[1] = (int16_t)(q->b-ref.b);
            h.k[2] = (int16_t)(q->c-ref.c);
            h.qm = (int16_t)q->middle;
            h.rm = (int16_t)ref.middle;
            h.qs = (int16_t)q->span;
            h.rs = (int16_t)ref.span;
        }
        if (q && a->size==MAX_HITS && frame>=a->compact_after) {
            compact_history(a);
            /* Bound work even if every hit has support. */
            a->compact_after=(uint64_t)frame+32;
        }
        if (a->size == MAX_HITS) {
            a->start = (a->start+1)%MAX_HITS;
            a->stats.dropped_hits++;
            a->size--;
        }
        a->history[(a->start+a->size++)%MAX_HITS] = h;
    }
    return true;
}

/* Split by ratio before applying the occurrence cap. A contiguous
 * range would include every anchor in each interior ratio. */
static bool scan_ratios(Olaf_Alignment *a,uint32_t frame,uint64_t prefix,int first,int last,
                        int low_band,int high_band,const struct Olaf_Triplet *q) {
    for (int ratio=first;ratio<=last;ratio++) {
        uint64_t cell=prefix | ((uint64_t)ratio<<19);
        uint64_t lo=cell | ((uint64_t)low_band<<10);
        uint64_t hi=cell | ((uint64_t)high_band<<10) | MAX_SPAN;
        if (!scan(a,frame,lo,hi,q)) return false;
    }
    return true;
}

bool olaf_alignment_add(void *ctx,uint64_t key,uint32_t frame) {
    Olaf_Alignment *a = ctx;
    if (!a || (a->nanchors && a->anchors[a->nanchors-1] > frame)) return false;
    if (!a->nanchors || frame != a->anchors[a->nanchors-1]) {
        size_t aged = 0;
        while (aged < a->nanchors && frame-a->anchors[aged] >= HISTORY) aged++;
        a->nanchors -= aged;
        if (aged) memmove(a->anchors,a->anchors+aged,a->nanchors*sizeof(*a->anchors));
        a->anchors[a->nanchors++] = frame;
        while (a->size && frame-a->history[a->start].q >= HISTORY) {
            a->start = (a->start+1)%MAX_HITS;
            a->size--;
        }
    }
    if (a->strategy != OLAF_GEOMETRY_INVARIANT) {
        uint64_t mask = a->strategy == OLAF_GEOMETRY_PAIR ? 1023 : 63;
        uint64_t dt = key & mask, radius = (uint64_t)a->range;
        return scan(a,frame,key-(dt < radius ? dt : radius),
                    key+(mask-dt < radius ? mask-dt : radius),NULL);
    }
    struct Olaf_Triplet q;
    if (!olaf_triplet_decode(key,&q)) return false;
    int d0 = (int)(key >> 37), e0 = (int)((key >> 26)&2047);
    int r = (int)((key >> 19)&127);
    /* Exact frequency differences still allow a common pitch shift.
     * Each ratio step moves the middle peak by 1/64 of the total span. */
    bool adaptive=a->lookup==OLAF_LOOKUP_ADAPTIVE || a->lookup==OLAF_LOOKUP_BOUNDED;
    bool selective=a->lookup==OLAF_LOOKUP_RATIO_WINDOW || adaptive;
    int dr=selective ? 1 : (a->lookup==OLAF_LOOKUP_EXACT_GEOMETRY ? 0 : 2);
    int first=r<dr ? 0 : r-dr, last=r+dr>64 ? 64 : r+dr;
    int radius=band_radius(a);
    int low_band=q.a<radius ? 0 : q.a-radius;
    int high_band=q.a+radius>MAX_BIN ? MAX_BIN : q.a+radius;
    if (selective || a->lookup==OLAF_LOOKUP_EXACT_GEOMETRY) {
        struct Olaf_Alignment_Stats before=a->stats;
        uint64_t prefix=(key>>26)<<26;
        if (a->lookup==OLAF_LOOKUP_BOUNDED) {
            /* Reserve all three initial probes. Prioritize the exact ratio,
             * and only subdivide a rejected range if every band fits. */
            int budget=21-(last-first+1);
            int bands=high_band-low_band+1;
            int tolerance=(13*q.span)/100+5;
            int lo=q.span>tolerance ? q.span-tolerance : 1;
            int hi=q.span+tolerance<MAX_SPAN ? q.span+tolerance : MAX_SPAN;
            const int order[]={r,r-1,r+1};
            for (int i=0;i<3;i++) {
                int ratio=order[i];
                if (ratio<first || ratio>last) continue;
                uint64_t rejected=a->stats.suppressed_ranges;
                if (!scan_ratios(a,frame,prefix,ratio,ratio,low_band,high_band,&q)) return false;
                if (a->stats.suppressed_ranges==rejected || budget<bands) continue;
                budget-=bands;
                for (int band=low_band;band<=high_band;band++) {
                    uint64_t cell=prefix | ((uint64_t)ratio<<19) | ((uint64_t)band<<10);
                    if (!scan(a,frame,cell | (uint64_t)lo,cell | (uint64_t)hi,&q)) return false;
                }
            }
        } else if (!scan_ratios(a,frame,prefix,first,last,low_band,high_band,&q)) return false;
        /* Extra probes are useful for sparse shapes. A suppressed range
         * already exceeded capacity and must never count as empty. */
        if (!adaptive || a->stats.hits-before.hits>=SPARSE_LIMIT ||
            a->stats.suppressed_ranges!=before.suppressed_ranges) return true;
    }
    for (int d=d0-1; d<=d0+1; ++d) {
        if (d<1 || d>1023) continue;
        for (int e=e0-2; e<=e0+2; ++e) {
            if (e<2 || e>2046 || (d+e)%2) continue;
            uint64_t prefix = ((uint64_t)d << 37) | ((uint64_t)e << 26);
            if (a->lookup!=OLAF_LOOKUP_BROAD) {
                if (adaptive && d==d0 && e==e0) continue;
                if (!scan_ratios(a,frame,prefix,first,last,low_band,high_band,&q)) return false;
            } else {
                uint64_t lo=prefix | ((uint64_t)first<<19);
                uint64_t hi=prefix | ((uint64_t)last<<19) | 0x7ffff;
                if (!scan(a,frame,lo,hi,&q)) return false;
            }
        }
    }
    return true;
}

#ifdef OLAF_INSPECTOR
bool olaf_alignment_add_traced(Olaf_Alignment *a, uint64_t key, uint32_t frame,
                               uint32_t query_fingerprint) {
    a->query_fingerprint = query_fingerprint;
    return olaf_alignment_add(a,key,frame);
}
#endif

static int order_hits(const void *lhs,const void *rhs) {
    const struct Olaf_Alignment_Hit *a=lhs,*b=rhs;
    if (a->id != b->id) return a->id < b->id ? -1 : 1;
    if (a->q != b->q) return a->q < b->q ? -1 : 1;
    if (a->r != b->r) return a->r < b->r ? -1 : 1;
    for (int i=0;i<3;i++) if (a->k[i]!=b->k[i]) return a->k[i]-b->k[i];
    if (a->qm != b->qm) return a->qm-b->qm;
    if (a->rm != b->rm) return a->rm-b->rm;
    if (a->qs != b->qs) return a->qs-b->qs;
#ifdef OLAF_INSPECTOR
    if (a->rs == b->rs) {
        if (a->query_fingerprint != b->query_fingerprint)
            return a->query_fingerprint < b->query_fingerprint ? -1 : 1;
        return (a->reference_key > b->reference_key) - (a->reference_key < b->reference_key);
    }
#endif
    return a->rs-b->rs;
}

/** A fitted alignment: time factor a, offset b and pitch shift k. */
struct Olaf_Alignment_Model { double a,b,k; };
/** Hits that agree with an alignment model: count, first and last query hop, and error. */
struct Olaf_Alignment_Support {
    size_t n;
    uint32_t first,last;
    double error;
};
static double pitch(const struct Olaf_Alignment_Hit *h) {
    return (h->k[0]+h->k[1]+h->k[2])/3.0;
}

/* Among repeated votes at a query frame, use the best compatible one.
 * Require strictly increasing reference positions for independent support. */
static struct Olaf_Alignment_Support verify(const struct Olaf_Alignment_Hit *hits,size_t n, struct Olaf_Alignment_Model m,
                             const struct Olaf_Alignment_Hit **chosen) {
    struct Olaf_Alignment_Support s = {0};
    uint32_t prev = 0;
    for (size_t i=0; i<n;) {
        const struct Olaf_Alignment_Hit *pick = NULL;
        double best = HUGE_VAL;
        uint32_t q = hits[i].q;
        double prediction = m.a*q+m.b;
        do {
            const struct Olaf_Alignment_Hit *h = hits+i++;
            if (s.n && h->r<=prev) continue;
            double dt = h->r-prediction;
            if (fabs(dt)>4 || fabs(dt+h->rm-m.a*h->qm)>5 || fabs(dt+h->rs-m.a*h->qs)>5)
                continue;
            if (fabs(h->k[0]-m.k)>1.5 || fabs(h->k[1]-m.k)>1.5 || fabs(h->k[2]-m.k)>1.5)
                continue;
            double error = fabs(dt)+fabs(pitch(h)-m.k);
            if (error < best) { best=error; pick=h; }
        } while (i<n && hits[i].q==q);
        if (!pick) continue;
        if (chosen) chosen[s.n]=pick;
        if (!s.n) s.first=q;
        s.last=q;
        s.error+=best;
        prev=pick->r;
        s.n++;
    }
    return s;
}

#ifdef OLAF_INSPECTOR
bool olaf_alignment_evidence(const Olaf_Alignment *a, const struct Olaf_Alignment_Result *r,
                             Olaf_Alignment_Evidence emit, void *ctx) {
    if (!a->size) return true;
    struct Olaf_Alignment_Hit *hits = malloc(a->size * sizeof(*hits));
    if (!hits) return false;
    size_t n = 0;
    for (size_t i = 0; i < a->size; ++i) {
        const struct Olaf_Alignment_Hit *hit = &a->history[(a->start+i)%MAX_HITS];
        if (hit->id == r->id) hits[n++] = *hit;
    }
    qsort(hits,n,sizeof(*hits),order_hits);
    /* Pitch hypotheses are differences of integer bins averaged over three
     * peaks, or the midpoint of two such values. Undo exp2 rounding. */
    double k = round(6*log2(r->pitch_factor)*a->bands)/6;
    struct Olaf_Alignment_Model model = {r->time_factor,r->offset,k};
    const struct Olaf_Alignment_Hit *chosen[HISTORY];
    struct Olaf_Alignment_Support support = verify(hits,n,model,chosen);
    for (size_t i = 0; i < support.n; ++i) {
        const struct Olaf_Alignment_Hit *hit = chosen[i];
        emit(ctx,hit->query_fingerprint,hit->reference_key,hit->r);
    }
    free(hits);
    return true;
}
#endif

static int order_double(const void *a,const void *b) {
    double x=*(const double *)a,y=*(const double *)b;
    return (x>y)-(x<y);
}
static double median(double *v,size_t n) {
    qsort(v,n,sizeof(*v),order_double);
    return (v[n/2]+v[(n-1)/2])*0.5;
}

/* Fit in local coordinates for references near the uint32 limit.
 * Huber weights transition at one hop. */
static struct Olaf_Alignment_Model refine(const struct Olaf_Alignment_Hit **chosen,size_t n,struct Olaf_Alignment_Model m,bool affine) {
    double k[HISTORY], sw=0,sx=0,sy=0,sxx=0,sxy=0;
    double q0=chosen[0]->q,r0=chosen[0]->r;
    for (size_t i=0;i<n;++i) {
        const struct Olaf_Alignment_Hit *h = chosen[i];
        double x=h->q-q0,y=h->r-r0;
        double residual=fabs(h->r-(m.a*h->q+m.b));
        double w=residual<=1 ? 1 : 1/residual;
        sw+=w; sx+=w*x; sy+=w*y; sxx+=w*x*x; sxy+=w*x*y;
        k[i]=pitch(h);
    }
    double denom=sw*sxx-sx*sx;
    if (affine && denom>0) {
        double a=(sw*sxy-sx*sy)/denom;
        if (a>=0.87 && a<=1.13) m.a=a;
    }
    m.b=r0-m.a*q0+(sy-m.a*sx)/sw;
    m.k=median(k,n);
    return m;
}

/* With many chance hits, two random anchors rarely belong to the same
 * alignment. Vote in coarse offset cells for a bounded set of slopes.
 * An 8-hop cell tolerates the drift from rounding a slope to 1/400 over
 * HISTORY. Hash collisions cancel votes, never combine unrelated cells.
 * Only hypotheses passing full verification can affect the final fit. */
static void vote_offsets(const struct Olaf_Alignment_Hit *v,size_t n,struct Olaf_Alignment_Model *model,
                         struct Olaf_Alignment_Support *best) {
    struct Olaf_Alignment_Vote { int64_t cell; uint32_t last; uint16_t generation, count; };
    enum { SLOTS=4096 };
    struct Olaf_Alignment_Vote votes[SLOTS]={0};
    for (int step=-52;step<=52;step++) {
        const double slope = 1.0+step/400.0;
        const int generation = step+53;
        int maximum = 0;
        struct Olaf_Alignment_Model trial={0};
        for (size_t i=0;i<n;++i) {
            double offset=v[i].r-slope*v[i].q;
            int64_t cell=(int64_t)floor(offset/8);
            struct Olaf_Alignment_Vote *vote=&votes[((uint64_t)cell*UINT64_C(11400714819323198485))>>52];
            if (vote->generation!=generation || !vote->count) {
                *vote=(struct Olaf_Alignment_Vote){cell,v[i].q,(uint16_t)generation,1};
            } else if (vote->cell!=cell) {
                vote->count--;
                continue;
            } else if (vote->last!=v[i].q) {
                vote->last=v[i].q;
                vote->count++;
            }
            if (vote->count>maximum) {
                maximum=vote->count;
                trial=(struct Olaf_Alignment_Model){slope,offset,pitch(v+i)};
            }
        }
        if (maximum<3) continue;
        struct Olaf_Alignment_Support s=verify(v,n,trial,NULL);
        if (s.n>best->n || (s.n==best->n && s.error<best->error)) {
            *best=s;
            *model=trial;
        }
    }
}

static struct Olaf_Alignment_Result fit(const Olaf_Alignment *a,const struct Olaf_Alignment_Hit *v,size_t n) {
    bool affine = a->strategy == OLAF_GEOMETRY_INVARIANT;
    struct Olaf_Alignment_Model m={1,0,0};
    struct Olaf_Alignment_Support best={0};
    /* Evenly spaced offset seeds and deterministic pairs spanning the group. */
    size_t seeds = n<MAX_TRIALS ? n : MAX_TRIALS;
    for (size_t i=0;i<seeds;++i) {
        const struct Olaf_Alignment_Hit *h=&v[i*n/seeds];
        struct Olaf_Alignment_Model trial={1,(double)h->r-h->q,pitch(h)};
        for (int j=0; j<(affine ? 2 : 1); ++j) {
            if (j) {
                const struct Olaf_Alignment_Hit *other= i==0 ? &v[n-1] : &v[((i*97+seeds/2)%seeds)*n/seeds];
                double dt=(double)other->q-h->q;
                if (fabs(dt)<16 || fabs(pitch(other)-pitch(h))>1.5) continue;
                trial.a=((double)other->r-h->r)/dt;
                if (trial.a<0.87 || trial.a>1.13) continue;
                trial.b=h->r-trial.a*h->q;
                trial.k=(pitch(h)+pitch(other))/2;
            }
            struct Olaf_Alignment_Support s=verify(v,n,trial,NULL);
            if (s.n>best.n || (s.n==best.n && s.error<best.error)) {
                best=s;
                m=trial;
            }
        }
        if (best.n==a->nanchors && !best.error) break;
    }
    if (affine && n>32 && best.n*2<a->nanchors) vote_offsets(v,n,&m,&best);
    const struct Olaf_Alignment_Hit *chosen[HISTORY];
    for (int i=0;i<3;++i) {
        struct Olaf_Alignment_Support s=verify(v,n,m,chosen);
        if (!s.n) break;
        struct Olaf_Alignment_Model next=refine(chosen,s.n,m,affine);
        struct Olaf_Alignment_Support updated=verify(v,n,next,NULL);
        /* A chance hit at the residual limit can lock a short fragment
         * to a biased slope. Allow refinement to discard one such vote
         * when the remaining anchors gain more than a full gate of error. */
        if (updated.n<s.n && (!affine || updated.n<6 || updated.n+1<s.n ||
                              updated.error+5.5>=s.error)) break;
        m=next;
    }
    best=verify(v,n,m,chosen);
    if (!best.n) return (struct Olaf_Alignment_Result){0};
    double errors[HISTORY];
    for (size_t i=0;i<best.n;++i)
        errors[i]=fabs(chosen[i]->r-(m.a*chosen[i]->q+m.b));
    double et=median(errors,best.n);
    for (size_t i=0;i<best.n;++i) errors[i]=fabs(pitch(chosen[i])-m.k);
    double ef=median(errors,best.n);
    double coverage=(best.last-best.first+1.0)/(a->anchors[a->nanchors-1]-a->anchors[0]+1.0);
    double score=best.n/(double)a->nanchors*sqrt(coverage)*exp(-et/4-ef);
    return (struct Olaf_Alignment_Result){
        .id=v[0].id,.count=(uint32_t)best.n,.query_start=best.first,.query_stop=best.last,
        .time_factor=m.a,.pitch_factor=exp2(m.k/a->bands),.offset=m.b,.coverage=coverage,
        .score=affine ? score : (double)best.n
    };
}

static bool better(struct Olaf_Alignment_Result a,struct Olaf_Alignment_Result b) {
    if (a.score != b.score) return a.score>b.score;
    if (a.count != b.count) return a.count>b.count;
    return a.id<b.id;
}

/* Refit a disjoint set of correspondences in the temporary sorted copy.
 * One query anchor can occur in both passages, but its original reference
 * vote cannot support the second fit. Never replace or rerank the winner. */
static void check_repeat(const Olaf_Alignment *a,struct Olaf_Alignment_Hit *v,size_t n,
                         struct Olaf_Alignment_Result *primary,double step,uint32_t minimum) {
    if (primary->count<minimum || n-primary->count<minimum) return;
    size_t kept=0,anchors=0;
    for (size_t i=0;i<n;++i) {
        double prediction=primary->time_factor*v[i].q+primary->offset;
        if (fabs(v[i].r-prediction)<=4) continue;
        if (!kept || v[i].q!=v[kept-1].q) anchors++;
        v[kept++]=v[i];
    }
    /* The score cannot exceed the fraction of supporting query anchors. */
    double cutoff=0.90*primary->score;
    if (anchors<minimum || (double)anchors/a->nanchors<cutoff) return;
    struct Olaf_Alignment_Result other=fit(a,v,kept);
    if (other.count<minimum || other.score<cutoff) return;
    double start=fmax(primary->query_start,other.query_start);
    double stop=fmin(primary->query_stop,other.query_stop);
    if (start>=stop) return;
    double midpoint=(start+stop)*0.5;
    double delta=(primary->time_factor-other.time_factor)*midpoint+primary->offset-other.offset;
    if (fabs(delta)*step<=0.128) return;
    primary->ambiguous=true;
    primary->alternative_offset=other.offset;
    primary->alternative_score=other.score;
}

size_t olaf_alignment_results(Olaf_Alignment *a,struct Olaf_Alignment_Result *out,size_t cap) {
    return olaf_alignment_results_timed(a,out,cap,0.008,6);
}

size_t olaf_alignment_results_timed(Olaf_Alignment *a,struct Olaf_Alignment_Result *out,
                                    size_t cap,double step,uint32_t minimum) {
    if (!isfinite(step) || step<=0) return 0;
    if (minimum<3) minimum=3; /* Two anchors alone determine an affine line. */
    if (!a || !out || !cap || !a->size) return 0;
    struct Olaf_Alignment_Hit *v=malloc(a->size*sizeof(*v));
    if (!v) return SIZE_MAX;
    for (size_t i=0;i<a->size;++i) v[i]=a->history[(a->start+i)%MAX_HITS];
    qsort(v,a->size,sizeof(*v),order_hits);
    size_t count=0;
    for (size_t i=0;i<a->size;) {
        size_t j=i+1;
        while (j<a->size && v[i].id==v[j].id) ++j;
        struct Olaf_Alignment_Result r=fit(a,v+i,j-i);
        if (r.count) {
            size_t pos=count;
            while (pos && better(r,out[pos-1])) --pos;
            if (pos<cap) {
                if (a->strategy==OLAF_GEOMETRY_INVARIANT)
                    check_repeat(a,v+i,j-i,&r,step,minimum);
                if (count<cap) ++count;
                memmove(out+pos+1,out+pos,(count-pos-1)*sizeof(*out));
                out[pos]=r;
            }
        }
        i=j;
    }
    free(v);
    return count;
}

struct Olaf_Alignment_Stats olaf_alignment_stats(const Olaf_Alignment *a) { return a->stats; }
void olaf_alignment_destroy(Olaf_Alignment *a) { free(a); }
