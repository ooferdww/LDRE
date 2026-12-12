#ifndef __SIM_MOVE_H__
#define __SIM_MOVE_H__

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* doom constants (fixed point 16.16, vanilla complevels) */
#define SIM_FRACBITS         16
#define SIM_FRACUNIT         (1 << SIM_FRACBITS)

#define SIM_FINEANGLES       8192
#define SIM_FINEMASK         (SIM_FINEANGLES - 1)
#define SIM_ANGLETOFINESHIFT 19

#define SIM_ANG45            0x20000000u
#define SIM_ANG90            0x40000000u
#define SIM_ANG180           0x80000000u
#define SIM_ANG270           0xc0000000u

#define SIM_SLOPERANGE       2048
#define SIM_DBITS            (SIM_FRACBITS - 11)

#define SIM_NF_SUBSECTOR     0x80000000u

#define SIM_MAPBLOCKSHIFT    (SIM_FRACBITS + 7)
#define SIM_MAPBLOCKSIZE     (1 << SIM_MAPBLOCKSHIFT)
#define SIM_MAPBTOFRAC       (SIM_MAPBLOCKSHIFT - SIM_FRACBITS)

#define SIM_PLAYERRADIUS     (16 * SIM_FRACUNIT)
#define SIM_PLAYERHEIGHT     (56 * SIM_FRACUNIT)
#define SIM_MAXRADIUS        (32 * SIM_FRACUNIT)
#define SIM_MAXMOVE          (30 * SIM_FRACUNIT)
#define SIM_STOPSPEED        0x1000
#define SIM_ORIG_FRICTION    0xe800
#define SIM_ORIG_FRICTION_FACTOR 2048
#define SIM_GRAVITY          SIM_FRACUNIT

/* linedef flags & slopetypes */
#define SIM_ML_BLOCKING      0x0001u
#define SIM_ML_TWOSIDED      0x0004u

/* complevel physics compatibility flags (0 = vanilla cl2/3/4) */
#define SIM_COMPAT_NONE            0u
#define SIM_COMPAT_SLIDE_ANGLE_FIX (1u << 0) /* !demo_compatibility (cl9, cl11): moveangle += 10 */
#define SIM_COMPAT_NEG_HALFSTEP    (1u << 1) /* !comp[comp_moveblock] (cl11): split xmove/ymove < -MAXMOVE/2 */
#define SIM_COMPAT_UNSTUCK         (1u << 2) /* mbf_features (cl11): tmunstuck escape in CheckLine/TryMove */
#define SIM_COMPAT_VAR_FRICTION    (1u << 3) /* variable_friction && !compatibility (cl9, cl11): ice/sludge sectors */
#define SIM_COMPAT_SKIP_BLSTART    (1u << 4) /* !demo_compatibility && !mbf21 (cl9, cl11): skip leading 0 in blocklist */

enum {
    SIM_ST_HORIZONTAL = 0,
    SIM_ST_VERTICAL   = 1,
    SIM_ST_POSITIVE   = 2,
    SIM_ST_NEGATIVE   = 3
};

enum {
    SIM_BOXTOP    = 0,
    SIM_BOXBOTTOM = 1,
    SIM_BOXLEFT   = 2,
    SIM_BOXRIGHT  = 3
};


/* flat, index-based map snapshot (no pointers) */
typedef struct {
    int32_t x;
    int32_t y;
} SimVertex;

typedef struct {
    int32_t floorheight;
    int32_t ceilingheight;
    int32_t friction;    /* ORIG_FRICTION (0xe800) unless SECF_FRICTION */
    int32_t movefactor;  /* ORIG_FRICTION_FACTOR (2048) unless SECF_FRICTION */
    int16_t special;
    uint16_t has_friction; /* 1 if SECF_FRICTION is active */
} SimSector;

typedef struct {
    int32_t v1_x, v1_y;
    int32_t v2_x, v2_y;
    int32_t dx, dy;
    int32_t bbox[4];
    uint32_t flags;
    int32_t slopetype;
    int32_t frontsector; /* index into sectors[] */
    int32_t backsector;  /* index into sectors[], or -1 if 1-sided */
    int16_t special;
} SimLine;

typedef struct {
    int32_t sector; /* index into sectors[] */
} SimSubsector;

typedef struct {
    int32_t x, y, dx, dy;
    int32_t bbox[2][4];
    uint32_t children[2]; /* if bit 31 (SIM_NF_SUBSECTOR) set -> subsector index */
} SimNode;

typedef struct {
    int32_t x, y, z;
    int32_t radius;
    int32_t height;
    int32_t block_x;
    int32_t block_y;
} SimSolidThing;

typedef struct {
    /* map geometry arrays (owned by host snapshot) */
    const SimVertex*     vertices;
    int32_t              num_vertices;

    const SimLine*       lines;
    int32_t              num_lines;

    const SimSector*     sectors;
    int32_t              num_sectors;

    const SimSubsector*  subsectors;
    int32_t              num_subsectors;

    const SimNode*       nodes;
    int32_t              num_nodes;

    /* blockmap (vanilla index-based lump) */
    int32_t              bmaporgx;
    int32_t              bmaporgy;
    int32_t              bmapwidth;
    int32_t              bmapheight;
    const int32_t*       blockmap;      /* [bmapwidth * bmapheight] offsets into blockmaplump */
    const int32_t*       blockmaplump;  /* line index lists terminated by -1 */
    int32_t              blockmaplump_len;

    /* static solid things (MF_SOLID & !MF_NOBLOCKMAP & !MF_SPECIAL) */
    const SimSolidThing* things;
    int32_t              num_things;

    /* doom trigonometric tables (pointers to finesine[10240] and tantoangle[2049]) */
    const int32_t*       finesine;      /* finecosine is finesine + 2048 */
    const uint32_t*      tantoangle;

    /* complevel physics flags (SIM_COMPAT_*) */
    uint32_t             compat_flags;
} SimMapSnapshot;

/* 64 byte player physics state */
typedef struct {
    int32_t  x;
    int32_t  y;
    int32_t  z;
    int32_t  momx;
    int32_t  momy;
    int32_t  momz;
    int32_t  floorz;
    int32_t  ceilingz;
    int32_t  dropoffz;
    uint32_t angle;
    int32_t  radius;
    int32_t  height;
    int32_t  reactiontime;
    uint8_t  onground;
    uint8_t  justattacked;
    uint8_t  slide_count;   /* diagnostic: number of P_SlideMove iterations this tic */
    uint8_t  pad0;
    int32_t  last_slide_line;
} SimPlayerState;

typedef struct {
    int8_t   forwardmove;
    int8_t   sidemove;
    int16_t  angleturn;
    uint8_t  buttons;
} SimTicCmd;

/* step a single vanilla complevel player tic (non-inline ABI entry point) */
void Sim_StepTic(const SimMapSnapshot* map, SimPlayerState* st, SimTicCmd cmd);

/* inlineable core physics kernel for zero-overhead hot loops */
#include <limits.h>
#if defined(__AVX2__) || defined(__SSE2__)
#include <immintrin.h>
#endif

#define SIM_MAX_CHECKED_LINES 256

typedef struct {
    int32_t x, y, dx, dy;
} SimDivline;

typedef struct {
    int32_t frac;
    int32_t line_idx;
} SimIntercept;

typedef struct {
    const SimMapSnapshot* map;
    SimPlayerState* st;

    int32_t tmx, tmy;
    int32_t tmbbox[4];
    int32_t tmfloorz;
    int32_t tmceilingz;
    int32_t tmdropoffz;
    int32_t ceilingline;
    int32_t floorline;

    int32_t open_top;
    int32_t open_bottom;
    int32_t open_range;
    int32_t open_lowfloor;

    int32_t bestslidefrac;
    int32_t bestslideline;
    int32_t tmxmove;
    int32_t tmymove;

    int32_t num_checked_lines;
    int32_t checked_lines[SIM_MAX_CHECKED_LINES];
} SimStepCtx;

static inline int32_t Sim_Abs(int32_t x) {
    return x < 0 ? -x : x;
}

static inline int32_t Sim_FixedMul(int32_t a, int32_t b) {
    return (int32_t)(((int64_t)a * (int64_t)b) >> SIM_FRACBITS);
}

static inline int32_t Sim_FixedDiv(int32_t a, int32_t b) {
    if ((Sim_Abs(a) >> 14) >= Sim_Abs(b)) {
        return ((a ^ b) >> 31) ^ INT_MAX;
    }
    return (int32_t)(((int64_t)a << SIM_FRACBITS) / (int64_t)b);
}

static inline int32_t Sim_AproxDistance(int32_t dx, int32_t dy) {
    dx = Sim_Abs(dx);
    dy = Sim_Abs(dy);
    if (dx < dy)
        return dx + dy - (dx >> 1);
    return dx + dy - (dy >> 1);
}

static inline int Sim_SlopeDiv(uint32_t num, uint32_t den) {
    uint64_t ans;
    if (den < 512u)
        return SIM_SLOPERANGE;
    ans = ((uint64_t)num << 3) / (uint64_t)(den >> 8);
    return ans <= SIM_SLOPERANGE ? (int)ans : SIM_SLOPERANGE;
}

static inline uint32_t Sim_PointToAngle2(const SimMapSnapshot* map, int32_t x1, int32_t y1, int32_t x, int32_t y) {
    x -= x1;
    y -= y1;
    if (!x && !y)
        return 0;

    if (x >= 0) {
        if (y >= 0) {
            if (x > y)
                return map->tantoangle[Sim_SlopeDiv((uint32_t)y, (uint32_t)x)];
            else
                return SIM_ANG90 - 1u - map->tantoangle[Sim_SlopeDiv((uint32_t)x, (uint32_t)y)];
        } else {
            y = -y;
            if (x > y)
                return 0u - map->tantoangle[Sim_SlopeDiv((uint32_t)y, (uint32_t)x)];
            else
                return SIM_ANG270 + map->tantoangle[Sim_SlopeDiv((uint32_t)x, (uint32_t)y)];
        }
    } else {
        x = -x;
        if (y >= 0) {
            if (x > y)
                return SIM_ANG180 - 1u - map->tantoangle[Sim_SlopeDiv((uint32_t)y, (uint32_t)x)];
            else
                return SIM_ANG90 + map->tantoangle[Sim_SlopeDiv((uint32_t)x, (uint32_t)y)];
        } else {
            y = -y;
            if (x > y)
                return SIM_ANG180 + map->tantoangle[Sim_SlopeDiv((uint32_t)y, (uint32_t)x)];
            else
                return SIM_ANG270 - 1u - map->tantoangle[Sim_SlopeDiv((uint32_t)x, (uint32_t)y)];
        }
    }
}

static inline int Sim_PointOnNodeSide(int32_t x, int32_t y, const SimNode* node) {
    if (!node->dx)
        return x <= node->x ? (node->dy > 0) : (node->dy < 0);
    if (!node->dy)
        return y <= node->y ? (node->dx < 0) : (node->dx > 0);

    x = (int32_t)((uint32_t)x - (uint32_t)node->x);
    y = (int32_t)((uint32_t)y - (uint32_t)node->y);

    if ((node->dy ^ node->dx ^ x ^ y) < 0)
        return (int)(((uint32_t)(node->dy ^ x)) >> 31);

    return Sim_FixedMul(y, node->dx >> SIM_FRACBITS) >= Sim_FixedMul(node->dy >> SIM_FRACBITS, x);
}

static inline int32_t Sim_PointInSubsector(const SimMapSnapshot* map, int32_t x, int32_t y) {
    if (map->num_nodes <= 0)
        return 0;

    uint32_t nodenum = (uint32_t)(map->num_nodes - 1);
    while (!(nodenum & SIM_NF_SUBSECTOR)) {
        const SimNode* node = &map->nodes[nodenum];
        nodenum = node->children[Sim_PointOnNodeSide(x, y, node)];
    }
    return (int32_t)(nodenum & ~SIM_NF_SUBSECTOR);
}

static inline int Sim_PointOnLineSide(int32_t x, int32_t y, const SimLine* line) {
    if (!line->dx)
        return x <= line->v1_x ? (line->dy > 0) : (line->dy < 0);
    if (!line->dy)
        return y <= line->v1_y ? (line->dx < 0) : (line->dx > 0);

    return Sim_FixedMul(y - line->v1_y, line->dx >> SIM_FRACBITS) >=
           Sim_FixedMul(line->dy >> SIM_FRACBITS, x - line->v1_x);
}

static inline int Sim_BoxOnLineSide(const int32_t* tmbox, const SimLine* ld) {
    int p;
    switch (ld->slopetype) {
        default:
        case SIM_ST_HORIZONTAL:
            p = (tmbox[SIM_BOXTOP] > ld->v1_y);
            return ((tmbox[SIM_BOXBOTTOM] > ld->v1_y) == p) ? (p ^ (ld->dx < 0)) : -1;
        case SIM_ST_VERTICAL:
            p = (tmbox[SIM_BOXRIGHT] < ld->v1_x);
            return ((tmbox[SIM_BOXLEFT] < ld->v1_x) == p) ? (p ^ (ld->dy < 0)) : -1;
        case SIM_ST_POSITIVE:
            p = Sim_PointOnLineSide(tmbox[SIM_BOXLEFT], tmbox[SIM_BOXTOP], ld);
            return (Sim_PointOnLineSide(tmbox[SIM_BOXRIGHT], tmbox[SIM_BOXBOTTOM], ld) == p) ? p : -1;
        case SIM_ST_NEGATIVE:
            p = Sim_PointOnLineSide(tmbox[SIM_BOXRIGHT], tmbox[SIM_BOXTOP], ld);
            return (Sim_PointOnLineSide(tmbox[SIM_BOXLEFT], tmbox[SIM_BOXBOTTOM], ld) == p) ? p : -1;
    }
}

static inline int Sim_PointOnDivlineSide(int32_t x, int32_t y, const SimDivline* line) {
    if (!line->dx) {
        if (x <= line->x)
            return line->dy > 0;
        else
            return line->dy < 0;
    }
    if (!line->dy) {
        if (y <= line->y)
            return line->dx < 0;
        else
            return line->dx > 0;
    }

    x = (int32_t)((uint32_t)x - (uint32_t)line->x);
    y = (int32_t)((uint32_t)y - (uint32_t)line->y);

    if ((line->dy ^ line->dx ^ x ^ y) < 0)
        return (line->dy ^ x) < 0;

    return Sim_FixedMul(y >> 8, line->dx >> 8) >= Sim_FixedMul(line->dy >> 8, x >> 8);
}

static inline int32_t Sim_InterceptVector2(const SimDivline* v2, const SimDivline* v1) {
    int32_t den = Sim_FixedMul(v1->dy >> 8, v2->dx) - Sim_FixedMul(v1->dx >> 8, v2->dy);
    if (!den)
        return 0;
    return Sim_FixedDiv(
        Sim_FixedMul((v1->x - v2->x) >> 8, v1->dy) +
        Sim_FixedMul((v2->y - v1->y) >> 8, v1->dx),
        den
    );
}

static inline void Sim_LineOpening(SimStepCtx* ctx, const SimLine* ld) {
    if (ld->backsector < 0) {
        ctx->open_range = 0;
        return;
    }

    const SimSector* front = &ctx->map->sectors[ld->frontsector];
    const SimSector* back  = &ctx->map->sectors[ld->backsector];

    ctx->open_top = (front->ceilingheight < back->ceilingheight)
        ? front->ceilingheight : back->ceilingheight;

    if (front->floorheight > back->floorheight) {
        ctx->open_bottom   = front->floorheight;
        ctx->open_lowfloor = back->floorheight;
    } else {
        ctx->open_bottom   = back->floorheight;
        ctx->open_lowfloor = front->floorheight;
    }

    ctx->open_range = ctx->open_top - ctx->open_bottom;
}

static inline int Sim_LineAlreadyChecked(SimStepCtx* ctx, int32_t line_idx) {
    int32_t i = 0;
    const int32_t n = ctx->num_checked_lines;
#if defined(__AVX2__)
    const __m256i v_target = _mm256_set1_epi32(line_idx);
    for (; i + 8 <= n; i += 8) {
        __m256i v_vals = _mm256_loadu_si256((const __m256i*)&ctx->checked_lines[i]);
        __m256i v_cmp  = _mm256_cmpeq_epi32(v_vals, v_target);
        if (_mm256_movemask_epi8(v_cmp) != 0) {
            return 1;
        }
    }
#elif defined(__SSE2__)
    const __m128i v_target = _mm_set1_epi32(line_idx);
    for (; i + 4 <= n; i += 4) {
        __m128i v_vals = _mm_loadu_si128((const __m128i*)&ctx->checked_lines[i]);
        __m128i v_cmp  = _mm_cmpeq_epi32(v_vals, v_target);
        if (_mm_movemask_epi8(v_cmp) != 0) {
            return 1;
        }
    }
#endif
    for (; i < n; ++i) {
        if (ctx->checked_lines[i] == line_idx)
            return 1;
    }
    if (n < SIM_MAX_CHECKED_LINES) {
        ctx->checked_lines[n] = line_idx;
        ctx->num_checked_lines = n + 1;
    }
    return 0;
}

static inline int Sim_Untouched(const SimPlayerState* st, const SimLine* ld) {
    int32_t box[4];
    box[SIM_BOXRIGHT]  = st->x + st->radius;
    box[SIM_BOXLEFT]   = st->x - st->radius;
    box[SIM_BOXTOP]    = st->y + st->radius;
    box[SIM_BOXBOTTOM] = st->y - st->radius;
    return box[SIM_BOXRIGHT]  <= ld->bbox[SIM_BOXLEFT]   ||
           box[SIM_BOXLEFT]   >= ld->bbox[SIM_BOXRIGHT]  ||
           box[SIM_BOXTOP]    <= ld->bbox[SIM_BOXBOTTOM] ||
           box[SIM_BOXBOTTOM] >= ld->bbox[SIM_BOXTOP]    ||
           Sim_BoxOnLineSide(box, ld) != -1;
}

static inline int Sim_CheckLine(SimStepCtx* ctx, int32_t line_idx) {
    const SimLine* ld = &ctx->map->lines[line_idx];

    if (ctx->tmbbox[SIM_BOXRIGHT]  <= ld->bbox[SIM_BOXLEFT]   ||
        ctx->tmbbox[SIM_BOXLEFT]   >= ld->bbox[SIM_BOXRIGHT]  ||
        ctx->tmbbox[SIM_BOXTOP]    <= ld->bbox[SIM_BOXBOTTOM] ||
        ctx->tmbbox[SIM_BOXBOTTOM] >= ld->bbox[SIM_BOXTOP]) {
        return 1;
    }

    if (Sim_BoxOnLineSide(ctx->tmbbox, ld) != -1) {
        return 1;
    }

    if (ld->backsector < 0) {
        if (ctx->map->compat_flags & SIM_COMPAT_UNSTUCK) {
            return !Sim_Untouched(ctx->st, ld) &&
                   Sim_FixedMul(ctx->tmx - ctx->st->x, ld->dy) >
                   Sim_FixedMul(ctx->tmy - ctx->st->y, ld->dx);
        }
        return 0;
    }

    if (ld->flags & SIM_ML_BLOCKING) {
        if (ctx->map->compat_flags & SIM_COMPAT_UNSTUCK) {
            return !Sim_Untouched(ctx->st, ld);
        }
        return 0;
    }

    Sim_LineOpening(ctx, ld);

    if (ctx->open_top < ctx->tmceilingz) {
        ctx->tmceilingz = ctx->open_top;
        ctx->ceilingline = line_idx;
    }

    if (ctx->open_bottom > ctx->tmfloorz) {
        ctx->tmfloorz = ctx->open_bottom;
        ctx->floorline = line_idx;
    }

    if (ctx->open_lowfloor < ctx->tmdropoffz)
        ctx->tmdropoffz = ctx->open_lowfloor;

    return 1;
}

static inline int Sim_CheckPosition(SimStepCtx* ctx, int32_t x, int32_t y) {
    const SimMapSnapshot* map = ctx->map;
    const SimPlayerState* st  = ctx->st;

    ctx->tmx = x;
    ctx->tmy = y;

    ctx->tmbbox[SIM_BOXTOP]    = y + st->radius;
    ctx->tmbbox[SIM_BOXBOTTOM] = y - st->radius;
    ctx->tmbbox[SIM_BOXRIGHT]  = x + st->radius;
    ctx->tmbbox[SIM_BOXLEFT]   = x - st->radius;

    int32_t ss_idx  = Sim_PointInSubsector(map, x, y);
    int32_t sec_idx = map->subsectors[ss_idx].sector;
    const SimSector* newsec = &map->sectors[sec_idx];

    ctx->tmfloorz    = ctx->tmdropoffz = newsec->floorheight;
    ctx->tmceilingz  = newsec->ceilingheight;
    ctx->ceilingline = -1;
    ctx->floorline   = -1;
    ctx->num_checked_lines = 0;

    int32_t xl, xh, yl, yh;

    if (map->num_things > 0) {
        xl = (ctx->tmbbox[SIM_BOXLEFT]   - map->bmaporgx - SIM_MAXRADIUS) >> SIM_MAPBLOCKSHIFT;
        xh = (ctx->tmbbox[SIM_BOXRIGHT]  - map->bmaporgx + SIM_MAXRADIUS) >> SIM_MAPBLOCKSHIFT;
        yl = (ctx->tmbbox[SIM_BOXBOTTOM] - map->bmaporgy - SIM_MAXRADIUS) >> SIM_MAPBLOCKSHIFT;
        yh = (ctx->tmbbox[SIM_BOXTOP]    - map->bmaporgy + SIM_MAXRADIUS) >> SIM_MAPBLOCKSHIFT;

        for (int32_t i = 0; i < map->num_things; ++i) {
            const SimSolidThing* th = &map->things[i];
            if (th->block_x < xl || th->block_x > xh || th->block_y < yl || th->block_y > yh)
                continue;
            int32_t blockdist = th->radius + st->radius;
            if (Sim_Abs(th->x - x) < blockdist && Sim_Abs(th->y - y) < blockdist) {
                return 0;
            }
        }
    }

    xl = (ctx->tmbbox[SIM_BOXLEFT]   - map->bmaporgx) >> SIM_MAPBLOCKSHIFT;
    xh = (ctx->tmbbox[SIM_BOXRIGHT]  - map->bmaporgx) >> SIM_MAPBLOCKSHIFT;
    yl = (ctx->tmbbox[SIM_BOXBOTTOM] - map->bmaporgy) >> SIM_MAPBLOCKSHIFT;
    yh = (ctx->tmbbox[SIM_BOXTOP]    - map->bmaporgy) >> SIM_MAPBLOCKSHIFT;

    for (int32_t bx = xl; bx <= xh; ++bx) {
        if (bx < 0 || bx >= map->bmapwidth) continue;
        for (int32_t by = yl; by <= yh; ++by) {
            if (by < 0 || by >= map->bmapheight) continue;
            int32_t offset = map->blockmap[by * map->bmapwidth + bx];
            if (map->compat_flags & SIM_COMPAT_SKIP_BLSTART)
                offset++;
            for (int32_t p = offset; p < map->blockmaplump_len; ++p) {
                int32_t line_idx = map->blockmaplump[p];
                if (line_idx == -1) break;
                if (Sim_LineAlreadyChecked(ctx, line_idx)) continue;
                if (!Sim_CheckLine(ctx, line_idx))
                    return 0;
            }
        }
    }

    return 1;
}

static inline int Sim_TryMove(SimStepCtx* ctx, int32_t x, int32_t y) {
    SimPlayerState* st = ctx->st;

    if (!Sim_CheckPosition(ctx, x, y))
        return 0;

    if (ctx->tmceilingz - ctx->tmfloorz < st->height ||
        ctx->tmceilingz - st->z < st->height) {
        if (ctx->map->compat_flags & SIM_COMPAT_UNSTUCK) {
            return !(ctx->ceilingline >= 0 && Sim_Untouched(st, &ctx->map->lines[ctx->ceilingline])) &&
                   !(ctx->floorline   >= 0 && Sim_Untouched(st, &ctx->map->lines[ctx->floorline]));
        }
        return 0;
    }

    if (ctx->tmfloorz - st->z > 24 * SIM_FRACUNIT) {
        if (ctx->map->compat_flags & SIM_COMPAT_UNSTUCK) {
            return !(ctx->ceilingline >= 0 && Sim_Untouched(st, &ctx->map->lines[ctx->ceilingline])) &&
                   !(ctx->floorline   >= 0 && Sim_Untouched(st, &ctx->map->lines[ctx->floorline]));
        }
        return 0;
    }

    st->floorz   = ctx->tmfloorz;
    st->ceilingz = ctx->tmceilingz;
    st->dropoffz = ctx->tmdropoffz;
    st->x        = x;
    st->y        = y;
    return 1;
}

static inline int32_t Sim_GetSectorFriction(const SimMapSnapshot* map, const SimPlayerState* st, int32_t* out_movefactor);

static inline void Sim_HitSlideLine(SimStepCtx* ctx, int32_t line_idx) {
    const SimMapSnapshot* map = ctx->map;
    const SimPlayerState* st  = ctx->st;
    const SimLine* ld         = &map->lines[line_idx];
    const int32_t* finecosine = map->finesine + (SIM_FINEANGLES / 4);

    int icyfloor = 0;
    if ((map->compat_flags & SIM_COMPAT_VAR_FRICTION) &&
        Sim_AproxDistance(ctx->tmxmove, ctx->tmymove) > 4 * SIM_FRACUNIT &&
        st->z <= st->floorz &&
        Sim_GetSectorFriction(map, st, NULL) > SIM_ORIG_FRICTION) {
        icyfloor = 1;
    }

    if (ld->slopetype == SIM_ST_HORIZONTAL) {
        if (icyfloor && (Sim_Abs(ctx->tmymove) > Sim_Abs(ctx->tmxmove))) {
            ctx->tmxmove /= 2;
            ctx->tmymove = -ctx->tmymove / 2;
        } else {
            ctx->tmymove = 0;
        }
        return;
    }
    if (ld->slopetype == SIM_ST_VERTICAL) {
        if (icyfloor && (Sim_Abs(ctx->tmxmove) > Sim_Abs(ctx->tmymove))) {
            ctx->tmxmove = -ctx->tmxmove / 2;
            ctx->tmymove /= 2;
        } else {
            ctx->tmxmove = 0;
        }
        return;
    }

    int side = Sim_PointOnLineSide(st->x, st->y, ld);
    uint32_t lineangle = Sim_PointToAngle2(map, 0, 0, ld->dx, ld->dy);
    if (side == 1)
        lineangle += SIM_ANG180;

    uint32_t moveangle = Sim_PointToAngle2(map, 0, 0, ctx->tmxmove, ctx->tmymove);
    if (map->compat_flags & SIM_COMPAT_SLIDE_ANGLE_FIX) {
        moveangle += 10u;
    }
    uint32_t deltaangle = moveangle - lineangle;
    int32_t movelen = Sim_AproxDistance(ctx->tmxmove, ctx->tmymove);

    if (icyfloor && (deltaangle > SIM_ANG45) && (deltaangle < SIM_ANG90 + SIM_ANG45)) {
        moveangle = lineangle - deltaangle;
        movelen /= 2;
        moveangle >>= SIM_ANGLETOFINESHIFT;
        ctx->tmxmove = Sim_FixedMul(movelen, finecosine[moveangle]);
        ctx->tmymove = Sim_FixedMul(movelen, map->finesine[moveangle]);
    } else {
        if (deltaangle > SIM_ANG180)
            deltaangle += SIM_ANG180;

        lineangle  >>= SIM_ANGLETOFINESHIFT;
        deltaangle >>= SIM_ANGLETOFINESHIFT;

        int32_t newlen = Sim_FixedMul(movelen, finecosine[deltaangle]);
        ctx->tmxmove   = Sim_FixedMul(newlen, finecosine[lineangle]);
        ctx->tmymove   = Sim_FixedMul(newlen, map->finesine[lineangle]);
    }
}

static inline int Sim_SlideTraverseCheckLine(SimStepCtx* ctx, int32_t line_idx, int32_t frac) {
    const SimLine* li = &ctx->map->lines[line_idx];
    const SimPlayerState* st = ctx->st;

    if (!(li->flags & SIM_ML_TWOSIDED)) {
        if (Sim_PointOnLineSide(st->x, st->y, li))
            return 1;
        goto isblocking;
    }

    Sim_LineOpening(ctx, li);

    if (ctx->open_range < st->height)
        goto isblocking;

    if (ctx->open_top - st->z < st->height)
        goto isblocking;

    if (ctx->open_bottom - st->z > 24 * SIM_FRACUNIT)
        goto isblocking;

    return 1;

isblocking:
    if (frac < ctx->bestslidefrac) {
        ctx->bestslidefrac = frac;
        ctx->bestslideline = line_idx;
    }
    return 0;
}

static inline void Sim_SlidePathTraverse(SimStepCtx* ctx, int32_t x1, int32_t y1, int32_t x2, int32_t y2) {
    const SimMapSnapshot* map = ctx->map;
    SimIntercept intercepts[64];
    int num_intercepts = 0;

    ctx->num_checked_lines = 0;

    if (!((x1 - map->bmaporgx) & (SIM_MAPBLOCKSIZE - 1)))
        x1 += SIM_FRACUNIT;
    if (!((y1 - map->bmaporgy) & (SIM_MAPBLOCKSIZE - 1)))
        y1 += SIM_FRACUNIT;

    SimDivline trace;
    trace.x  = x1;
    trace.y  = y1;
    trace.dx = x2 - x1;
    trace.dy = y2 - y1;

    x1 -= map->bmaporgx;
    y1 -= map->bmaporgy;
    int32_t xt1   = x1 >> SIM_MAPBLOCKSHIFT;
    int32_t yt1   = y1 >> SIM_MAPBLOCKSHIFT;
    int32_t mapx1 = x1 >> SIM_MAPBTOFRAC;
    int32_t mapy1 = y1 >> SIM_MAPBTOFRAC;

    x2 -= map->bmaporgx;
    y2 -= map->bmaporgy;
    int32_t xt2 = x2 >> SIM_MAPBLOCKSHIFT;
    int32_t yt2 = y2 >> SIM_MAPBLOCKSHIFT;

    int32_t mapxstep, mapystep, partial, xstep, ystep;

    if (xt2 > xt1) {
        mapxstep = 1;
        partial  = SIM_FRACUNIT - (mapx1 & (SIM_FRACUNIT - 1));
        ystep    = Sim_FixedDiv(y2 - y1, Sim_Abs(x2 - x1));
    } else if (xt2 < xt1) {
        mapxstep = -1;
        partial  = mapx1 & (SIM_FRACUNIT - 1);
        ystep    = Sim_FixedDiv(y2 - y1, Sim_Abs(x2 - x1));
    } else {
        mapxstep = 0;
        partial  = SIM_FRACUNIT;
        ystep    = 256 * SIM_FRACUNIT;
    }
    int32_t yintercept = mapy1 + Sim_FixedMul(partial, ystep);

    if (yt2 > yt1) {
        mapystep = 1;
        partial  = SIM_FRACUNIT - (mapy1 & (SIM_FRACUNIT - 1));
        xstep    = Sim_FixedDiv(x2 - x1, Sim_Abs(y2 - y1));
    } else if (yt2 < yt1) {
        mapystep = -1;
        partial  = mapy1 & (SIM_FRACUNIT - 1);
        xstep    = Sim_FixedDiv(x2 - x1, Sim_Abs(y2 - y1));
    } else {
        mapystep = 0;
        partial  = SIM_FRACUNIT;
        xstep    = 256 * SIM_FRACUNIT;
    }
    int32_t xintercept = mapx1 + Sim_FixedMul(partial, xstep);

    int32_t mapx = xt1;
    int32_t mapy = yt1;

    for (int count = 0; count < 64; ++count) {
        if (mapx >= 0 && mapx < map->bmapwidth && mapy >= 0 && mapy < map->bmapheight) {
            int32_t offset = map->blockmap[mapy * map->bmapwidth + mapx];
            for (int32_t p = offset; p < map->blockmaplump_len; ++p) {
                int32_t line_idx = map->blockmaplump[p];
                if (line_idx == -1) break;
                if (Sim_LineAlreadyChecked(ctx, line_idx)) continue;

                const SimLine* ld = &map->lines[line_idx];
                int s1, s2;
                if (trace.dx >  SIM_FRACUNIT * 16 || trace.dy >  SIM_FRACUNIT * 16 ||
                    trace.dx < -SIM_FRACUNIT * 16 || trace.dy < -SIM_FRACUNIT * 16) {
                    s1 = Sim_PointOnDivlineSide(ld->v1_x, ld->v1_y, &trace);
                    s2 = Sim_PointOnDivlineSide(ld->v2_x, ld->v2_y, &trace);
                } else {
                    s1 = Sim_PointOnLineSide(trace.x, trace.y, ld);
                    s2 = Sim_PointOnLineSide(trace.x + trace.dx, trace.y + trace.dy, ld);
                }

                if (s1 == s2) continue;

                SimDivline dl = { ld->v1_x, ld->v1_y, ld->dx, ld->dy };
                int32_t frac = Sim_InterceptVector2(&trace, &dl);
                if (frac < 0) continue;

                if (num_intercepts < 64) {
                    int pos = num_intercepts;
                    while (pos > 0 && intercepts[pos - 1].frac > frac) {
                        intercepts[pos] = intercepts[pos - 1];
                        --pos;
                    }
                    intercepts[pos].frac     = frac;
                    intercepts[pos].line_idx = line_idx;
                    num_intercepts++;
                }
            }
        }

        if (mapx == xt2 && mapy == yt2)
            break;

        if ((yintercept >> SIM_FRACBITS) == mapy) {
            yintercept += ystep;
            mapx += mapxstep;
        } else if ((xintercept >> SIM_FRACBITS) == mapx) {
            xintercept += xstep;
            mapy += mapystep;
        }
    }

    for (int i = 0; i < num_intercepts; ++i) {
        if (intercepts[i].frac > SIM_FRACUNIT)
            return;
        if (!Sim_SlideTraverseCheckLine(ctx, intercepts[i].line_idx, intercepts[i].frac))
            return;
    }
}

static inline void Sim_SlideMove(SimStepCtx* ctx) {
    SimPlayerState* st = ctx->st;
    int hitcount = 3;

    do {
        int32_t leadx, leady, trailx, traily;

        if (!--hitcount)
            goto stairstep;

        if (st->momx > 0) {
            leadx  = st->x + st->radius;
            trailx = st->x - st->radius;
        } else {
            leadx  = st->x - st->radius;
            trailx = st->x + st->radius;
        }

        if (st->momy > 0) {
            leady  = st->y + st->radius;
            traily = st->y - st->radius;
        } else {
            leady  = st->y - st->radius;
            traily = st->y + st->radius;
        }

        ctx->bestslidefrac = SIM_FRACUNIT + 1;
        ctx->bestslideline = -1;

        Sim_SlidePathTraverse(ctx, leadx,  leady,  leadx  + st->momx, leady  + st->momy);
        Sim_SlidePathTraverse(ctx, trailx, leady,  trailx + st->momx, leady  + st->momy);
        Sim_SlidePathTraverse(ctx, leadx,  traily, leadx  + st->momx, traily + st->momy);

        if (ctx->bestslidefrac == SIM_FRACUNIT + 1) {
        stairstep:
            if (!Sim_TryMove(ctx, st->x, st->y + st->momy))
                Sim_TryMove(ctx, st->x + st->momx, st->y);
            break;
        }

        st->last_slide_line = ctx->bestslideline;
        st->slide_count++;

        if ((ctx->bestslidefrac -= 0x800) > 0) {
            int32_t newx = Sim_FixedMul(st->momx, ctx->bestslidefrac);
            int32_t newy = Sim_FixedMul(st->momy, ctx->bestslidefrac);

            if (!Sim_TryMove(ctx, st->x + newx, st->y + newy))
                goto stairstep;
        }

        ctx->bestslidefrac = SIM_FRACUNIT - (ctx->bestslidefrac + 0x800);
        if (ctx->bestslidefrac > SIM_FRACUNIT)
            ctx->bestslidefrac = SIM_FRACUNIT;
        if (ctx->bestslidefrac <= 0)
            break;

        ctx->tmxmove = Sim_FixedMul(st->momx, ctx->bestslidefrac);
        ctx->tmymove = Sim_FixedMul(st->momy, ctx->bestslidefrac);

        Sim_HitSlideLine(ctx, ctx->bestslideline);

        st->momx = ctx->tmxmove;
        st->momy = ctx->tmymove;
    } while (!Sim_TryMove(ctx, st->x + ctx->tmxmove, st->y + ctx->tmymove));
}

static inline void Sim_AccumulateSectorFriction(const SimSector* sec, int32_t z, int32_t* friction, int32_t* movefactor) {
    if (sec->has_friction &&
        (sec->friction < *friction || *friction == SIM_ORIG_FRICTION) &&
        z <= sec->floorheight) {
        *friction   = sec->friction;
        *movefactor = sec->movefactor;
    }
}

static inline int32_t Sim_GetSectorFriction(const SimMapSnapshot* map, const SimPlayerState* st, int32_t* out_movefactor) {
    int32_t friction   = SIM_ORIG_FRICTION;
    int32_t movefactor = SIM_ORIG_FRICTION_FACTOR;

    if ((map->compat_flags & SIM_COMPAT_VAR_FRICTION) && map->num_sectors > 0) {
        int32_t ss_idx  = Sim_PointInSubsector(map, st->x, st->y);
        int32_t sec_idx = map->subsectors[ss_idx].sector;
        if (sec_idx >= 0 && sec_idx < map->num_sectors) {
            Sim_AccumulateSectorFriction(&map->sectors[sec_idx], st->z, &friction, &movefactor);
        }

        /* also check sectors straddled by the player's bounding box (to match touching_sectorlist) */
        int32_t box_l = st->x - st->radius;
        int32_t box_r = st->x + st->radius;
        int32_t box_b = st->y - st->radius;
        int32_t box_t = st->y + st->radius;
        int32_t xl = (box_l - map->bmaporgx) >> SIM_MAPBLOCKSHIFT;
        int32_t xh = (box_r - map->bmaporgx) >> SIM_MAPBLOCKSHIFT;
        int32_t yl = (box_b - map->bmaporgy) >> SIM_MAPBLOCKSHIFT;
        int32_t yh = (box_t - map->bmaporgy) >> SIM_MAPBLOCKSHIFT;
        int32_t bbox[4] = { box_t, box_b, box_l, box_r };

        for (int32_t bx = xl; bx <= xh; ++bx) {
            if (bx < 0 || bx >= map->bmapwidth) continue;
            for (int32_t by = yl; by <= yh; ++by) {
                if (by < 0 || by >= map->bmapheight) continue;
                int32_t offset = map->blockmap[by * map->bmapwidth + bx];
            if (map->compat_flags & SIM_COMPAT_SKIP_BLSTART)
                offset++;
            for (int32_t p = offset; p < map->blockmaplump_len; ++p) {
                int32_t line_idx = map->blockmaplump[p];
                    if (line_idx == -1) break;
                    const SimLine* ld = &map->lines[line_idx];
                    if (box_r <= ld->bbox[SIM_BOXLEFT]   || box_l >= ld->bbox[SIM_BOXRIGHT] ||
                        box_t <= ld->bbox[SIM_BOXBOTTOM] || box_b >= ld->bbox[SIM_BOXTOP]) {
                        continue;
                    }
                    if (Sim_BoxOnLineSide(bbox, ld) != -1) continue;
                    if (ld->frontsector >= 0 && ld->frontsector < map->num_sectors) {
                        Sim_AccumulateSectorFriction(&map->sectors[ld->frontsector], st->z, &friction, &movefactor);
                    }
                    if (ld->backsector >= 0 && ld->backsector < map->num_sectors && ld->backsector != ld->frontsector) {
                        Sim_AccumulateSectorFriction(&map->sectors[ld->backsector], st->z, &friction, &movefactor);
                    }
                }
            }
        }
    }

    if (out_movefactor) *out_movefactor = movefactor;
    return friction;
}

static inline int32_t Sim_GetMoveFactor(const SimMapSnapshot* map, const SimPlayerState* st) {
    if (!(map->compat_flags & SIM_COMPAT_VAR_FRICTION)) {
        return SIM_ORIG_FRICTION_FACTOR;
    }

    int32_t movefactor = SIM_ORIG_FRICTION_FACTOR;
    int32_t friction   = Sim_GetSectorFriction(map, st, &movefactor);
    if (friction < SIM_ORIG_FRICTION) {
        int32_t momentum = Sim_AproxDistance(st->momx, st->momy);
        if (momentum > (15000 << 2))
            movefactor <<= 3;
        else if (momentum > (15000 << 1))
            movefactor <<= 2;
        else if (momentum > 15000)
            movefactor <<= 1;
    }
    return movefactor;
}

static inline void Sim_MovePlayer(const SimMapSnapshot* map, SimPlayerState* st, SimTicCmd cmd) {
    const int32_t* finecosine = map->finesine + (SIM_FINEANGLES / 4);

    st->angle += ((uint32_t)(uint16_t)cmd.angleturn) << 16;
    st->onground = (st->z <= st->floorz) ? 1 : 0;

    if (st->onground && (cmd.forwardmove | cmd.sidemove)) {
        int32_t movefactor = Sim_GetMoveFactor(map, st);
        if (cmd.forwardmove) {
            uint32_t fine = st->angle >> SIM_ANGLETOFINESHIFT;
            int32_t move  = (int32_t)cmd.forwardmove * movefactor;
            st->momx += Sim_FixedMul(move, finecosine[fine]);
            st->momy += Sim_FixedMul(move, map->finesine[fine]);
        }
        if (cmd.sidemove) {
            uint32_t fine = (st->angle - SIM_ANG90) >> SIM_ANGLETOFINESHIFT;
            int32_t move  = (int32_t)cmd.sidemove * movefactor;
            st->momx += Sim_FixedMul(move, finecosine[fine]);
            st->momy += Sim_FixedMul(move, map->finesine[fine]);
        }
    }
}

static inline void Sim_XYMovement(SimStepCtx* ctx, SimTicCmd cmd) {
    SimPlayerState* st = ctx->st;

    if (!(st->momx | st->momy))
        return;

    if (st->momx > SIM_MAXMOVE)
        st->momx = SIM_MAXMOVE;
    else if (st->momx < -SIM_MAXMOVE)
        st->momx = -SIM_MAXMOVE;

    if (st->momy > SIM_MAXMOVE)
        st->momy = SIM_MAXMOVE;
    else if (st->momy < -SIM_MAXMOVE)
        st->momy = -SIM_MAXMOVE;

    int32_t xmove = st->momx;
    int32_t ymove = st->momy;

    do {
        int32_t ptryx, ptryy;

        if (xmove > SIM_MAXMOVE / 2 ||
            ymove > SIM_MAXMOVE / 2 ||
            ((ctx->map->compat_flags & SIM_COMPAT_NEG_HALFSTEP) &&
             (xmove < -SIM_MAXMOVE / 2 || ymove < -SIM_MAXMOVE / 2))) {
            ptryx = st->x + xmove / 2;
            ptryy = st->y + ymove / 2;
            xmove >>= 1;
            ymove >>= 1;
        } else {
            ptryx = st->x + xmove;
            ptryy = st->y + ymove;
            xmove = ymove = 0;
        }

        if (!Sim_TryMove(ctx, ptryx, ptryy)) {
            Sim_SlideMove(ctx);
        }
    } while (xmove || ymove);

    if (st->z > st->floorz)
        return;

    if (st->momx > -SIM_STOPSPEED && st->momx < SIM_STOPSPEED &&
        st->momy > -SIM_STOPSPEED && st->momy < SIM_STOPSPEED &&
        !(cmd.forwardmove | cmd.sidemove)) {
        st->momx = 0;
        st->momy = 0;
    } else if (ctx->map->compat_flags & SIM_COMPAT_VAR_FRICTION) {
        int32_t friction = Sim_GetSectorFriction(ctx->map, st, NULL);
        st->momx = Sim_FixedMul(st->momx, friction);
        st->momy = Sim_FixedMul(st->momy, friction);
    } else {
        /* 32-bit exact equivalent of Sim_FixedMul(mom, 0xe800) since |mom| <= 30*65536 */
        st->momx = (st->momx * 29) >> 5;
        st->momy = (st->momy * 29) >> 5;
    }
}

static inline void Sim_ZMovement(SimPlayerState* st) {
    st->z += st->momz;

    if (st->z <= st->floorz) {
        if (st->momz < 0)
            st->momz = 0;
        st->z = st->floorz;
    } else {
        if (st->momz == 0)
            st->momz = -SIM_GRAVITY;
        st->momz -= SIM_GRAVITY;
    }

    if (st->z + st->height > st->ceilingz) {
        if (st->momz > 0)
            st->momz = 0;
        st->z = st->ceilingz - st->height;
    }
}

static inline void Sim_StepTicInline(const SimMapSnapshot* __restrict map, SimPlayerState* __restrict st, SimTicCmd cmd) {
    SimStepCtx ctx;
    ctx.map               = map;
    ctx.st                = st;
    ctx.num_checked_lines = 0;

    st->slide_count     = 0;
    st->last_slide_line = -1;

    if (st->justattacked) {
        cmd.angleturn   = 0;
        cmd.forwardmove = 0xc800 / 512;
        cmd.sidemove    = 0;
        st->justattacked = 0;
    }

    if (st->reactiontime) {
        st->reactiontime--;
    } else {
        Sim_MovePlayer(map, st, cmd);
    }

    if (st->momx | st->momy) {
        Sim_XYMovement(&ctx, cmd);
    }

    if (st->z != st->floorz || st->momz) {
        Sim_ZMovement(st);
    }
}

#ifdef __cplusplus
}
#endif

#endif /* __SIM_MOVE_H__ */
