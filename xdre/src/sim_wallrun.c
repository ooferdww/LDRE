#include "sim_wallrun.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include <math.h>

#if defined(_OPENMP)
#include <omp.h>
#endif

#if defined(__AVX2__) || defined(__SSE4_1__) || defined(__SSE2__)
#include <immintrin.h>
#endif

/* ~36 degrees in bam for pre-filtering thrust angles (allows steering momentum into corners) */
#define SIM_THRUST_CONE_BAM  0x19999999u
/* ~22.5 degrees in bam for post-thrust velocity attack angle against wall */
#define SIM_GRAZE_CONE_BAM   0x10000000u
/* ~28 degrees in bam for open-ground SR50 heading cone */
#define SIM_OPEN_CONE_BAM    0x13e22e22u
/* 1.40625 degrees per byte-angle unit */
#define SIM_BYTE_ANGLE_SHIFT 24
/* versioned magic for 144-cell + ridge-weight prior */
#define SIM_PRIOR_MAGIC_V2   0x54415332u

typedef struct {
    SimPlayerState state;
    SimTicCmd      history[SIM_MAX_HORIZON_TICS];
    int64_t        score;
    int64_t        spd_sq;
    int64_t        spd_q8;
    int64_t        target_dist_q8;
    uint32_t       hash_key;
    uint8_t        is_special_lock;
    uint8_t        last_clipped;
    uint8_t        prev_slide_count;
    int8_t         prev_sidemove;
    int32_t        prev_dspd_q8;
} SimBeamNode;

static inline int32_t Wr_Abs(int32_t x) {
    return x < 0 ? -x : x;
}

static inline int32_t Wr_FixedMul(int32_t a, int32_t b) {
    return (int32_t)(((int64_t)a * (int64_t)b) >> SIM_FRACBITS);
}

static inline uint32_t Wr_AngleDiff(uint32_t a, uint32_t b) {
    uint32_t d = a - b;
    return (d > SIM_ANG180) ? (0u - d) : d;
}

static inline uint32_t Wr_AttackAngle(uint32_t move_ang, uint32_t wall_ang) {
    uint32_t d1 = Wr_AngleDiff(move_ang, wall_ang);
    uint32_t d2 = Wr_AngleDiff(move_ang, wall_ang + SIM_ANG180);
    uint32_t d  = (d1 < d2) ? d1 : d2;
    return (d > SIM_ANG90) ? (SIM_ANG180 - d) : d;
}

static inline int Wr_SlopeDiv(uint32_t num, uint32_t den) {
    uint64_t ans;
    if (den < 512u) return SIM_SLOPERANGE;
    ans = ((uint64_t)num << 3) / (uint64_t)(den >> 8);
    return ans <= SIM_SLOPERANGE ? (int)ans : SIM_SLOPERANGE;
}

static uint32_t Wr_VecToAngle(const SimMapSnapshot* map, int32_t dx, int32_t dy) {
    if (!dx && !dy) return 0;
    uint32_t udx = (dx < 0) ? (uint32_t)(-(int64_t)dx) : (uint32_t)dx;
    uint32_t udy = (dy < 0) ? (uint32_t)(-(int64_t)dy) : (uint32_t)dy;

    if (dx >= 0) {
        if (dy >= 0) {
            return (udx > udy)
                ? map->tantoangle[Wr_SlopeDiv(udy, udx)]
                : (SIM_ANG90 - 1u - map->tantoangle[Wr_SlopeDiv(udx, udy)]);
        } else {
            return (udx > udy)
                ? (0u - map->tantoangle[Wr_SlopeDiv(udy, udx)])
                : (SIM_ANG270 + map->tantoangle[Wr_SlopeDiv(udx, udy)]);
        }
    } else {
        if (dy >= 0) {
            return (udx > udy)
                ? (SIM_ANG180 - 1u - map->tantoangle[Wr_SlopeDiv(udy, udx)])
                : (SIM_ANG90 + map->tantoangle[Wr_SlopeDiv(udx, udy)]);
        } else {
            return (udx > udy)
                ? (SIM_ANG180 + map->tantoangle[Wr_SlopeDiv(udy, udx)])
                : (SIM_ANG270 - 1u - map->tantoangle[Wr_SlopeDiv(udx, udy)]);
        }
    }
}

static inline int64_t Wr_SpeedSq(const SimPlayerState* st) {
    int64_t mx = (int64_t)st->momx >> 8;
    int64_t my = (int64_t)st->momy >> 8;
    return mx * mx + my * my;
}

static inline int64_t Wr_ISqrt64(int64_t n) {
    if (n <= 0) return 0;
    uint64_t un = (uint64_t)n;
    uint64_t x  = un;
    uint64_t y  = (x >> 1) + (x & 1u);
    while (y < x) {
        x = y;
        y = (x + un / x) >> 1;
    }
    return (int64_t)x;
}

/* csv data based learner */
static inline int Wr_SpeedBinQ8(int64_t spd_q8) {
    if (spd_q8 < 14LL * 256LL) return 0;
    if (spd_q8 < 21LL * 256LL) return 1;
    if (spd_q8 < 25LL * 256LL) return 2;
    return 3;
}

static inline int Wr_SpeedBin(double speed) {
    return Wr_SpeedBinQ8((int64_t)(speed * 256.0));
}

static inline int Wr_SlideBin(int slide_count) {
    if (slide_count <= 0) return 0;
    if (slide_count == 1) return 1;
    return 2;
}

static inline int Wr_AngleBinBam(uint32_t atk_bam) {
    /* 5 deg = 59652323.2, 14 deg = 167026506.4, 22 deg = 262470224.7 */
    if (atk_bam < 59652324u)  return 0;
    if (atk_bam < 167026507u) return 1;
    if (atk_bam < 262470225u) return 2;
    return 3;
}

static inline int Wr_AngleBin(double attack_deg) {
    if (attack_deg < 5.0)  return 0;
    if (attack_deg < 14.0) return 1;
    if (attack_deg < 22.0) return 2;
    return 3;
}

static void Wr_InitBinDefaults(SimPriorBin* b, int s, int psl, int csl, int a) {
    b->sample_count     = 0;
    b->min_dspeed_q8    = (csl > 0) ? -256 : -384;
    b->mean_dspeed_q8   = (csl >= 2 && a <= 1) ? 420 : -64;
    b->return_4tic_q8   = (22 + s * 5 + psl * 3 + csl * 7 - a * 4) * 256;
    b->return_8tic_q8   = (40 + s * 9 + psl * 5 + csl * 12 - a * 6) * 256;
    b->flip_rate_q8     = (psl >= 2 && csl == 0) ? 96 : 16;
    b->mean_abs_turn_q8 = (csl > 0) ? (10 * 256) : (4 * 256);
    b->num_top_thrusts  = 0;
}

void Sim_InitDefaultPrior(SimTelemetryPrior* out_prior) {
    if (!out_prior) return;
    memset(out_prior, 0, sizeof(*out_prior));

    /* empirical ridge-calibrated default bias weights (q8, 256 = 1.0x) */
    out_prior->weights.w_speed_q8    = 320; /* 1.25x: dominant long-horizon predictor (r = +0.85) */
    out_prior->weights.w_dist_q8     = 280; /* 1.09x: arc/half-step step distance (r = +0.73) */
    out_prior->weights.w_slide_q8    = 272; /* 1.06x: active wall-slide ignition */
    out_prior->weights.w_chain_q8    = 320; /* 1.25x: 2-tic consecutive wall-chain transition */
    out_prior->weights.w_halfstep_q8 = 288; /* 1.12x: >15 u/t component half-step threshold */
    out_prior->weights.w_pivot_q8    = 296; /* 1.16x: post-boost strafe-flip / angle-setup pivot */
    out_prior->weights.w_ret4_q8     = 256; /* 1.00x: 4-tic empirical return */
    out_prior->weights.w_ret8_q8     = 304; /* 1.19x: 8-tic empirical return (captures delayed setups) */

    for (int s = 0; s < SIM_PRIOR_SPEED_BINS; ++s) {
        for (int csl = 0; csl < SIM_PRIOR_SLIDE_BINS; ++csl) {
            for (int a = 0; a < SIM_PRIOR_ANGLE_BINS; ++a) {
                Wr_InitBinDefaults(&out_prior->bins[s][csl][a], s, 0, csl, a);
                for (int psl = 0; psl < SIM_PRIOR_SLIDE_BINS; ++psl) {
                    Wr_InitBinDefaults(&out_prior->trans[s][psl][csl][a], s, psl, csl, a);
                }
            }
        }
    }
}

int Sim_SavePrior(const SimTelemetryPrior* prior, const char* filepath) {
    if (!prior || !filepath) return 0;
    FILE* f = fopen(filepath, "wb");
    if (!f) return 0;
    uint32_t magic = SIM_PRIOR_MAGIC_V2;
    fwrite(&magic, sizeof(magic), 1, f);
    size_t wrote = fwrite(prior, sizeof(*prior), 1, f);
    fclose(f);
    return (wrote == 1) ? 1 : 0;
}

int Sim_LoadPrior(SimTelemetryPrior* out_prior, const char* filepath) {
    if (!out_prior || !filepath) return 0;
    FILE* f = fopen(filepath, "rb");
    if (!f) return 0;
    uint32_t magic = 0;
    if (fread(&magic, sizeof(magic), 1, f) != 1 || magic != SIM_PRIOR_MAGIC_V2) {
        fclose(f);
        return 0;
    }
    SimTelemetryPrior tmp;
    if (fread(&tmp, sizeof(tmp), 1, f) != 1) {
        fclose(f);
        return 0;
    }
    fclose(f);
    *out_prior = tmp;
    return 1;
}

typedef struct {
    int    map;
    int    fwd;
    int    str;
    int    turn;
    double speed;
    double dist_moved;
    int    half_step;
    int    slide_count;
    double attack_deg;
} CsvRowSample;

static void Wr_RecordThrustInBin(SimPriorBin* dst_bin, int8_t f8, int8_t s8) {
    for (int t = 0; t < dst_bin->num_top_thrusts; ++t) {
        if (dst_bin->top_thrusts[t].fwd == f8 && dst_bin->top_thrusts[t].str == s8) {
            dst_bin->top_thrusts[t].count++;
            return;
        }
    }
    if (dst_bin->num_top_thrusts < SIM_PRIOR_MAX_THRUSTS) {
        int k = dst_bin->num_top_thrusts++;
        dst_bin->top_thrusts[k].fwd   = f8;
        dst_bin->top_thrusts[k].str   = s8;
        dst_bin->top_thrusts[k].count = 1;
    }
}

static void Wr_SortBinThrusts(SimPriorBin* b) {
    for (int x = 0; x < b->num_top_thrusts; ++x) {
        for (int y = x + 1; y < b->num_top_thrusts; ++y) {
            if (b->top_thrusts[y].count > b->top_thrusts[x].count) {
                SimPriorThrustEntry tmp = b->top_thrusts[x];
                b->top_thrusts[x] = b->top_thrusts[y];
                b->top_thrusts[y] = tmp;
            }
        }
    }
}

static int Wr_CompareDoubleAsc(const void* a, const void* b) {
    double da = *(const double*)a;
    double db = *(const double*)b;
    return (da > db) - (da < db);
}

int32_t Sim_TrainPriorFromCSV(SimTelemetryPrior* prior, const char* csv_filepath) {
    if (!prior || !csv_filepath || !csv_filepath[0]) return -1;

    FILE* fp = fopen(csv_filepath, "r");
    if (!fp) return -1;

    char line[1024];
    if (!fgets(line, sizeof(line), fp)) {
        fclose(fp);
        return -1;
    }

    int col_map = -1, col_fwd = -1, col_str = -1, col_turn = -1;
    int col_speed = -1, col_dist = -1, col_half = -1, col_slide = -1, col_atk = -1;

    char* tok = strtok(line, ",\r\n");
    int idx = 0;
    while (tok) {
        if (strcmp(tok, "map") == 0)                   col_map   = idx;
        else if (strcmp(tok, "fwd") == 0)              col_fwd   = idx;
        else if (strcmp(tok, "str") == 0)              col_str   = idx;
        else if (strcmp(tok, "turn") == 0)             col_turn  = idx;
        else if (strcmp(tok, "speed") == 0)            col_speed = idx;
        else if (strcmp(tok, "dist_moved") == 0)       col_dist  = idx;
        else if (strcmp(tok, "half_step") == 0)        col_half  = idx;
        else if (strcmp(tok, "slide_count") == 0)      col_slide = idx;
        else if (strcmp(tok, "attack_angle_deg") == 0) col_atk   = idx;
        tok = strtok(NULL, ",\r\n");
        ++idx;
    }

    if (col_fwd < 0 || col_str < 0 || col_speed < 0 || col_dist < 0 || col_slide < 0 || col_atk < 0) {
        fclose(fp);
        return -1;
    }

    size_t cap = 4096;
    size_t n_rows = 0;
    CsvRowSample* rows = (CsvRowSample*)malloc(sizeof(CsvRowSample) * cap);
    if (!rows) {
        fclose(fp);
        return -1;
    }

    while (fgets(line, sizeof(line), fp)) {
        if (n_rows >= cap) {
            cap *= 2;
            CsvRowSample* grown = (CsvRowSample*)realloc(rows, sizeof(CsvRowSample) * cap);
            if (!grown) break;
            rows = grown;
        }

        CsvRowSample r;
        memset(&r, 0, sizeof(r));
        char* p = strtok(line, ",\r\n");
        int c = 0;
        while (p) {
            if (c == col_map)        r.map         = atoi(p);
            else if (c == col_fwd)   r.fwd         = atoi(p);
            else if (c == col_str)   r.str         = atoi(p);
            else if (c == col_turn)  r.turn        = atoi(p);
            else if (c == col_speed) r.speed       = atof(p);
            else if (c == col_dist)  r.dist_moved  = atof(p);
            else if (c == col_half)  r.half_step   = atoi(p);
            else if (c == col_slide) r.slide_count = atoi(p);
            else if (c == col_atk)   r.attack_deg  = atof(p);
            p = strtok(NULL, ",\r\n");
            ++c;
        }
        rows[n_rows++] = r;
    }
    fclose(fp);

    if (n_rows < 10) {
        free(rows);
        return 0;
    }

    /* accumulators for 144-cell 2-tic transition table */
    double t_sum_dspd[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];
    double t_sum_ret4[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];
    double t_sum_ret8[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];
    double t_sum_flip[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];
    double t_sum_turn[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];
    int    t_bin_n[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];

    /* accumulators for 48-cell marginal fallback table */
    double m_sum_dspd[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];
    double m_sum_ret4[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];
    double m_sum_ret8[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];
    double m_sum_flip[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];
    double m_sum_turn[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];
    int    m_bin_n[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];

    /* store per-cell dspd samples to compute robust 10th-percentile floor */
    double* t_dspd_samples[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];
    int     t_dspd_cap[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];
    double* m_dspd_samples[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];
    int     m_dspd_cap[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];

    memset(t_sum_dspd, 0, sizeof(t_sum_dspd));
    memset(t_sum_ret4, 0, sizeof(t_sum_ret4));
    memset(t_sum_ret8, 0, sizeof(t_sum_ret8));
    memset(t_sum_flip, 0, sizeof(t_sum_flip));
    memset(t_sum_turn, 0, sizeof(t_sum_turn));
    memset(t_bin_n,    0, sizeof(t_bin_n));

    memset(m_sum_dspd, 0, sizeof(m_sum_dspd));
    memset(m_sum_ret4, 0, sizeof(m_sum_ret4));
    memset(m_sum_ret8, 0, sizeof(m_sum_ret8));
    memset(m_sum_flip, 0, sizeof(m_sum_flip));
    memset(m_sum_turn, 0, sizeof(m_sum_turn));
    memset(m_bin_n,    0, sizeof(m_bin_n));

    memset(t_dspd_samples, 0, sizeof(t_dspd_samples));
    memset(t_dspd_cap,     0, sizeof(t_dspd_cap));
    memset(m_dspd_samples, 0, sizeof(m_dspd_samples));
    memset(m_dspd_cap,     0, sizeof(m_dspd_cap));

    /* online feature-return covariance accumulators to calibrate bias weights */
    double sum_y = 0.0, sum_y2 = 0.0;
    double sum_f[6] = {0}, sum_f2[6] = {0}, sum_fy[6] = {0};
    int    cov_n = 0;

    int32_t ingested = 0;
    for (size_t i = 1; i + 8 < n_rows; ++i) {
        if (col_map >= 0 && (rows[i].map != rows[i - 1].map || rows[i].map != rows[i + 8].map)) {
            continue;
        }

        double prev_spd = rows[i - 1].speed;
        double cur_spd  = rows[i].speed;
        double dspd     = cur_spd - prev_spd;
        double prev_dspd = (i >= 2) ? (rows[i - 1].speed - rows[i - 2].speed) : 0.0;

        int sb   = Wr_SpeedBin(prev_spd);
        int pslb = Wr_SlideBin(rows[i - 1].slide_count);
        int cslb = Wr_SlideBin(rows[i].slide_count);
        int ab   = Wr_AngleBin(rows[i].attack_deg);

        double ret4 = 0.0, ret8 = 0.0, gamma = 1.0;
        for (int k = 0; k < 8; ++k) {
            double step_val = gamma * (rows[i + k].dist_moved + 1.5 * rows[i + k].speed);
            if (k < 4) ret4 += step_val;
            ret8 += step_val;
            gamma *= 0.92;
        }

        double is_flip = ((rows[i].str * rows[i - 1].str) < 0) ? 1.0 : 0.0;
        double abs_t   = fabs((double)rows[i].turn);

        /* record in 144-cell transition table */
        int tn = t_bin_n[sb][pslb][cslb][ab];
        if (tn >= t_dspd_cap[sb][pslb][cslb][ab]) {
            int ncap = (t_dspd_cap[sb][pslb][cslb][ab] == 0) ? 64 : t_dspd_cap[sb][pslb][cslb][ab] * 2;
            double* nb = (double*)realloc(t_dspd_samples[sb][pslb][cslb][ab], sizeof(double) * (size_t)ncap);
            if (nb) {
                t_dspd_samples[sb][pslb][cslb][ab] = nb;
                t_dspd_cap[sb][pslb][cslb][ab] = ncap;
            }
        }
        if (tn < t_dspd_cap[sb][pslb][cslb][ab]) {
            t_dspd_samples[sb][pslb][cslb][ab][tn] = dspd;
        }

        t_sum_dspd[sb][pslb][cslb][ab] += dspd;
        t_sum_ret4[sb][pslb][cslb][ab] += ret4;
        t_sum_ret8[sb][pslb][cslb][ab] += ret8;
        t_sum_flip[sb][pslb][cslb][ab] += is_flip;
        t_sum_turn[sb][pslb][cslb][ab] += abs_t;
        t_bin_n[sb][pslb][cslb][ab]     = tn + 1;
        Wr_RecordThrustInBin(&prior->trans[sb][pslb][cslb][ab], (int8_t)rows[i].fwd, (int8_t)rows[i].str);

        /* record in 48-cell marginal table */
        int mn = m_bin_n[sb][cslb][ab];
        if (mn >= m_dspd_cap[sb][cslb][ab]) {
            int ncap = (m_dspd_cap[sb][cslb][ab] == 0) ? 64 : m_dspd_cap[sb][cslb][ab] * 2;
            double* nb = (double*)realloc(m_dspd_samples[sb][cslb][ab], sizeof(double) * (size_t)ncap);
            if (nb) {
                m_dspd_samples[sb][cslb][ab] = nb;
                m_dspd_cap[sb][cslb][ab] = ncap;
            }
        }
        if (mn < m_dspd_cap[sb][cslb][ab]) {
            m_dspd_samples[sb][cslb][ab][mn] = dspd;
        }

        m_sum_dspd[sb][cslb][ab] += dspd;
        m_sum_ret4[sb][cslb][ab] += ret4;
        m_sum_ret8[sb][cslb][ab] += ret8;
        m_sum_flip[sb][cslb][ab] += is_flip;
        m_sum_turn[sb][cslb][ab] += abs_t;
        m_bin_n[sb][cslb][ab]     = mn + 1;
        Wr_RecordThrustInBin(&prior->bins[sb][cslb][ab], (int8_t)rows[i].fwd, (int8_t)rows[i].str);

        /* feature-return correlation statistics for high-speed movement (prev_spd > 14 u/t) */
        if (prev_spd > 14.0) {
            double fv[6];
            fv[0] = cur_spd;
            fv[1] = rows[i].dist_moved;
            fv[2] = (double)rows[i].slide_count;
            fv[3] = (rows[i - 1].slide_count > 0 && rows[i].slide_count > 0) ? (double)rows[i].slide_count : 0.0;
            fv[4] = (col_half >= 0) ? (double)rows[i].half_step : ((cur_spd > 15.0) ? 1.0 : 0.0);
            fv[5] = (prev_dspd > 1.5 && rows[i].slide_count == 0 && (is_flip > 0.5 || abs_t >= 10.0)) ? 1.0 : 0.0;

            sum_y  += ret8;
            sum_y2 += ret8 * ret8;
            for (int f = 0; f < 6; ++f) {
                sum_f[f]  += fv[f];
                sum_f2[f] += fv[f] * fv[f];
                sum_fy[f] += fv[f] * ret8;
            }
            ++cov_n;
        }

        ++ingested;
    }

    /* merge 144-cell transition statistics (sample-weighted, order-invariant) */
    for (int s = 0; s < SIM_PRIOR_SPEED_BINS; ++s) {
        for (int psl = 0; psl < SIM_PRIOR_SLIDE_BINS; ++psl) {
            for (int csl = 0; csl < SIM_PRIOR_SLIDE_BINS; ++csl) {
                for (int a = 0; a < SIM_PRIOR_ANGLE_BINS; ++a) {
                    int n = t_bin_n[s][psl][csl][a];
                    if (n > 0) {
                        SimPriorBin* b = &prior->trans[s][psl][csl][a];
                        int old_n = b->sample_count;
                        int tot_n = old_n + n;

                        double p10_dspd = -1.5;
                        if (t_dspd_samples[s][psl][csl][a]) {
                            qsort(t_dspd_samples[s][psl][csl][a], (size_t)n, sizeof(double), Wr_CompareDoubleAsc);
                            int p10_idx = (n * 10) / 100;
                            if (p10_idx >= n) p10_idx = n - 1;
                            p10_dspd = t_dspd_samples[s][psl][csl][a][p10_idx];
                            if (p10_dspd < -4.5) p10_dspd = -4.5;
                        }

                        int32_t new_mean_ds = (int32_t)((t_sum_dspd[s][psl][csl][a] / n) * 256.0);
                        int32_t new_min_ds  = (int32_t)(p10_dspd * 256.0);
                        int32_t new_ret4    = (int32_t)((t_sum_ret4[s][psl][csl][a] / n) * 256.0);
                        int32_t new_ret8    = (int32_t)((t_sum_ret8[s][psl][csl][a] / n) * 256.0);
                        int32_t new_flip    = (int32_t)((t_sum_flip[s][psl][csl][a] / n) * 256.0);
                        int32_t new_turn    = (int32_t)((t_sum_turn[s][psl][csl][a] / n) * 256.0);

                        if (old_n == 0) {
                            b->mean_dspeed_q8   = new_mean_ds;
                            b->min_dspeed_q8    = new_min_ds;
                            b->return_4tic_q8   = new_ret4;
                            b->return_8tic_q8   = new_ret8;
                            b->flip_rate_q8     = new_flip;
                            b->mean_abs_turn_q8 = new_turn;
                        } else {
                            b->mean_dspeed_q8   = (b->mean_dspeed_q8   * old_n + new_mean_ds * n) / tot_n;
                            b->min_dspeed_q8    = (b->min_dspeed_q8    * old_n + new_min_ds  * n) / tot_n;
                            b->return_4tic_q8   = (b->return_4tic_q8   * old_n + new_ret4    * n) / tot_n;
                            b->return_8tic_q8   = (b->return_8tic_q8   * old_n + new_ret8    * n) / tot_n;
                            b->flip_rate_q8     = (b->flip_rate_q8     * old_n + new_flip    * n) / tot_n;
                            b->mean_abs_turn_q8 = (b->mean_abs_turn_q8 * old_n + new_turn    * n) / tot_n;
                        }
                        b->sample_count = tot_n;
                        Wr_SortBinThrusts(b);
                    }
                    free(t_dspd_samples[s][psl][csl][a]);
                }
            }
        }
    }

    /* merge 48-cell marginal statistics */
    for (int s = 0; s < SIM_PRIOR_SPEED_BINS; ++s) {
        for (int csl = 0; csl < SIM_PRIOR_SLIDE_BINS; ++csl) {
            for (int a = 0; a < SIM_PRIOR_ANGLE_BINS; ++a) {
                int n = m_bin_n[s][csl][a];
                if (n > 0) {
                    SimPriorBin* b = &prior->bins[s][csl][a];
                    int old_n = b->sample_count;
                    int tot_n = old_n + n;

                    double p10_dspd = -1.5;
                    if (m_dspd_samples[s][csl][a]) {
                        qsort(m_dspd_samples[s][csl][a], (size_t)n, sizeof(double), Wr_CompareDoubleAsc);
                        int p10_idx = (n * 10) / 100;
                        if (p10_idx >= n) p10_idx = n - 1;
                        p10_dspd = m_dspd_samples[s][csl][a][p10_idx];
                        if (p10_dspd < -4.5) p10_dspd = -4.5;
                    }

                    int32_t new_mean_ds = (int32_t)((m_sum_dspd[s][csl][a] / n) * 256.0);
                    int32_t new_min_ds  = (int32_t)(p10_dspd * 256.0);
                    int32_t new_ret4    = (int32_t)((m_sum_ret4[s][csl][a] / n) * 256.0);
                    int32_t new_ret8    = (int32_t)((m_sum_ret8[s][csl][a] / n) * 256.0);
                    int32_t new_flip    = (int32_t)((m_sum_flip[s][csl][a] / n) * 256.0);
                    int32_t new_turn    = (int32_t)((m_sum_turn[s][csl][a] / n) * 256.0);

                    if (old_n == 0) {
                        b->mean_dspeed_q8   = new_mean_ds;
                        b->min_dspeed_q8    = new_min_ds;
                        b->return_4tic_q8   = new_ret4;
                        b->return_8tic_q8   = new_ret8;
                        b->flip_rate_q8     = new_flip;
                        b->mean_abs_turn_q8 = new_turn;
                    } else {
                        b->mean_dspeed_q8   = (b->mean_dspeed_q8   * old_n + new_mean_ds * n) / tot_n;
                        b->min_dspeed_q8    = (b->min_dspeed_q8    * old_n + new_min_ds  * n) / tot_n;
                        b->return_4tic_q8   = (b->return_4tic_q8   * old_n + new_ret4    * n) / tot_n;
                        b->return_8tic_q8   = (b->return_8tic_q8   * old_n + new_ret8    * n) / tot_n;
                        b->flip_rate_q8     = (b->flip_rate_q8     * old_n + new_flip    * n) / tot_n;
                        b->mean_abs_turn_q8 = (b->mean_abs_turn_q8 * old_n + new_turn    * n) / tot_n;
                    }
                    b->sample_count = tot_n;
                    Wr_SortBinThrusts(b);
                }
                free(m_dspd_samples[s][csl][a]);
            }
        }
    }

    /* update empirical feature bias weights from Pearson r with ret8 (clamped [224..384], i.e. 0.875x..1.5x) */
    if (cov_n >= 20) {
        double mean_y = sum_y / cov_n;
        double var_y  = (sum_y2 / cov_n) - mean_y * mean_y;
        if (var_y > 1e-6) {
            double std_y = sqrt(var_y);
            int32_t learned_q8[6];
            for (int f = 0; f < 6; ++f) {
                double mean_x = sum_f[f] / cov_n;
                double var_x  = (sum_f2[f] / cov_n) - mean_x * mean_x;
                double r = 0.0;
                if (var_x > 1e-9) {
                    double cov_xy = (sum_fy[f] / cov_n) - mean_x * mean_y;
                    r = cov_xy / (sqrt(var_x) * std_y);
                }
                if (r < 0.0) r = 0.0;
                if (r > 1.0) r = 1.0;
                int32_t wq = 240 + (int32_t)(r * 144.0);
                if (wq < 224) wq = 224;
                if (wq > 384) wq = 384;
                learned_q8[f] = wq;
            }
            int old_rows = prior->trained_rows;
            int tot_rows = old_rows + ingested;
            if (old_rows <= 0) {
                prior->weights.w_speed_q8    = learned_q8[0];
                prior->weights.w_dist_q8     = learned_q8[1];
                prior->weights.w_slide_q8    = learned_q8[2];
                prior->weights.w_chain_q8    = learned_q8[3];
                prior->weights.w_halfstep_q8 = learned_q8[4];
                prior->weights.w_pivot_q8    = learned_q8[5];
            } else {
                prior->weights.w_speed_q8    = (prior->weights.w_speed_q8    * old_rows + learned_q8[0] * ingested) / tot_rows;
                prior->weights.w_dist_q8     = (prior->weights.w_dist_q8     * old_rows + learned_q8[1] * ingested) / tot_rows;
                prior->weights.w_slide_q8    = (prior->weights.w_slide_q8    * old_rows + learned_q8[2] * ingested) / tot_rows;
                prior->weights.w_chain_q8    = (prior->weights.w_chain_q8    * old_rows + learned_q8[3] * ingested) / tot_rows;
                prior->weights.w_halfstep_q8 = (prior->weights.w_halfstep_q8 * old_rows + learned_q8[4] * ingested) / tot_rows;
                prior->weights.w_pivot_q8    = (prior->weights.w_pivot_q8    * old_rows + learned_q8[5] * ingested) / tot_rows;
            }
        }
    }

    prior->trained_rows += ingested;
    prior->files_loaded += 1;
    free(rows);
    return ingested;
}

/* blocking nearby wall detector */
int32_t Sim_DetectNearbyWalls(
    const SimMapSnapshot* map,
    const SimPlayerState* st,
    int32_t scan_radius,
    SimNearbyWall* out_walls,
    int32_t max_walls
) {
    int32_t count = 0;
    int32_t checked[128];
    int32_t num_checked = 0;

    int32_t box_left   = st->x - scan_radius;
    int32_t box_right  = st->x + scan_radius;
    int32_t box_bottom = st->y - scan_radius;
    int32_t box_top    = st->y + scan_radius;

    int32_t xl = (box_left   - map->bmaporgx) >> SIM_MAPBLOCKSHIFT;
    int32_t xh = (box_right  - map->bmaporgx) >> SIM_MAPBLOCKSHIFT;
    int32_t yl = (box_bottom - map->bmaporgy) >> SIM_MAPBLOCKSHIFT;
    int32_t yh = (box_top    - map->bmaporgy) >> SIM_MAPBLOCKSHIFT;

    for (int32_t bx = xl; bx <= xh; ++bx) {
        if (bx < 0 || bx >= map->bmapwidth) continue;
        for (int32_t by = yl; by <= yh; ++by) {
            if (by < 0 || by >= map->bmapheight) continue;
            int32_t offset = map->blockmap[by * map->bmapwidth + bx];
            if (offset < 0) continue;

            for (int32_t p = offset; p < map->blockmaplump_len; ++p) {
                int32_t line_idx = map->blockmaplump[p];
                if (line_idx < 0 || line_idx >= map->num_lines) break;

                int seen = 0;
                for (int32_t c = 0; c < num_checked; ++c) {
                    if (checked[c] == line_idx) { seen = 1; break; }
                }
                if (seen) continue;
                if (num_checked < 128) checked[num_checked++] = line_idx;

                const SimLine* ld = &map->lines[line_idx];
                if (box_right <= ld->bbox[SIM_BOXLEFT] || box_left >= ld->bbox[SIM_BOXRIGHT] ||
                    box_top <= ld->bbox[SIM_BOXBOTTOM] || box_bottom >= ld->bbox[SIM_BOXTOP]) {
                    continue;
                }

                int blocking = 0;
                if (ld->backsector < 0 || (ld->flags & SIM_ML_BLOCKING)) {
                    blocking = 1;
                } else {
                    const SimSector* f = &map->sectors[ld->frontsector];
                    const SimSector* b = &map->sectors[ld->backsector];
                    int32_t top    = (f->ceilingheight < b->ceilingheight) ? f->ceilingheight : b->ceilingheight;
                    int32_t bottom = (f->floorheight > b->floorheight)     ? f->floorheight   : b->floorheight;
                    if ((top - bottom) < st->height ||
                        (top - st->z) < st->height ||
                        (bottom - st->z) > 24 * SIM_FRACUNIT) {
                        blocking = 1;
                    }
                }
                if (!blocking) continue;

                int64_t ldx = (int64_t)ld->dx;
                int64_t ldy = (int64_t)ld->dy;
                int64_t len_sq = (ldx >> 8) * (ldx >> 8) + (ldy >> 8) * (ldy >> 8);
                if (len_sq <= 0) continue;

                int64_t px = (int64_t)(st->x - ld->v1_x);
                int64_t py = (int64_t)(st->y - ld->v1_y);
                int64_t t_num = (px >> 8) * (ldx >> 8) + (py >> 8) * (ldy >> 8);
                if (t_num < 0) t_num = 0;
                if (t_num > len_sq) t_num = len_sq;

                int32_t closest_x = ld->v1_x + (int32_t)((ldx * t_num) / len_sq);
                int32_t closest_y = ld->v1_y + (int32_t)((ldy * t_num) / len_sq);

                int32_t dx_edge = Wr_Abs(st->x - closest_x) - st->radius;
                int32_t dy_edge = Wr_Abs(st->y - closest_y) - st->radius;
                if (dx_edge < 0) dx_edge = 0;
                if (dy_edge < 0) dy_edge = 0;
                int32_t edge_dist = (dx_edge > dy_edge) ? dx_edge : dy_edge;

                if (edge_dist > scan_radius) continue;

                if (count < max_walls) {
                    out_walls[count].line_idx    = line_idx;
                    out_walls[count].wall_angle  = Wr_VecToAngle(map, ld->dx, ld->dy);
                    out_walls[count].d_perp      = edge_dist;
                    out_walls[count].side        = ((px >> 16) * (ldy >> 16) >= (py >> 16) * (ldx >> 16)) ? 0 : 1;
                    out_walls[count].is_cardinal = (ld->slopetype == SIM_ST_HORIZONTAL || ld->slopetype == SIM_ST_VERTICAL) ? 1 : 0;
                    count++;
                }
            }
        }
    }

    return count;
}

/* candidate generator relying on geometry + learning data */
#define WR_CMD_SET_SIZE 4096u
#define WR_CMD_SET_MASK (WR_CMD_SET_SIZE - 1u)

static inline void Wr_PushCmdFast(
    SimTicCmd* out,
    int32_t* count,
    int32_t max_cmds,
    uint32_t* seen_keys,
    int8_t fwd,
    int8_t str,
    int16_t turn
) {
    if (*count >= max_cmds) return;
    /* pack (fwd, str, turn) into a non-zero 32-bit key (bit 31 set as occupied sentinel) */
    uint32_t raw = ((uint32_t)(uint8_t)fwd) |
                   (((uint32_t)(uint8_t)str) << 8) |
                   (((uint32_t)(uint16_t)turn) << 16);
    uint32_t key = (raw == 0u) ? 0xFFFFFFFFu : raw;

    uint32_t slot = (raw * 2654435761u) & WR_CMD_SET_MASK;
    while (1) {
        uint32_t cur = seen_keys[slot];
        if (cur == 0u) {
            seen_keys[slot] = key;
            break;
        }
        if (cur == key) return;
        slot = (slot + 1u) & WR_CMD_SET_MASK;
    }

    out[*count].forwardmove = fwd;
    out[*count].sidemove    = str;
    out[*count].angleturn   = turn;
    out[*count].buttons     = 0;
    (*count)++;
}

static inline void Wr_AddThrustPair(
    int8_t* pair_f,
    int8_t* pair_s,
    int* num_pairs,
    int max_pairs,
    int32_t max_r,
    int32_t max_s,
    int no_backpedal,
    int8_t f,
    int8_t s
) {
    if (f == 0 && s == 0) return;
    if (no_backpedal && f < 0) return;
    if (f < -max_r || f > max_r || s < -max_s || s > max_s) return;
    for (int i = 0; i < *num_pairs; ++i) {
        if (pair_f[i] == f && pair_s[i] == s) return;
    }
    if (*num_pairs < max_pairs) {
        pair_f[*num_pairs] = f;
        pair_s[*num_pairs] = s;
        (*num_pairs)++;
    }
}

int32_t Sim_GenerateCandidates(
    const SimMapSnapshot* map,
    const SimPlayerState* st,
    const SimSearchConfig* cfg,
    int32_t tic_idx,
    SimTicCmd* out_cmds,
    int32_t max_cmds
) {
    int32_t count = 0;
    uint32_t seen_keys[WR_CMD_SET_SIZE];
    memset(seen_keys, 0, sizeof(seen_keys));
    const int32_t* finecosine = map->finesine + (SIM_FINEANGLES / 4);

    int32_t t_min = (cfg->min_turn < -128 || cfg->min_turn >= cfg->max_turn) ? -31 : cfg->min_turn;
    int32_t t_max = (cfg->max_turn >  127 || cfg->max_turn <= cfg->min_turn) ?  32 : cfg->max_turn;

    /* regime 1: airborne (z > floorz) -> thrust has no effect */
    if (st->z > st->floorz) {
        int32_t next_momz = (st->momz == 0) ? (-2 * SIM_GRAVITY) : (st->momz - SIM_GRAVITY);
        if (st->z + next_momz <= st->floorz) {
            for (int t = t_min; t <= t_max; t += 4) {
                Wr_PushCmdFast(out_cmds, &count, max_cmds, seen_keys, 0, 0, (int16_t)(t << 8));
            }
        } else {
            Wr_PushCmdFast(out_cmds, &count, max_cmds, seen_keys, 0, 0, 0);
        }
        return count;
    }

    SimNearbyWall walls[SIM_MAX_NEARBY_WALLS];
    int32_t num_walls = Sim_DetectNearbyWalls(map, st, 56 * SIM_FRACUNIT, walls, SIM_MAX_NEARBY_WALLS);

    int32_t max_r = cfg->stroller_mode ? 25 : cfg->max_run;
    int32_t max_s = cfg->stroller_mode ? 0  : cfg->max_strafe;
    int no_bp     = cfg->no_backpedal ? 1 : 0;

    /* regime 2: wallrun/ignition cone */
    if (num_walls > 0) {
        Wr_PushCmdFast(out_cmds, &count, max_cmds, seen_keys, 0, 0, 0);

        int8_t pair_f[64];
        int8_t pair_s[64];
        int num_pairs = 0;

        if (cfg->stroller_mode) {
            Wr_AddThrustPair(pair_f, pair_s, &num_pairs, 64, max_r, max_s, 1, (int8_t)max_r, 0);
        } else {
            if (cfg->prior && cfg->prior->trained_rows > 0) {
                double cur_spd = (double)Wr_ISqrt64(Wr_SpeedSq(st)) / 256.0;
                int sb = Wr_SpeedBin(cur_spd);
                if (sb < 0) sb = 0; else if (sb >= SIM_PRIOR_SPEED_BINS) sb = SIM_PRIOR_SPEED_BINS - 1;
                for (int sl = 0; sl < SIM_PRIOR_SLIDE_BINS; ++sl) {
                    for (int a = 0; a < 2; ++a) {
                        const SimPriorBin* pb = &cfg->prior->bins[sb][sl][a];
                        int lim = (pb->num_top_thrusts < 8) ? pb->num_top_thrusts : 8;
                        for (int k = 0; k < lim; ++k) {
                            Wr_AddThrustPair(pair_f, pair_s, &num_pairs, 64, max_r, max_s, no_bp,
                                             pb->top_thrusts[k].fwd, pb->top_thrusts[k].str);
                        }
                    }
                }
            }

            const int8_t base_pairs[][2] = {
                {50, -50}, {50, 50}, {49, -50}, {49, 50}, {50, -49}, {50, 49},
                {49, -49}, {49, 49}, {48, -50}, {48, 50}, {50, -48}, {50, 48},
                {49, -46}, {49, 46}, {48, -46}, {48, 46}, {48, -48}, {48, 48},
                {46, -40}, {46, 40}, {45, -41}, {45, 41}, {50, -44}, {50, 44},
                {44, -44}, {44, 44}, {40, -40}, {40, 40}, {50, 0},   {25, -25},
                {25, 25},  {0, -50}, {0, 50}
            };
            for (int k = 0; k < (int)(sizeof(base_pairs) / sizeof(base_pairs[0])); ++k) {
                Wr_AddThrustPair(pair_f, pair_s, &num_pairs, 64, max_r, max_s, no_bp,
                                 base_pairs[k][0], base_pairs[k][1]);
            }
        }

        int has_vel = (st->momx != 0 || st->momy != 0);
        uint32_t cur_vel_ang = has_vel ? Wr_VecToAngle(map, st->momx, st->momy) : st->angle;

        for (int turn = t_min; turn <= t_max; ++turn) {
            int16_t angleturn = (int16_t)(turn << 8);
            uint32_t next_ang = st->angle + ((uint32_t)(uint16_t)angleturn << 16);

            int angle_ok = 0;
            for (int32_t w = 0; w < num_walls; ++w) {
                uint32_t wa = walls[w].wall_angle;
                if (Wr_AttackAngle(next_ang, wa) <= SIM_THRUST_CONE_BAM ||
                    Wr_AttackAngle(next_ang + SIM_ANG45, wa) <= SIM_THRUST_CONE_BAM ||
                    Wr_AttackAngle(next_ang - SIM_ANG45, wa) <= SIM_THRUST_CONE_BAM) {
                    angle_ok = 1;
                    break;
                }
            }
            if (!angle_ok) continue;

            uint32_t fine_f = (next_ang >> SIM_ANGLETOFINESHIFT) & SIM_FINEMASK;
            uint32_t fine_s = ((next_ang - SIM_ANG90) >> SIM_ANGLETOFINESHIFT) & SIM_FINEMASK;
            int32_t cos_f = finecosine[fine_f], sin_f = map->finesine[fine_f];
            int32_t cos_s = finecosine[fine_s], sin_s = map->finesine[fine_s];

            int p = 0;
#if defined(__AVX2__)
            const __m256i v_fric  = _mm256_set1_epi32(SIM_ORIG_FRICTION_FACTOR);
            const __m256i v_momx  = _mm256_set1_epi32(st->momx);
            const __m256i v_momy  = _mm256_set1_epi32(st->momy);
            const __m256i v_cos_f = _mm256_set1_epi32(cos_f);
            const __m256i v_sin_f = _mm256_set1_epi32(sin_f);
            const __m256i v_cos_s = _mm256_set1_epi32(cos_s);
            const __m256i v_sin_s = _mm256_set1_epi32(sin_s);

            for (; p + 8 <= num_pairs; p += 8) {
                __m128i f8 = _mm_loadl_epi64((const __m128i*)&pair_f[p]);
                __m128i s8 = _mm_loadl_epi64((const __m128i*)&pair_s[p]);
                __m256i vf = _mm256_mullo_epi32(_mm256_cvtepi8_epi32(f8), v_fric);
                __m256i vs = _mm256_mullo_epi32(_mm256_cvtepi8_epi32(s8), v_fric);

                /* bit-exact 64-bit >> 16 FixedMul for even and odd 32-bit lanes */
                __m256i f_odd = _mm256_srli_epi64(vf, 32);
                __m256i s_odd = _mm256_srli_epi64(vs, 32);

                __m256i mx_f_ev = _mm256_srli_epi64(_mm256_mul_epi32(vf, v_cos_f), 16);
                __m256i mx_f_od = _mm256_slli_epi64(_mm256_srli_epi64(_mm256_mul_epi32(f_odd, v_cos_f), 16), 32);
                __m256i mx_s_ev = _mm256_srli_epi64(_mm256_mul_epi32(vs, v_cos_s), 16);
                __m256i mx_s_od = _mm256_slli_epi64(_mm256_srli_epi64(_mm256_mul_epi32(s_odd, v_cos_s), 16), 32);

                __m256i my_f_ev = _mm256_srli_epi64(_mm256_mul_epi32(vf, v_sin_f), 16);
                __m256i my_f_od = _mm256_slli_epi64(_mm256_srli_epi64(_mm256_mul_epi32(f_odd, v_sin_f), 16), 32);
                __m256i my_s_ev = _mm256_srli_epi64(_mm256_mul_epi32(vs, v_sin_s), 16);
                __m256i my_s_od = _mm256_slli_epi64(_mm256_srli_epi64(_mm256_mul_epi32(s_odd, v_sin_s), 16), 32);

                __m256i dmx = _mm256_add_epi32(_mm256_blend_epi32(mx_f_ev, mx_f_od, 0xAA),
                                               _mm256_blend_epi32(mx_s_ev, mx_s_od, 0xAA));
                __m256i dmy = _mm256_add_epi32(_mm256_blend_epi32(my_f_ev, my_f_od, 0xAA),
                                               _mm256_blend_epi32(my_s_ev, my_s_od, 0xAA));

                int32_t pmx[8], pmy[8];
                _mm256_storeu_si256((__m256i*)pmx, _mm256_add_epi32(v_momx, dmx));
                _mm256_storeu_si256((__m256i*)pmy, _mm256_add_epi32(v_momy, dmy));

                for (int lane = 0; lane < 8; ++lane) {
                    int32_t post_mx = pmx[lane];
                    int32_t post_my = pmy[lane];
                    if (!(post_mx | post_my)) continue;
                    /* fast 45-degree cone check: dot(post_vel, cur_vel) >= 0 before trigonometry LUT lookup */
                    if (has_vel && (((int64_t)(post_mx >> 8) * (int64_t)(st->momx >> 8) +
                                     (int64_t)(post_my >> 8) * (int64_t)(st->momy >> 8)) < 0)) {
                        continue;
                    }

                    uint32_t post_ang = Wr_VecToAngle(map, post_mx, post_my);
                    if (has_vel && Wr_AngleDiff(post_ang, cur_vel_ang) > SIM_ANG45) {
                        continue;
                    }

                    int keep = (tic_idx < cfg->setup_no_slide_tics) ? 1 : 0;
                    if (!keep) {
                        for (int32_t w = 0; w < num_walls; ++w) {
                            uint32_t atk   = Wr_AttackAngle(post_ang, walls[w].wall_angle);
                            uint32_t limit = walls[w].is_cardinal ? 0x16c16c16u : SIM_GRAZE_CONE_BAM;
                            if (atk <= limit) {
                                keep = 1;
                                break;
                            }
                        }
                    }

                    if (keep) {
                        Wr_PushCmdFast(out_cmds, &count, max_cmds, seen_keys, pair_f[p + lane], pair_s[p + lane], angleturn);
                    }
                }
            }
#elif defined(__SSE4_1__)
            const __m128i v_fric  = _mm_set1_epi32(SIM_ORIG_FRICTION_FACTOR);
            const __m128i v_momx  = _mm_set1_epi32(st->momx);
            const __m128i v_momy  = _mm_set1_epi32(st->momy);
            const __m128i v_cos_f = _mm_set1_epi32(cos_f);
            const __m128i v_sin_f = _mm_set1_epi32(sin_f);
            const __m128i v_cos_s = _mm_set1_epi32(cos_s);
            const __m128i v_sin_s = _mm_set1_epi32(sin_s);

            for (; p + 4 <= num_pairs; p += 4) {
                __m128i f4 = _mm_cvtsi32_si128(*(const int32_t*)&pair_f[p]);
                __m128i s4 = _mm_cvtsi32_si128(*(const int32_t*)&pair_s[p]);
                __m128i vf = _mm_mullo_epi32(_mm_cvtepi8_epi32(f4), v_fric);
                __m128i vs = _mm_mullo_epi32(_mm_cvtepi8_epi32(s4), v_fric);

                __m128i f_odd = _mm_srli_epi64(vf, 32);
                __m128i s_odd = _mm_srli_epi64(vs, 32);

                __m128i mx_f_ev = _mm_srli_epi64(_mm_mul_epi32(vf, v_cos_f), 16);
                __m128i mx_f_od = _mm_slli_epi64(_mm_srli_epi64(_mm_mul_epi32(f_odd, v_cos_f), 16), 32);
                __m128i mx_s_ev = _mm_srli_epi64(_mm_mul_epi32(vs, v_cos_s), 16);
                __m128i mx_s_od = _mm_slli_epi64(_mm_srli_epi64(_mm_mul_epi32(s_odd, v_cos_s), 16), 32);

                __m128i my_f_ev = _mm_srli_epi64(_mm_mul_epi32(vf, v_sin_f), 16);
                __m128i my_f_od = _mm_slli_epi64(_mm_srli_epi64(_mm_mul_epi32(f_odd, v_sin_f), 16), 32);
                __m128i my_s_ev = _mm_srli_epi64(_mm_mul_epi32(vs, v_sin_s), 16);
                __m128i my_s_od = _mm_slli_epi64(_mm_srli_epi64(_mm_mul_epi32(s_odd, v_sin_s), 16), 32);

                __m128i dmx = _mm_add_epi32(_mm_blend_epi16(mx_f_ev, mx_f_od, 0xCC),
                                            _mm_blend_epi16(mx_s_ev, mx_s_od, 0xCC));
                __m128i dmy = _mm_add_epi32(_mm_blend_epi16(my_f_ev, my_f_od, 0xCC),
                                            _mm_blend_epi16(my_s_ev, my_s_od, 0xCC));

                int32_t pmx[4], pmy[4];
                _mm_storeu_si128((__m128i*)pmx, _mm_add_epi32(v_momx, dmx));
                _mm_storeu_si128((__m128i*)pmy, _mm_add_epi32(v_momy, dmy));

                for (int lane = 0; lane < 4; ++lane) {
                    int32_t post_mx = pmx[lane];
                    int32_t post_my = pmy[lane];
                    if (!(post_mx | post_my)) continue;

                    uint32_t post_ang = Wr_VecToAngle(map, post_mx, post_my);
                    if (has_vel && Wr_AngleDiff(post_ang, cur_vel_ang) > SIM_ANG45) {
                        continue;
                    }

                    int keep = (tic_idx < cfg->setup_no_slide_tics) ? 1 : 0;
                    if (!keep) {
                        for (int32_t w = 0; w < num_walls; ++w) {
                            uint32_t atk   = Wr_AttackAngle(post_ang, walls[w].wall_angle);
                            uint32_t limit = walls[w].is_cardinal ? 0x16c16c16u : SIM_GRAZE_CONE_BAM;
                            if (atk <= limit) {
                                keep = 1;
                                break;
                            }
                        }
                    }

                    if (keep) {
                        Wr_PushCmdFast(out_cmds, &count, max_cmds, seen_keys, pair_f[p + lane], pair_s[p + lane], angleturn);
                    }
                }
            }
#endif
            for (; p < num_pairs; ++p) {
                int32_t fmove = (int32_t)pair_f[p] * SIM_ORIG_FRICTION_FACTOR;
                int32_t smove = (int32_t)pair_s[p] * SIM_ORIG_FRICTION_FACTOR;

                int32_t post_mx = st->momx + Wr_FixedMul(fmove, cos_f) + Wr_FixedMul(smove, cos_s);
                int32_t post_my = st->momy + Wr_FixedMul(fmove, sin_f) + Wr_FixedMul(smove, sin_s);
                if (!(post_mx | post_my)) continue;

                uint32_t post_ang = Wr_VecToAngle(map, post_mx, post_my);
                if (has_vel && Wr_AngleDiff(post_ang, cur_vel_ang) > SIM_ANG45) {
                    continue;
                }

                int keep = (tic_idx < cfg->setup_no_slide_tics) ? 1 : 0;
                    if (!keep) {
                        for (int32_t w = 0; w < num_walls; ++w) {
                            uint32_t atk   = Wr_AttackAngle(post_ang, walls[w].wall_angle);
                            uint32_t limit = walls[w].is_cardinal ? 0x16c16c16u : SIM_GRAZE_CONE_BAM;
                            if (atk <= limit) {
                                keep = 1;
                                break;
                            }
                        }
                    }

                if (keep) {
                    Wr_PushCmdFast(out_cmds, &count, max_cmds, seen_keys, pair_f[p], pair_s[p], angleturn);
                }
            }
        }

        /* preserve wallrun oriented behavior when setup_no_slide_tics == 0;
         * fall through to regime 3 only when delayed-entry setup is active,
		 * however it's best that fast bruteforce's diagonal setup preset is used for now */
        if (count > 1 && cfg->setup_no_slide_tics <= 0) return count;
    }

    /* regime 3: no wallrun/setup cone */
    uint32_t ref_ang = cfg->use_target
        ? Wr_VecToAngle(map, cfg->target_x - st->x, cfg->target_y - st->y)
        : ((st->momx || st->momy) ? Wr_VecToAngle(map, st->momx, st->momy) : st->angle);

    uint32_t open_cone = (cfg->setup_no_slide_tics > 0) ? SIM_ANG90 : SIM_OPEN_CONE_BAM;

    const int8_t open_pairs[][2] = {
        {50, 50}, {49, 49}, {48, 48}, {50, 44}, {44, 50}
    };
    int num_open_pairs = (cfg->setup_no_slide_tics > 0) ? 5 : 3;

    for (int turn = t_min; turn <= t_max; ++turn) {
        int16_t angleturn = (int16_t)(turn << 8);
        uint32_t next_ang = st->angle + ((uint32_t)(uint16_t)angleturn << 16);

        for (int dir = -1; dir <= 1; dir += 2) {
            uint32_t thrust_ang = next_ang + ((dir > 0) ? SIM_ANG45 : (0u - SIM_ANG45));
            if (Wr_AngleDiff(thrust_ang, ref_ang) > open_cone) continue;

            if (cfg->stroller_mode) {
                Wr_PushCmdFast(out_cmds, &count, max_cmds, seen_keys, (int8_t)max_r, 0, angleturn);
            } else {
                for (int k = 0; k < num_open_pairs; ++k) {
                    int8_t f = open_pairs[k][0];
                    int8_t s = (int8_t)(dir > 0 ? -open_pairs[k][1] : open_pairs[k][1]);
                    if (f <= max_r && Wr_Abs(s) <= max_s) {
                        Wr_PushCmdFast(out_cmds, &count, max_cmds, seen_keys, f, s, angleturn);
                    }
                }
            }
        }
    }

    if (count == 0) {
        Wr_PushCmdFast(out_cmds, &count, max_cmds, seen_keys, (int8_t)max_r, 0, 0);
    }

    return count;
}

/* wavefront beam search with learned weights */
static int64_t Wr_ScoreState(
    const SimMapSnapshot* map,
    const SimBeamNode* parent,
    const SimPlayerState* st,
    SimTicCmd cmd,
    const SimSearchConfig* cfg,
    int32_t tic_idx,
    uint8_t prev_onground,
    int64_t* out_dspd_q8
) {
    const SimPlayerState* prev_st = &parent->state;

    int64_t progress_q8 = 0;
    if (cfg->use_target) {
        int64_t dx = (int64_t)(cfg->target_x - st->x) >> 8;
        int64_t dy = (int64_t)(cfg->target_y - st->y) >> 8;
        progress_q8 = parent->target_dist_q8 - Wr_ISqrt64(dx * dx + dy * dy);
    } else {
        int64_t step_dx = (int64_t)(st->x - prev_st->x) >> 8;
        int64_t step_dy = (int64_t)(st->y - prev_st->y) >> 8;
        progress_q8 = Wr_ISqrt64(step_dx * step_dx + step_dy * step_dy);
    }

    int64_t spd_sq      = Wr_SpeedSq(st);
    int64_t prev_spd_q8 = parent->spd_q8;
    int64_t spd_q8      = Wr_ISqrt64(spd_sq);
    int64_t dspd_q8     = spd_q8 - prev_spd_q8;
    if (out_dspd_q8) *out_dspd_q8 = dspd_q8;

    uint32_t atk_bam = 0u;
    if (st->slide_count > 0 && st->last_slide_line >= 0 && st->last_slide_line < map->num_lines &&
        (st->momx != 0 || st->momy != 0)) {
        const SimLine* ld = &map->lines[st->last_slide_line];
        uint32_t wall_ang = Wr_VecToAngle(map, ld->dx, ld->dy);
        uint32_t move_ang = Wr_VecToAngle(map, st->momx, st->momy);
        atk_bam = Wr_AttackAngle(move_ang, wall_ang);
    }

    int32_t allowed_drop_q8 = (st->slide_count > 0) ? 256 : 384;
    int64_t prior_ret_bonus = 0;
    int32_t prior_w = (cfg->weight_prior > 0) ? cfg->weight_prior : 100;

    /* learned bias multipliers (q8, 256 = 1.0x) */
    int32_t bias_speed    = 320;
    int32_t bias_dist     = 280;
    int32_t bias_slide    = 272;
    int32_t bias_chain    = 320;
    int32_t bias_halfstep = 288;
    int32_t bias_pivot    = 296;
    int32_t flip_rate_q8  = 0;

    if (cfg->prior && cfg->prior->trained_rows > 0) {
        bias_speed    = cfg->prior->weights.w_speed_q8;
        bias_dist     = cfg->prior->weights.w_dist_q8;
        bias_slide    = cfg->prior->weights.w_slide_q8;
        bias_chain    = cfg->prior->weights.w_chain_q8;
        bias_halfstep = cfg->prior->weights.w_halfstep_q8;
        bias_pivot    = cfg->prior->weights.w_pivot_q8;

        int sb   = Wr_SpeedBinQ8(prev_spd_q8);
        int pslb = Wr_SlideBin(parent->prev_slide_count);
        int cslb = Wr_SlideBin(st->slide_count);
        int ab   = Wr_AngleBinBam(atk_bam);

        if (sb   < 0) sb   = 0; else if (sb   >= SIM_PRIOR_SPEED_BINS) sb   = SIM_PRIOR_SPEED_BINS - 1;
        if (pslb < 0) pslb = 0; else if (pslb >= SIM_PRIOR_SLIDE_BINS) pslb = SIM_PRIOR_SLIDE_BINS - 1;
        if (cslb < 0) cslb = 0; else if (cslb >= SIM_PRIOR_SLIDE_BINS) cslb = SIM_PRIOR_SLIDE_BINS - 1;
        if (ab   < 0) ab   = 0; else if (ab   >= SIM_PRIOR_ANGLE_BINS) ab   = SIM_PRIOR_ANGLE_BINS - 1;

        /* prefer 2-tic markov transition bin when >= 3 samples; otherwise fall back to 48-cell marginal */
        const SimPriorBin* pb = &cfg->prior->trans[sb][pslb][cslb][ab];
        if (pb->sample_count < 3) {
            pb = &cfg->prior->bins[sb][cslb][ab];
        }

        if (pb->sample_count > 0) {
            if (pb->min_dspeed_q8 < 0) {
                allowed_drop_q8 = -pb->min_dspeed_q8 + 32;
            } else {
                allowed_drop_q8 = 64;
            }
            flip_rate_q8 = pb->flip_rate_q8;

            /* blend 4-tic return and 8-tic return (longer horizons lean more on return_8tic_q8) */
            int64_t ret_blend_q8 = (cfg->horizon_tics >= 8 && pb->return_8tic_q8 > 0)
                ? ((int64_t)pb->return_4tic_q8 + (int64_t)pb->return_8tic_q8) / 3
                : (int64_t)pb->return_4tic_q8;
            prior_ret_bonus = (ret_blend_q8 * 16 * (int64_t)prior_w) / 100;
        }
    }

    int64_t base_prog  = (progress_q8 * 12 * (int64_t)cfg->weight_progress * bias_dist) >> 8;
    int64_t base_speed = ((spd_sq / 3) * (int64_t)cfg->weight_speed * bias_speed) >> 8;
    int64_t score = base_prog + base_speed + prior_ret_bonus;

    /* half-step (>15 u/t component momentum) reward */
    if (Wr_Abs(st->momx) > 15 * SIM_FRACUNIT || Wr_Abs(st->momy) > 15 * SIM_FRACUNIT) {
        score += ((int64_t)cfg->weight_speed * 2048 * bias_halfstep) >> 8;
    }

    /* post-boost strafe-flip / angle-setup pivot bonus (when peeling off a wall after a boost) */
    int str_flipped = ((int)cmd.sidemove * (int)parent->prev_sidemove) < 0 ? 1 : 0;
    if (parent->prev_dspd_q8 > 384 && st->slide_count == 0 && (str_flipped || flip_rate_q8 >= 64)) {
        score += ((int64_t)cfg->weight_wall_bonus * 2048 * bias_pivot) >> 8;
    }

    /* enforce empirical speed-retention floor (skip during intentional delayed-entry setup tics) */
    if (prev_spd_q8 > 12 * 256 && tic_idx >= cfg->setup_no_slide_tics) {
        if (dspd_q8 < -(int64_t)allowed_drop_q8) {
            int64_t excess_q8 = (-(int64_t)allowed_drop_q8) - dspd_q8;
            score -= excess_q8 * excess_q8 * 64;
        } else if (dspd_q8 > 0) {
            score += (dspd_q8 * dspd_q8 * 40 * (int64_t)cfg->weight_speed * bias_speed) >> 8;
        }

        /* penalize brick-wall distance clipping (step distance < 95% of speed) */
        if (!cfg->use_target) {
            int64_t min_dist_q8 = (prev_spd_q8 * 19) / 20;
            if (progress_q8 < min_dist_q8) {
                int64_t clip_loss_q8 = min_dist_q8 - progress_q8;
                score -= clip_loss_q8 * clip_loss_q8 * 512;
            }
        }
    }

    /* wall-chain & special physics bonuses (weighted by learned slide & 2-tic chain biases) */
    if (st->slide_count > 0 && dspd_q8 >= -(int64_t)allowed_drop_q8) {
        int32_t chain_mult = (parent->prev_slide_count > 0) ? bias_chain : bias_slide;
        score += ((int64_t)st->slide_count * (int64_t)cfg->weight_wall_bonus * 2048 * chain_mult) >> 8;
    }

    if (((st->x & 0xFFFF) == 0) || ((st->y & 0xFFFF) == 0)) {
        score += (int64_t)cfg->weight_wall_bonus * 2048;
    }

    if (prev_onground && st->z > st->floorz && spd_q8 > 16 * 256) {
        score += (int64_t)cfg->weight_wall_bonus * 4096;
    }

    return score;
}

static int Wr_CompareNodes(const void* a, const void* b) {
    const SimBeamNode* na = (const SimBeamNode*)a;
    const SimBeamNode* nb = (const SimBeamNode*)b;
    if (nb->score > na->score) return 1;
    if (nb->score < na->score) return -1;
    return 0;
}

typedef struct {
    int64_t  score;
    uint32_t idx;
} SimSortEntry;

static int Wr_CompareSortEntries(const void* a, const void* b) {
    const SimSortEntry* ea = (const SimSortEntry*)a;
    const SimSortEntry* eb = (const SimSortEntry*)b;
    if (eb->score > ea->score) return 1;
    if (eb->score < ea->score) return -1;
    return (ea->idx > eb->idx) - (ea->idx < eb->idx);
}

/*
 * stable 8-pass 8-bit LSD radix sort for descending int64_t scores.
 * preserves exact ascending idx order on ties (bit-identical to Wr_CompareSortEntries).
 */
static inline int Wr_ResolveNumThreads(int32_t requested) {
#if defined(_OPENMP)
    int max_t = omp_get_max_threads();
    if (max_t > 32) max_t = 32;
    if (max_t < 1)  max_t = 1;
    if (requested > 0) {
        return (requested < max_t) ? requested : max_t;
    }
    return max_t;
#else
    (void)requested;
    return 1;
#endif
}

static void Wr_RadixSortDescending(SimSortEntry* buf, SimSortEntry* scratch, size_t n, int32_t num_threads) {
    if (n < 512) {
        qsort(buf, n, sizeof(SimSortEntry), Wr_CompareSortEntries);
        return;
    }

    int max_threads = 1;
#if defined(_OPENMP)
    if (n >= 16384) {
        max_threads = Wr_ResolveNumThreads(num_threads);
    }
#else
    (void)num_threads;
#endif

    size_t hist[8][256];
    memset(hist, 0, sizeof(hist));

    if (max_threads > 1) {
        static size_t th_hist[32][256];
        SimSortEntry* src = buf;
        SimSortEntry* dst = scratch;

        #pragma omp parallel num_threads(max_threads)
        {
            int tid = omp_get_thread_num();
            int nthreads = omp_get_num_threads();
            size_t chunk = (n + (size_t)nthreads - 1) / (size_t)nthreads;
            size_t start = (size_t)tid * chunk;
            size_t end   = start + chunk;
            if (end > n) end = n;

            for (int pass = 0; pass < 8; ++pass) {
                int shift = pass * 8;
                size_t local_cnt[256] = {0};

                for (size_t i = start; i < end; ++i) {
                    uint64_t key = ~((uint64_t)src[i].score ^ 0x8000000000000000ULL);
                    local_cnt[(key >> shift) & 0xFFu]++;
                }
                memcpy(th_hist[tid], local_cnt, sizeof(local_cnt));
                #pragma omp barrier

                #pragma omp single
                {
                    size_t sum = 0;
                    for (int b = 0; b < 256; ++b) {
                        for (int t = 0; t < nthreads; ++t) {
                            size_t c = th_hist[t][b];
                            th_hist[t][b] = sum;
                            sum += c;
                        }
                    }
                }

                size_t local_off[256];
                memcpy(local_off, th_hist[tid], sizeof(local_off));

                for (size_t i = start; i < end; ++i) {
                    uint64_t key = ~((uint64_t)src[i].score ^ 0x8000000000000000ULL);
                    uint32_t bucket = (uint32_t)((key >> shift) & 0xFFu);
                    dst[local_off[bucket]++] = src[i];
                }
                #pragma omp barrier

                #pragma omp single
                {
                    SimSortEntry* tmp = src;
                    src = dst;
                    dst = tmp;
                }
            }
        }
        return;
    }

    for (size_t i = 0; i < n; ++i) {
        uint64_t key = ~((uint64_t)buf[i].score ^ 0x8000000000000000ULL);
        hist[0][(key >>  0) & 0xFFu]++;
        hist[1][(key >>  8) & 0xFFu]++;
        hist[2][(key >> 16) & 0xFFu]++;
        hist[3][(key >> 24) & 0xFFu]++;
        hist[4][(key >> 32) & 0xFFu]++;
        hist[5][(key >> 40) & 0xFFu]++;
        hist[6][(key >> 48) & 0xFFu]++;
        hist[7][(key >> 56) & 0xFFu]++;
    }

    SimSortEntry* src = buf;
    SimSortEntry* dst = scratch;

    for (int pass = 0; pass < 8; ++pass) {
        size_t sum = 0;
        for (int b = 0; b < 256; ++b) {
            size_t c = hist[pass][b];
            hist[pass][b] = sum;
            sum += c;
        }

        int shift = pass * 8;
        for (size_t i = 0; i < n; ++i) {
            uint64_t key = ~((uint64_t)src[i].score ^ 0x8000000000000000ULL);
            uint32_t bucket = (uint32_t)((key >> shift) & 0xFFu);
            dst[hist[pass][bucket]++] = src[i];
        }

        SimSortEntry* tmp = src;
        src = dst;
        dst = tmp;
    }
}

/* candidate evaluation record (omits 160 byte history[] until selected) */
typedef struct {
    SimPlayerState state;
    int64_t        score;
    int64_t        spd_sq;
    int32_t        parent_idx;
    uint32_t       hash_key;
    int32_t        dspd_q8;
    SimTicCmd      cmd;
    uint8_t        is_special_lock;
    uint8_t        last_clipped;
    uint8_t        consumed;
} SimEvalNode;

typedef struct {
    uint32_t hash_key;
    int32_t  bx;
    int32_t  by;
    uint32_t spd_bin;
    uint32_t ang_bin;
    uint8_t  is_special;
    uint8_t  occupied;
} SimBucketSlot;

/* O(1) open-addressed bucket deduplicator */
static inline int Wr_BucketInsertO1(
    SimBucketSlot* table,
    uint32_t table_mask,
    uint32_t hash_key,
    int32_t x,
    int32_t y,
    int64_t spd_sq,
    uint32_t angle,
    uint8_t is_special,
    int spatial_shift,
    int check_special
) {
    int32_t  bx      = x >> spatial_shift;
    int32_t  by      = y >> spatial_shift;
    uint32_t spd_bin = (uint32_t)(spd_sq >> 16);
    uint32_t ang_bin = angle >> 26;

    /* mix bucket coordinates without special_lock so check_special=0 and =1 share probe chains */
    uint32_t base_h = ((uint32_t)bx * 73856093u) ^
                      ((uint32_t)by * 19349663u) ^
                      (spd_bin * 83492791u) ^
                      (ang_bin * 2654435761u);

    uint32_t slot = base_h & table_mask;
    for (uint32_t probe = 0; probe <= table_mask; ++probe) {
        SimBucketSlot* s = &table[slot];
        if (!s->occupied) {
            s->occupied   = 1;
            s->hash_key   = hash_key;
            s->bx         = bx;
            s->by         = by;
            s->spd_bin    = spd_bin;
            s->ang_bin    = ang_bin;
            s->is_special = is_special;
            return 1; /* inserted new unique bucket */
        }
        if (s->bx == bx && s->by == by && s->spd_bin == spd_bin && s->ang_bin == ang_bin &&
            (!check_special || s->is_special == is_special)) {
            return 0; /* duplicate bucket */
        }
        slot = (slot + 1u) & table_mask;
    }
    return 0;
}

/* BRS_CalcAutoRange boundary-shift & clamping logic */
static void Wr_CalcAutoRange(
    int32_t centerVal,
    int32_t rangeRadius,
    int32_t minBound,
    int32_t maxBound,
    int32_t* outLow,
    int32_t* outHigh
) {
    if (minBound > maxBound) {
        int32_t tmp = minBound;
        minBound = maxBound;
        maxBound = tmp;
    }
    int32_t fromVal = centerVal + rangeRadius;
    int32_t toVal   = centerVal - rangeRadius;

    int32_t high = (fromVal > toVal) ? fromVal : toVal;
    int32_t low  = (fromVal < toVal) ? fromVal : toVal;

    int32_t offset = 0;
    if (high > maxBound) {
        offset = high - maxBound;
    } else if (low < minBound) {
        offset = low - minBound;
    }

    low  -= offset;
    high -= offset;

    if (low  < minBound) low  = minBound;
    if (high > maxBound) high = maxBound;

    *outLow  = low;
    *outHigh = high;
}

/* axis_mode: 0 = auto (X or Y), 1 = X axis only, 2 = Y axis only */
static int64_t Wr_EvalZeroFracLockMom(const SimPlayerState* st, int32_t axis_mode) {
    int x_lock = ((st->x & 0xFFFF) == 0);
    int y_lock = ((st->y & 0xFFFF) == 0);

    if (axis_mode == 1) y_lock = 0;
    else if (axis_mode == 2) x_lock = 0;

    if (!x_lock && !y_lock) return -1;

    int64_t ax = (st->momx < 0) ? -(int64_t)st->momx : (int64_t)st->momx;
    int64_t ay = (st->momy < 0) ? -(int64_t)st->momy : (int64_t)st->momy;

    if (x_lock && y_lock) return (ax > ay) ? ax : ay;
    /* position on Y (.000000) -> wall is along X -> maximize |momx|; on X -> maximize |momy| */
    return y_lock ? ax : ay;
}

void Sim_WavefrontSearch(
    const SimMapSnapshot* map,
    const SimPlayerState* start_state,
    const SimSearchConfig* cfg,
    SimSearchResult* out_result
) {
    if (!map || !start_state || !cfg || !out_result) return;
    SimBeamBranch* saved_branches = out_result->out_branches;
    int32_t        saved_max      = out_result->max_branches;
    memset(out_result, 0, sizeof(*out_result));
    out_result->out_branches = saved_branches;
    out_result->max_branches = saved_max;

    int32_t horizon = cfg->horizon_tics;
    if (horizon < 1) horizon = 1;
    if (horizon > SIM_MAX_HORIZON_TICS) horizon = SIM_MAX_HORIZON_TICS;

    int32_t beam_w = cfg->beam_width;
    if (beam_w < 16) beam_w = 16;

    int active_threads = Wr_ResolveNumThreads(cfg->num_threads);

    size_t max_next = (size_t)beam_w * SIM_MAX_CANDIDATE_CMDS;
    SimBeamNode*  cur_beam       = (SimBeamNode*)calloc((size_t)beam_w, sizeof(SimBeamNode));
    SimBeamNode*  next_cur_beam  = (SimBeamNode*)calloc((size_t)beam_w, sizeof(SimBeamNode));
    SimEvalNode*  next_eval      = (SimEvalNode*)malloc(max_next * sizeof(SimEvalNode));
    SimSortEntry* sort_buf       = (SimSortEntry*)malloc(max_next * sizeof(SimSortEntry));
    SimSortEntry* sort_scratch   = (SimSortEntry*)malloc(max_next * sizeof(SimSortEntry));
    int32_t*      kept_eval_idx  = (int32_t*)malloc((size_t)beam_w * sizeof(int32_t));
    int32_t*      parent_counts  = (int32_t*)malloc((size_t)beam_w * sizeof(int32_t));
    size_t*       parent_offsets = (size_t*)malloc((size_t)beam_w * sizeof(size_t));
    SimTicCmd*    parent_cmds    = (SimTicCmd*)malloc(max_next * sizeof(SimTicCmd));

    /* power-of-2 open-addressed hash table (>= 8x beam_w for 1x1 subpixel bucket headroom) */
    uint32_t table_cap = 2048u;
    while (table_cap < (uint32_t)beam_w * 8u) table_cap <<= 1;
    uint32_t table_mask = table_cap - 1u;
    SimBucketSlot* bucket_table = (SimBucketSlot*)malloc((size_t)table_cap * sizeof(SimBucketSlot));

    if (!cur_beam || !next_cur_beam || !next_eval || !sort_buf || !sort_scratch || !kept_eval_idx ||
        !parent_counts || !parent_offsets || !parent_cmds || !bucket_table) {
        free(cur_beam);
        free(next_cur_beam);
        free(next_eval);
        free(sort_buf);
        free(sort_scratch);
        free(kept_eval_idx);
        free(parent_counts);
        free(parent_offsets);
        free(parent_cmds);
        free(bucket_table);
        return;
    }

    cur_beam[0].state            = *start_state;
    cur_beam[0].spd_sq           = Wr_SpeedSq(start_state);
    cur_beam[0].spd_q8           = Wr_ISqrt64(cur_beam[0].spd_sq);
    if (cfg->use_target) {
        int64_t tdx = (int64_t)(cfg->target_x - start_state->x) >> 8;
        int64_t tdy = (int64_t)(cfg->target_y - start_state->y) >> 8;
        cur_beam[0].target_dist_q8 = Wr_ISqrt64(tdx * tdx + tdy * tdy);
    }
    cur_beam[0].score            = 0;
    cur_beam[0].prev_slide_count = start_state->slide_count;
    cur_beam[0].prev_sidemove    = 0;
    cur_beam[0].prev_dspd_q8     = 0;
    int32_t cur_count            = 1;

    /* default to 4x4 subpixel precision (>> 12); allow explicit 1x1 (>> 10) or custom shift */
    int spatial_shift = (cfg->subpixel_shift > 0) ? cfg->subpixel_shift : 12;

    for (int32_t t = 0; t < horizon; ++t) {
        uint64_t tic_cands = 0;
        uint64_t tic_evals = 0;

        /* phase 1: generate candidate lists per parent in parallel */
        #pragma omp parallel for num_threads(active_threads) schedule(dynamic, 4) reduction(+:tic_cands)
        for (int32_t b = 0; b < cur_count; ++b) {
            SimTicCmd* dst_cmds = &parent_cmds[(size_t)b * SIM_MAX_CANDIDATE_CMDS];
            int32_t n_cmds = Sim_GenerateCandidates(map, &cur_beam[b].state, cfg, t, dst_cmds, SIM_MAX_CANDIDATE_CMDS);
            parent_counts[b] = n_cmds;
            tic_cands += (uint64_t)n_cmds;
        }

        /* compute strict parent-major prefix offsets (makes next_eval thread-count invariant) */
        size_t next_count = 0;
        for (int32_t b = 0; b < cur_count; ++b) {
            parent_offsets[b] = next_count;
            next_count += (size_t)parent_counts[b];
        }
        if (next_count > max_next) next_count = max_next;

        /* phase 2: evaluate each parent's candidates directly into its deterministic slice */
        #pragma omp parallel for num_threads(active_threads) schedule(dynamic, 4) reduction(+:tic_evals)
        for (int32_t b = 0; b < cur_count; ++b) {
            const SimBeamNode* node = &cur_beam[b];
            const SimTicCmd* cmds   = &parent_cmds[(size_t)b * SIM_MAX_CANDIDATE_CMDS];
            int32_t n_cmds          = parent_counts[b];
            size_t base_dst         = parent_offsets[b];

            for (int32_t c = 0; c < n_cmds; ++c) {
                size_t dst_idx = base_dst + (size_t)c;
                if (dst_idx >= max_next) break;

                SimPlayerState stepped = node->state;
                uint8_t was_onground = (stepped.z <= stepped.floorz) ? 1 : 0;
                Sim_StepTic(map, &stepped, cmds[c]);
                tic_evals++;

                SimEvalNode* dst = &next_eval[dst_idx];
                if (t < cfg->setup_no_slide_tics && stepped.slide_count > 0) {
                    dst->consumed = 2; /* mark filtered out */
                    continue;
                }

                dst->state      = stepped;
                dst->parent_idx = b;
                dst->cmd        = cmds[c];
                dst->spd_sq     = Wr_SpeedSq(&stepped);

                int64_t step_dx   = (int64_t)(stepped.x - node->state.x) >> 8;
                int64_t step_dy   = (int64_t)(stepped.y - node->state.y) >> 8;
                int64_t step_d_q8 = Wr_ISqrt64(step_dx * step_dx + step_dy * step_dy);
                int64_t prev_s_q8 = node->spd_q8;
                dst->last_clipped = (prev_s_q8 > 12 * 256 && step_d_q8 < (prev_s_q8 * 19) / 20) ? 1 : 0;

                int64_t dspd_q8 = 0;
                dst->score = node->score + Wr_ScoreState(map, node, &stepped, cmds[c], cfg, t, was_onground, &dspd_q8);
                dst->dspd_q8  = (int32_t)dspd_q8;
                dst->consumed = 0;

                dst->is_special_lock = (((stepped.x & 0xFFFF) == 0) ||
                                        ((stepped.y & 0xFFFF) == 0) ||
                                        (was_onground && stepped.z > stepped.floorz)) ? 1 : 0;

                uint32_t hx = (uint32_t)(stepped.x >> spatial_shift);
                uint32_t hy = (uint32_t)(stepped.y >> spatial_shift);
                uint32_t hs = (uint32_t)(dst->spd_sq >> 16);
                uint32_t ha = (uint32_t)(stepped.angle >> 26);
                dst->hash_key = (hx * 73856093u) ^ (hy * 19349663u) ^ (hs * 83492791u) ^ (ha * 2654435761u) ^ (uint32_t)dst->is_special_lock;
            }
        }

        out_result->candidates_generated += tic_cands;
        out_result->states_evaluated     += tic_evals;

        size_t valid_count = 0;
        for (size_t i = 0; i < next_count; ++i) {
            if (next_eval[i].consumed != 2) {
                sort_buf[valid_count].score = next_eval[i].score;
                sort_buf[valid_count].idx   = (uint32_t)i;
                valid_count++;
            }
        }
        if (valid_count == 0) break;

        Wr_RadixSortDescending(sort_buf, sort_scratch, valid_count, cfg->num_threads);

        memset(bucket_table, 0, (size_t)table_cap * sizeof(SimBucketSlot));
        int32_t kept = 0;
        int32_t main_quota = (beam_w * 4) / 5;

/* pass 1: top 80% of beam by overall learning weighted score */
        for (size_t i = 0; i < valid_count && kept < main_quota; ++i) {
            uint32_t eidx = sort_buf[i].idx;
            SimEvalNode* cand = &next_eval[eidx];
            if (Wr_BucketInsertO1(bucket_table, table_mask, cand->hash_key,
                                  cand->state.x, cand->state.y, cand->spd_sq, cand->state.angle,
                                  cand->is_special_lock, spatial_shift, 1)) {
                kept_eval_idx[kept++] = (int32_t)eidx;
                cand->consumed = 1;
            }
        }

        /* pass 2: reserve 20% of beam for controlled speed (18..25.5 u/t) non-clipped setups */
        const int64_t min_ctrl_sq = (18LL * 256LL) * (18LL * 256LL);
        const int64_t max_ctrl_sq = (6528LL) * (6528LL); /* 25.5 * 256 */
        for (size_t i = 0; i < valid_count && kept < beam_w; ++i) {
            uint32_t eidx = sort_buf[i].idx;
            SimEvalNode* cand = &next_eval[eidx];
            if (cand->consumed || cand->last_clipped) continue;
            if (cand->spd_sq < min_ctrl_sq || cand->spd_sq > max_ctrl_sq) continue;

            if (Wr_BucketInsertO1(bucket_table, table_mask, cand->hash_key,
                                  cand->state.x, cand->state.y, cand->spd_sq, cand->state.angle,
                                  cand->is_special_lock, spatial_shift, 0)) {
                kept_eval_idx[kept++] = (int32_t)eidx;
                cand->consumed = 1;
            }
        }

        /* pass 3: fill any remaining slots with next highest scoring unique states */
        for (size_t i = 0; i < valid_count && kept < beam_w; ++i) {
            uint32_t eidx = sort_buf[i].idx;
            SimEvalNode* cand = &next_eval[eidx];
            if (cand->consumed) continue;

            if (Wr_BucketInsertO1(bucket_table, table_mask, cand->hash_key,
                                  cand->state.x, cand->state.y, cand->spd_sq, cand->state.angle,
                                  cand->is_special_lock, spatial_shift, 0)) {
                kept_eval_idx[kept++] = (int32_t)eidx;
                cand->consumed = 1;
            }
        }

        /* materialize full SimBeamNode + history only for the <= beam_w survivors (no re-simulation) */
        #pragma omp parallel for num_threads(active_threads) schedule(static)
        for (int32_t k = 0; k < kept; ++k) {
            const SimEvalNode* ev    = &next_eval[kept_eval_idx[k]];
            const SimBeamNode* pnode = &cur_beam[ev->parent_idx];

            SimBeamNode* dst = &next_cur_beam[k];
            dst->state = ev->state;
            if (t > 0) {
                memcpy(dst->history, pnode->history, sizeof(SimTicCmd) * (size_t)t);
            }
            dst->history[t]       = ev->cmd;
            dst->score            = ev->score;
            dst->spd_sq           = ev->spd_sq;
            dst->spd_q8           = Wr_ISqrt64(ev->spd_sq);
            if (cfg->use_target) {
                int64_t tdx = (int64_t)(cfg->target_x - ev->state.x) >> 8;
                int64_t tdy = (int64_t)(cfg->target_y - ev->state.y) >> 8;
                dst->target_dist_q8 = Wr_ISqrt64(tdx * tdx + tdy * tdy);
            }
            dst->hash_key         = ev->hash_key;
            dst->is_special_lock  = ev->is_special_lock;
            dst->last_clipped     = ev->last_clipped;
            dst->prev_slide_count = ev->state.slide_count;
            dst->prev_sidemove    = ev->cmd.sidemove;
            dst->prev_dspd_q8     = ev->dspd_q8;
        }

        /* swap cur_beam and next_cur_beam pointers in O(1) */
        SimBeamNode* tmp_beam = cur_beam;
        cur_beam      = next_cur_beam;
        next_cur_beam = tmp_beam;
        cur_count     = kept;
    }

    if (cur_count > 0) {
        for (int32_t k = 0; k < cur_count; ++k) {
            int64_t term_bonus = cur_beam[k].last_clipped
                ? 0
                : (cur_beam[k].spd_sq * (int64_t)cfg->weight_speed);
            cur_beam[k].score += term_bonus;
        }
        qsort(cur_beam, (size_t)cur_count, sizeof(SimBeamNode), Wr_CompareNodes);

        out_result->best_state = cur_beam[0].state;
        out_result->best_score = cur_beam[0].score;
        out_result->num_tics   = horizon;
        memcpy(out_result->cmds, cur_beam[0].history, sizeof(SimTicCmd) * (size_t)horizon);

        if (out_result->out_branches && out_result->max_branches > 0) {
            int32_t copy_n = (cur_count < out_result->max_branches) ? cur_count : out_result->max_branches;
            for (int32_t k = 0; k < copy_n; ++k) {
                out_result->out_branches[k].end_state = cur_beam[k].state;
                out_result->out_branches[k].num_tics  = horizon;
                out_result->out_branches[k].score     = cur_beam[k].score;
                memcpy(out_result->out_branches[k].cmds, cur_beam[k].history, sizeof(SimTicCmd) * (size_t)horizon);
            }
            out_result->num_branches = copy_n;
        }
    }

    free(cur_beam);
    free(next_cur_beam);
    free(next_eval);
    free(sort_buf);
    free(sort_scratch);
    free(kept_eval_idx);
    free(parent_counts);
    free(parent_offsets);
    free(parent_cmds);
    free(bucket_table);

    if (cfg->snap_zero_frac && out_result->num_tics >= 2) {
        Sim_PolishZeroFracLock(
            map,
            start_state,
            cfg,
            out_result->cmds,
            out_result->num_tics,
            &out_result->best_state,
            &out_result->states_evaluated
        );
    }
}

static inline uint64_t Wr_PackPolishRank(int32_t f0, int32_t s0, int32_t tu0, int32_t f1, int32_t s1, int32_t tu1, int32_t f2, int32_t s2, int32_t tu2) {
    uint64_t r = 0;
    r = (r << 8) | (uint8_t)(f0 + 128);
    r = (r << 8) | (uint8_t)(s0 + 128);
    r = (r << 8) | (uint8_t)(tu0 + 128);
    r = (r << 8) | (uint8_t)(f1 + 128);
    r = (r << 8) | (uint8_t)(s1 + 128);
    r = (r << 8) | (uint8_t)(tu1 + 128);
    r = (r << 6) | (uint8_t)((f2 + 128) & 0x3F);
    r = (r << 5) | (uint8_t)((s2 + 128) & 0x1F);
    r = (r << 5) | (uint8_t)((tu2 + 128) & 0x1F);
    return r;
}

int32_t Sim_PolishZeroFracLock(
    const SimMapSnapshot* map,
    const SimPlayerState* start_state,
    const SimSearchConfig* cfg,
    SimTicCmd* io_cmds,
    int32_t num_tics,
    SimPlayerState* out_best_state,
    uint64_t* out_states_evaluated
) {
    if (!map || !start_state || !cfg || !io_cmds || num_tics < 2) return 0;

    int active_threads = Wr_ResolveNumThreads(cfg->num_threads);
    int32_t runMax    = cfg->stroller_mode ? 25 : ((cfg->max_run > 127) ? 127 : cfg->max_run);
    int32_t runMin    = cfg->no_backpedal  ? 0  : -runMax;
    int32_t strafeMax = cfg->stroller_mode ? 0  : ((cfg->max_strafe > 127) ? 127 : cfg->max_strafe);
    int32_t strafeMin = -strafeMax;
    int32_t turnMin   = (cfg->min_turn < -128 || cfg->min_turn >= cfg->max_turn) ? -128 : cfg->min_turn;
    int32_t turnMax   = (cfg->max_turn >  127 || cfg->max_turn <= cfg->min_turn) ?  127 : cfg->max_turn;

    int32_t polished     = 0;
    int64_t best_2t_mom  = -1;

    /* pass 1: bruteforce last 2 tics with autorange 5 */
    {
        int32_t start_t = num_tics - 2;
        SimPlayerState base_st = *start_state;
        for (int32_t i = 0; i < start_t; ++i) {
            Sim_StepTic(map, &base_st, io_cmds[i]);
        }

        int32_t r0_lo, r0_hi, s0_lo, s0_hi, t0_lo, t0_hi;
        int32_t r1_lo, r1_hi, s1_lo, s1_hi, t1_lo, t1_hi;

        Wr_CalcAutoRange(io_cmds[start_t].forwardmove,        5, runMin,    runMax,    &r0_lo, &r0_hi);
        Wr_CalcAutoRange(io_cmds[start_t].sidemove,           5, strafeMin, strafeMax, &s0_lo, &s0_hi);
        Wr_CalcAutoRange(io_cmds[start_t].angleturn >> 8,     5, turnMin,   turnMax,   &t0_lo, &t0_hi);

        Wr_CalcAutoRange(io_cmds[start_t + 1].forwardmove,    5, runMin,    runMax,    &r1_lo, &r1_hi);
        Wr_CalcAutoRange(io_cmds[start_t + 1].sidemove,       5, strafeMin, strafeMax, &s1_lo, &s1_hi);
        Wr_CalcAutoRange(io_cmds[start_t + 1].angleturn >> 8, 5, turnMin,   turnMax,   &t1_lo, &t1_hi);

        int64_t global_best_mom   = -1;
        uint64_t global_best_rank = UINT64_MAX;
        uint64_t polish_evals     = 0;
        SimTicCmd global_c0       = io_cmds[start_t];
        SimTicCmd global_c1       = io_cmds[start_t + 1];
        SimPlayerState global_st  = *start_state;

        #pragma omp parallel num_threads(active_threads) reduction(+:polish_evals)
        {
            int64_t local_best_mom   = -1;
            uint64_t local_best_rank = UINT64_MAX;
            SimTicCmd local_c0       = global_c0;
            SimTicCmd local_c1       = global_c1;
            SimPlayerState local_st  = global_st;

            #pragma omp for collapse(2) schedule(dynamic, 1)
            for (int32_t f0 = r0_lo; f0 <= r0_hi; ++f0) {
                for (int32_t s0 = s0_lo; s0 <= s0_hi; ++s0) {
                    for (int32_t tu0 = t0_lo; tu0 <= t0_hi; ++tu0) {
                        SimTicCmd c0;
                        c0.forwardmove = (int8_t)f0;
                        c0.sidemove    = (int8_t)s0;
                        c0.angleturn   = (int16_t)(tu0 << 8);
                        c0.buttons     = io_cmds[start_t].buttons;

                        SimPlayerState st0 = base_st;
                        Sim_StepTic(map, &st0, c0);

                        for (int32_t f1 = r1_lo; f1 <= r1_hi; ++f1) {
                            for (int32_t s1 = s1_lo; s1 <= s1_hi; ++s1) {
                                for (int32_t tu1 = t1_lo; tu1 <= t1_hi; ++tu1) {
                                    SimTicCmd c1;
                                    c1.forwardmove = (int8_t)f1;
                                    c1.sidemove    = (int8_t)s1;
                                    c1.angleturn   = (int16_t)(tu1 << 8);
                                    c1.buttons     = io_cmds[start_t + 1].buttons;

                                    SimPlayerState st1 = st0;
                                    Sim_StepTic(map, &st1, c1);
                                    polish_evals++;

                                    int64_t m = Wr_EvalZeroFracLockMom(&st1, cfg->zero_frac_axis);
                                    if (m >= 0) {
                                        uint64_t rank = Wr_PackPolishRank(f0, s0, tu0, f1, s1, tu1, 0, 0, 0);
                                        if (m > local_best_mom || (m == local_best_mom && rank < local_best_rank)) {
                                            local_best_mom  = m;
                                            local_best_rank = rank;
                                            local_c0        = c0;
                                            local_c1        = c1;
                                            local_st        = st1;
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            if (local_best_mom >= 0) {
                #pragma omp critical
                {
                    if (local_best_mom > global_best_mom ||
                        (local_best_mom == global_best_mom && local_best_rank < global_best_rank)) {
                        global_best_mom  = local_best_mom;
                        global_best_rank = local_best_rank;
                        global_c0        = local_c0;
                        global_c1        = local_c1;
                        global_st        = local_st;
                    }
                }
            }
        }

        if (out_states_evaluated) *out_states_evaluated += polish_evals;

        if (global_best_mom >= 0) {
            best_2t_mom          = global_best_mom;
            io_cmds[start_t]     = global_c0;
            io_cmds[start_t + 1] = global_c1;
            if (out_best_state) *out_best_state = global_st;
            polished = 1;
        }
    }

    /* pass 2: bruteforce last 3 tics with autorange 3 and pick overall max perpendicular momentum between pass 1 and 2 */
    if (num_tics >= 3) {
        int32_t start_t = num_tics - 3;
        SimPlayerState base_st = *start_state;
        for (int32_t i = 0; i < start_t; ++i) {
            Sim_StepTic(map, &base_st, io_cmds[i]);
        }

        int32_t r0_lo, r0_hi, s0_lo, s0_hi, t0_lo, t0_hi;
        int32_t r1_lo, r1_hi, s1_lo, s1_hi, t1_lo, t1_hi;
        int32_t r2_lo, r2_hi, s2_lo, s2_hi, t2_lo, t2_hi;

        Wr_CalcAutoRange(io_cmds[start_t].forwardmove,        3, runMin,    runMax,    &r0_lo, &r0_hi);
        Wr_CalcAutoRange(io_cmds[start_t].sidemove,           3, strafeMin, strafeMax, &s0_lo, &s0_hi);
        Wr_CalcAutoRange(io_cmds[start_t].angleturn >> 8,     3, turnMin,   turnMax,   &t0_lo, &t0_hi);

        Wr_CalcAutoRange(io_cmds[start_t + 1].forwardmove,    3, runMin,    runMax,    &r1_lo, &r1_hi);
        Wr_CalcAutoRange(io_cmds[start_t + 1].sidemove,       3, strafeMin, strafeMax, &s1_lo, &s1_hi);
        Wr_CalcAutoRange(io_cmds[start_t + 1].angleturn >> 8, 3, turnMin,   turnMax,   &t1_lo, &t1_hi);

        Wr_CalcAutoRange(io_cmds[start_t + 2].forwardmove,    3, runMin,    runMax,    &r2_lo, &r2_hi);
        Wr_CalcAutoRange(io_cmds[start_t + 2].sidemove,       3, strafeMin, strafeMax, &s2_lo, &s2_hi);
        Wr_CalcAutoRange(io_cmds[start_t + 2].angleturn >> 8, 3, turnMin,   turnMax,   &t2_lo, &t2_hi);

        int64_t global_best_mom   = -1;
        uint64_t global_best_rank = UINT64_MAX;
        uint64_t polish_evals     = 0;
        SimTicCmd global_c0       = io_cmds[start_t];
        SimTicCmd global_c1       = io_cmds[start_t + 1];
        SimTicCmd global_c2       = io_cmds[start_t + 2];
        SimPlayerState global_st  = *start_state;

        #pragma omp parallel num_threads(active_threads) reduction(+:polish_evals)
        {
            int64_t local_best_mom   = -1;
            uint64_t local_best_rank = UINT64_MAX;
            SimTicCmd local_c0       = global_c0;
            SimTicCmd local_c1       = global_c1;
            SimTicCmd local_c2       = global_c2;
            SimPlayerState local_st  = global_st;

            #pragma omp for collapse(2) schedule(dynamic, 1)
            for (int32_t f0 = r0_lo; f0 <= r0_hi; ++f0) {
                for (int32_t s0 = s0_lo; s0 <= s0_hi; ++s0) {
                    for (int32_t tu0 = t0_lo; tu0 <= t0_hi; ++tu0) {
                        SimTicCmd c0;
                        c0.forwardmove = (int8_t)f0;
                        c0.sidemove    = (int8_t)s0;
                        c0.angleturn   = (int16_t)(tu0 << 8);
                        c0.buttons     = io_cmds[start_t].buttons;

                        SimPlayerState st0 = base_st;
                        Sim_StepTic(map, &st0, c0);

                        for (int32_t f1 = r1_lo; f1 <= r1_hi; ++f1) {
                            for (int32_t s1 = s1_lo; s1 <= s1_hi; ++s1) {
                                for (int32_t tu1 = t1_lo; tu1 <= t1_hi; ++tu1) {
                                    SimTicCmd c1;
                                    c1.forwardmove = (int8_t)f1;
                                    c1.sidemove    = (int8_t)s1;
                                    c1.angleturn   = (int16_t)(tu1 << 8);
                                    c1.buttons     = io_cmds[start_t + 1].buttons;

                                    SimPlayerState st1 = st0;
                                    Sim_StepTic(map, &st1, c1);

                                    for (int32_t f2 = r2_lo; f2 <= r2_hi; ++f2) {
                                        for (int32_t s2 = s2_lo; s2 <= s2_hi; ++s2) {
                                            for (int32_t tu2 = t2_lo; tu2 <= t2_hi; ++tu2) {
                                                SimTicCmd c2;
                                                c2.forwardmove = (int8_t)f2;
                                                c2.sidemove    = (int8_t)s2;
                                                c2.angleturn   = (int16_t)(tu2 << 8);
                                                c2.buttons     = io_cmds[start_t + 2].buttons;

                                                SimPlayerState st2 = st1;
                                                Sim_StepTic(map, &st2, c2);
                                                polish_evals++;

                                                int64_t m = Wr_EvalZeroFracLockMom(&st2, cfg->zero_frac_axis);
                                                if (m >= 0) {
                                                    uint64_t rank = Wr_PackPolishRank(f0, s0, tu0, f1, s1, tu1, f2, s2, tu2);
                                                    if (m > local_best_mom || (m == local_best_mom && rank < local_best_rank)) {
                                                        local_best_mom  = m;
                                                        local_best_rank = rank;
                                                        local_c0        = c0;
                                                        local_c1        = c1;
                                                        local_c2        = c2;
                                                        local_st        = st2;
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }

            if (local_best_mom >= 0) {
                #pragma omp critical
                {
                    if (local_best_mom > global_best_mom ||
                        (local_best_mom == global_best_mom && local_best_rank < global_best_rank)) {
                        global_best_mom  = local_best_mom;
                        global_best_rank = local_best_rank;
                        global_c0        = local_c0;
                        global_c1        = local_c1;
                        global_c2        = local_c2;
                        global_st        = local_st;
                    }
                }
            }
        }

        if (out_states_evaluated) *out_states_evaluated += polish_evals;

        if (global_best_mom > best_2t_mom) {
            io_cmds[start_t]     = global_c0;
            io_cmds[start_t + 1] = global_c1;
            io_cmds[start_t + 2] = global_c2;
            if (out_best_state) *out_best_state = global_st;
            polished = 2;
        }
    }

    return polished;
}

static inline int Fm_EvalOp(double lhs, int32_t op, double rhs) {
    switch (op) {
        case 0: return fabs(lhs - rhs) < 1e-6;
        case 1: return fabs(lhs - rhs) >= 1e-6;
        case 2: return lhs >= rhs;
        case 3: return lhs > rhs;
        case 4: return lhs <= rhs;
        case 5: return lhs < rhs;
        default: return 1;
    }
}

static inline double Fm_ConvertAngle(uint32_t bam_angle, int32_t angle_type) {
    switch (angle_type) {
        case 0: return (double)(uint16_t)(bam_angle >> 16);
        case 1: return (double)(uint16_t)(bam_angle >> 19);
        case 2: return (double)(uint16_t)(((uint64_t)bam_angle * 360ULL) >> 32);
        case 3:
        default: return (double)(uint16_t)(bam_angle >> 24);
    }
}

#if defined(__AVX2__)
static inline __m256d Fm_EvalLaneMaskAVX2(__m256d v_fv, int32_t op, double rhs) {
    __m256d v_rhs = _mm256_set1_pd(rhs);
    switch (op) {
        case 0: {
            __m256d diff = _mm256_andnot_pd(_mm256_set1_pd(-0.0), _mm256_sub_pd(v_fv, v_rhs));
            return _mm256_cmp_pd(diff, _mm256_set1_pd(1e-6), _CMP_LT_OQ);
        }
        case 1: {
            __m256d diff = _mm256_andnot_pd(_mm256_set1_pd(-0.0), _mm256_sub_pd(v_fv, v_rhs));
            return _mm256_cmp_pd(diff, _mm256_set1_pd(1e-6), _CMP_GE_OQ);
        }
        case 2: return _mm256_cmp_pd(v_fv, v_rhs, _CMP_GE_OQ);
        case 3: return _mm256_cmp_pd(v_fv, v_rhs, _CMP_GT_OQ);
        case 4: return _mm256_cmp_pd(v_fv, v_rhs, _CMP_LE_OQ);
        case 5: return _mm256_cmp_pd(v_fv, v_rhs, _CMP_LT_OQ);
        default: return _mm256_castsi256_pd(_mm256_set1_epi64x(-1LL));
    }
}
#elif defined(__SSE2__)
static inline __m128d Fm_EvalLaneMaskSSE2(__m128d v_fv, int32_t op, double rhs) {
    __m128d v_rhs = _mm_set1_pd(rhs);
    switch (op) {
        case 0: {
            __m128d diff = _mm_andnot_pd(_mm_set1_pd(-0.0), _mm_sub_pd(v_fv, v_rhs));
            return _mm_cmplt_pd(diff, _mm_set1_pd(1e-6));
        }
        case 1: {
            __m128d diff = _mm_andnot_pd(_mm_set1_pd(-0.0), _mm_sub_pd(v_fv, v_rhs));
            return _mm_cmpge_pd(diff, _mm_set1_pd(1e-6));
        }
        case 2: return _mm_cmpge_pd(v_fv, v_rhs);
        case 3: return _mm_cmpgt_pd(v_fv, v_rhs);
        case 4: return _mm_cmple_pd(v_fv, v_rhs);
        case 5: return _mm_cmplt_pd(v_fv, v_rhs);
        default: return _mm_castsi128_pd(_mm_set1_epi32(-1));
    }
}
#endif

void Sim_FastMoveBruteForce(
    const SimMapSnapshot* map,
    const SimPlayerState* start_state,
    const SimTicCmd* base_cmds,
    const SimFastMoveConfig* cfg,
    SimFastMoveResult* out_res
) {
    memset(out_res, 0, sizeof(*out_res));
    if (!map || !start_state || !base_cmds || !cfg || cfg->depth <= 0 || cfg->depth > 512) {
        return;
    }

    int32_t num_axes = cfg->num_axes;
    if (num_axes <= 0 || num_axes > 32) return;

    int32_t first_off = cfg->axes[0].frame_offset;
    if (first_off < 0) first_off = 0;
    if (first_off >= cfg->depth) first_off = cfg->depth - 1;

    SimPlayerState pre_state = *start_state;
    for (int32_t f = 0; f < first_off; ++f) {
        Sim_StepTic(map, &pre_state, base_cmds[f]);
    }

    SimTicCmd* axis_cmds[32];
    uint64_t   axis_counts[32];
    uint64_t   total_combos = 1;

    for (int32_t m = 0; m < num_axes; ++m) {
        const SimFastMoveAxis* ax = &cfg->axes[m];
        int stepR = (ax->run_start <= ax->run_end) ? 1 : -1;
        int stepS = (ax->strafe_start <= ax->strafe_end) ? 1 : -1;
        int stepT = (ax->turn_start <= ax->turn_end) ? 1 : -1;

        uint64_t cR = (uint64_t)(abs(ax->run_end - ax->run_start) + 1);
        uint64_t cS = (uint64_t)(abs(ax->strafe_end - ax->strafe_start) + 1);
        uint64_t cT = (uint64_t)(abs(ax->turn_end - ax->turn_start) + 1);
        uint64_t n  = cR * cS * cT;

        axis_cmds[m] = (SimTicCmd*)malloc((size_t)n * sizeof(SimTicCmd));
        if (!axis_cmds[m]) {
            for (int32_t k = 0; k < m; ++k) free(axis_cmds[k]);
            return;
        }

        uint64_t pos = 0;
        for (int tu = ax->turn_start; ; tu += stepT) {
            int16_t ang = cfg->is_longtics ? (int16_t)tu : (int16_t)(tu << 8);
            for (int r = ax->run_start; ; r += stepR) {
                for (int s = ax->strafe_start; ; s += stepS) {
                    axis_cmds[m][pos].forwardmove = (int8_t)r;
                    axis_cmds[m][pos].sidemove    = (int8_t)s;
                    axis_cmds[m][pos].angleturn   = ang;
                    axis_cmds[m][pos].buttons     = ax->buttons;
                    pos++;
                    if (s == ax->strafe_end) break;
                }
                if (r == ax->run_end) break;
            }
            if (tu == ax->turn_end) break;
        }

        axis_counts[m] = pos;
        if (total_combos > UINT64_MAX / pos) {
            for (int32_t k = 0; k <= m; ++k) free(axis_cmds[k]);
            return;
        }
        total_combos *= pos;
    }

    out_res->evaluated_combos = total_combos;

    const SimFastMoveCheck* opt_chk = NULL;
    int opt_field_idx = -1;
    const SimFastMoveCheck* all_chks[7] = {
        &cfg->speed, &cfg->x_pos, &cfg->y_pos, &cfg->z_pos,
        &cfg->x_mom, &cfg->y_mom, &cfg->angle
    };
    for (int i = 0; i < 7; ++i) {
        if (all_chks[i]->active && (all_chks[i]->op == 6 || all_chks[i]->op == 7 || all_chks[i]->op == 8)) {
            opt_chk = all_chks[i];
            opt_field_idx = i;
            break;
        }
    }
    const int is_opt = (opt_chk != NULL);
    const int need_angle = cfg->angle.active;

    int32_t fix_thresh[7] = {0};
    for (int c = 1; c <= 5; ++c) {
        if (all_chks[c]->active && all_chks[c]->op < 6) {
            fix_thresh[c] = (int32_t)llround(all_chks[c]->val * 65536.0);
        }
    }

    SimFastMoveCheck spd_sq_chk = cfg->speed;
    if (spd_sq_chk.active && spd_sq_chk.op < 6) {
        if (spd_sq_chk.val < 0.0) {
            if (spd_sq_chk.op == 0 || spd_sq_chk.op == 4 || spd_sq_chk.op == 5) spd_sq_chk.val = -1.0;
            else spd_sq_chk.active = 0;
        } else if (spd_sq_chk.op == 0 || spd_sq_chk.op == 1) {
            spd_sq_chk.active = 0;
        } else {
            spd_sq_chk.val = spd_sq_chk.val * spd_sq_chk.val;
        }
    }

    const int32_t m_last = num_axes - 1;
    const SimFastMoveAxis* last_ax = &cfg->axes[m_last];
    const uint64_t last_cR = (uint64_t)(abs(last_ax->run_end - last_ax->run_start) + 1);
    const uint64_t last_cS = (uint64_t)(abs(last_ax->strafe_end - last_ax->strafe_start) + 1);
    const uint64_t last_cT = (uint64_t)(abs(last_ax->turn_end - last_ax->turn_start) + 1);
    const uint64_t last_rs_n = last_cR * last_cS;

    const uint64_t inner_n = axis_counts[m_last];
    const uint64_t outer_n = total_combos / inner_n;
    const SimTicCmd* inner_cmds = axis_cmds[m_last];
    const int32_t inner_off = cfg->axes[m_last].frame_offset;
    const int32_t tail_tics = (cfg->depth - 1) - inner_off;
    const int32_t rem_tics  = tail_tics + 1;
    const int32_t max_reach = rem_tics * (105 * SIM_FRACUNIT) + SIM_FRACUNIT;
    const int32_t local_radius = (96 + 36 * (tail_tics > 0 ? tail_tics : 0)) * SIM_FRACUNIT;

    const int active_threads = Wr_ResolveNumThreads(cfg->num_threads);

    int global_found = 0;
    double global_best_score = (opt_chk && opt_chk->op == 6) ? INFINITY : -INFINITY;
    double global_best_val = 0.0;
    uint64_t global_best_idx = UINT64_MAX;
    SimTicCmd global_best_seq[512];

    #pragma omp parallel num_threads(active_threads)
    {
        int local_found = 0;
        double local_best_score = (opt_chk && opt_chk->op == 6) ? INFINITY : -INFINITY;
        double local_best_val = 0.0;
        uint64_t local_best_idx = UINT64_MAX;
        SimTicCmd local_best_seq[512];
        SimTicCmd seq[512];
        memcpy(seq, base_cmds, (size_t)cfg->depth * sizeof(SimTicCmd));

        uint64_t cached_idx[32];
        SimPlayerState cached_st[32];
        for (int32_t m = 0; m < 32; ++m) cached_idx[m] = UINT64_MAX;

        SimSolidThing local_things[128];

        #pragma omp for schedule(dynamic, 8)
        for (int64_t o_idx = 0; o_idx < (int64_t)outer_n; ++o_idx) {
            const uint64_t base_global_idx = (uint64_t)o_idx * inner_n;

            if (!is_opt) {
                uint64_t cur_best_idx;
                #pragma omp atomic read
                cur_best_idx = global_best_idx;
                if (base_global_idx >= cur_best_idx) continue;
            }

            uint64_t cur_idx[32];
            uint64_t rem = (uint64_t)o_idx;
            for (int32_t m = m_last - 1; m >= 0; --m) {
                cur_idx[m] = rem % axis_counts[m];
                rem /= axis_counts[m];
            }

            int32_t valid_m = 0;
            while (valid_m < m_last && cached_idx[valid_m] == cur_idx[valid_m]) {
                valid_m++;
            }

            SimPlayerState prefix_st = (valid_m > 0) ? cached_st[valid_m - 1] : pre_state;
            for (int32_t m = valid_m; m < m_last; ++m) {
                int32_t off = cfg->axes[m].frame_offset;
                int32_t next_off = cfg->axes[m + 1].frame_offset;
                seq[off] = axis_cmds[m][cur_idx[m]];
                for (int32_t f = off; f < next_off; ++f) {
                    Sim_StepTic(map, &prefix_st, seq[f]);
                }
                cached_idx[m] = cur_idx[m];
                cached_st[m]  = prefix_st;
            }

            /* physical reachability prune (105 u/tic max diagonal wallrun displacement) */
            if (cfg->x_pos.active && cfg->x_pos.op < 6) {
                int32_t tx = fix_thresh[1];
                if ((cfg->x_pos.op == 0 && Wr_Abs(prefix_st.x - tx) > max_reach) ||
                    ((cfg->x_pos.op == 2 || cfg->x_pos.op == 3) && prefix_st.x + max_reach < tx) ||
                    ((cfg->x_pos.op == 4 || cfg->x_pos.op == 5) && prefix_st.x - max_reach > tx)) {
                    continue;
                }
            }
            if (cfg->y_pos.active && cfg->y_pos.op < 6) {
                int32_t ty = fix_thresh[2];
                if ((cfg->y_pos.op == 0 && Wr_Abs(prefix_st.y - ty) > max_reach) ||
                    ((cfg->y_pos.op == 2 || cfg->y_pos.op == 3) && prefix_st.y + max_reach < ty) ||
                    ((cfg->y_pos.op == 4 || cfg->y_pos.op == 5) && prefix_st.y - max_reach > ty)) {
                    continue;
                }
            }

            SimMapSnapshot local_map = *map;
            int32_t n_loc_things = 0;
            for (int32_t ti = 0; ti < map->num_things && n_loc_things < 128; ++ti) {
                if (Wr_Abs(map->things[ti].x - prefix_st.x) <= local_radius &&
                    Wr_Abs(map->things[ti].y - prefix_st.y) <= local_radius) {
                    local_things[n_loc_things++] = map->things[ti];
                }
            }
            local_map.things     = local_things;
            local_map.num_things = n_loc_things;

            /* airborne invariance: when z > floorz, forwardmove/sidemove have zero effect on Sim_MovePlayer */
            if (prefix_st.z > prefix_st.floorz && !prefix_st.justattacked && !prefix_st.reactiontime && last_rs_n > 1) {
                for (uint64_t ti = 0; ti < last_cT; ++ti) {
                    const uint64_t i = ti * last_rs_n;
                    const uint64_t gidx = base_global_idx + i;
                    if (!is_opt) {
                        uint64_t cur_best_idx;
                        #pragma omp atomic read
                        cur_best_idx = global_best_idx;
                        if (gidx >= cur_best_idx) break;
                    }

                    SimPlayerState st = prefix_st;
                    Sim_StepTicInline(&local_map, &st, inner_cmds[i]);
                    for (int32_t f = inner_off + 1; f < cfg->depth; ++f) {
                        Sim_StepTicInline(&local_map, &st, seq[f]);
                    }

                    double px  = (double)st.x * (1.0 / 65536.0);
                    double py  = (double)st.y * (1.0 / 65536.0);
                    double pz  = (double)st.z * (1.0 / 65536.0);
                    double vx  = (double)st.momx * (1.0 / 65536.0);
                    double vy  = (double)st.momy * (1.0 / 65536.0);
                    double spd = sqrt(vx * vx + vy * vy);
                    double ang = need_angle ? Fm_ConvertAngle(st.angle, cfg->angle_type) : 0.0;

                    const double field_vals[7] = { spd, px, py, pz, vx, vy, ang };
                    int ok = 1;
                    double score = spd;
                    double raw_metric = spd;

                    for (int c = 0; c < 7; ++c) {
                        const SimFastMoveCheck* chk = all_chks[c];
                        if (!chk->active) continue;
                        double fv = field_vals[c];
                        if (chk->op == 6) { score = -fv; raw_metric = fv; }
                        else if (chk->op == 7) { score = fv; raw_metric = fv; }
                        else if (chk->op == 8) { score = -fabs(fv - chk->val); raw_metric = fv; }
                        else if (!Fm_EvalOp(fv, chk->op, chk->val)) { ok = 0; break; }
                    }

                    if (ok) {
                        int better = !local_found || (is_opt
                            ? ((score > local_best_score) || (score == local_best_score && gidx < local_best_idx))
                            : (gidx < local_best_idx));
                        if (better) {
                            local_found = 1;
                            local_best_score = score;
                            local_best_val = raw_metric;
                            local_best_idx = gidx;
                            seq[inner_off] = inner_cmds[i];
                            memcpy(local_best_seq, seq, (size_t)cfg->depth * sizeof(SimTicCmd));
                            if (!is_opt) {
                                #pragma omp critical
                                { if (gidx < global_best_idx) global_best_idx = gidx; }
                                break;
                            }
                        }
                    }
                }
                continue;
            }

            uint64_t i = 0;

#if defined(__AVX2__)
            const __m256d v_inv65536 = _mm256_set1_pd(1.0 / 65536.0);
            const __m256d v_all_ones = _mm256_castsi256_pd(_mm256_set1_epi64x(-1LL));

            for (; i + 8 <= inner_n; i += 8) {
                const uint64_t batch_gidx = base_global_idx + i;
                if (!is_opt) {
                    uint64_t cur_best_idx;
                    #pragma omp atomic read
                    cur_best_idx = global_best_idx;
                    if (batch_gidx >= cur_best_idx) break;
                }

                int32_t ix[8], iy[8], iz[8], ivx[8], ivy[8];
                double b_ang[8];

                for (int lane = 0; lane < 8; ++lane) {
                    SimPlayerState st = prefix_st;
                    Sim_StepTicInline(&local_map, &st, inner_cmds[i + (uint64_t)lane]);
                    for (int32_t f = inner_off + 1; f < cfg->depth; ++f) {
                        Sim_StepTicInline(&local_map, &st, seq[f]);
                    }
                    ix[lane]    = st.x;
                    iy[lane]    = st.y;
                    iz[lane]    = st.z;
                    ivx[lane]   = st.momx;
                    ivy[lane]   = st.momy;
                    b_ang[lane] = need_angle ? Fm_ConvertAngle(st.angle, cfg->angle_type) : 0.0;
                }

                __m256i imask = _mm256_set1_epi32(-1);
                const int32_t* i_ptrs[5] = { ix, iy, iz, ivx, ivy };
                for (int c = 1; c <= 5; ++c) {
                    const SimFastMoveCheck* chk = all_chks[c];
                    if (!chk->active || chk->op >= 6) continue;
                    __m256i v_val = _mm256_loadu_si256((const __m256i*)i_ptrs[c - 1]);
                    __m256i v_thr = _mm256_set1_epi32(fix_thresh[c]);
                    __m256i cmp;
                    switch (chk->op) {
                        case 0: cmp = _mm256_cmpeq_epi32(v_val, v_thr); break;
                        case 1: cmp = _mm256_xor_si256(_mm256_cmpeq_epi32(v_val, v_thr), _mm256_set1_epi32(-1)); break;
                        case 2: cmp = _mm256_xor_si256(_mm256_cmpgt_epi32(v_thr, v_val), _mm256_set1_epi32(-1)); break;
                        case 3: cmp = _mm256_cmpgt_epi32(v_val, v_thr); break;
                        case 4: cmp = _mm256_xor_si256(_mm256_cmpgt_epi32(v_val, v_thr), _mm256_set1_epi32(-1)); break;
                        case 5: cmp = _mm256_cmpgt_epi32(v_thr, v_val); break;
                        default: cmp = _mm256_set1_epi32(-1); break;
                    }
                    imask = _mm256_and_si256(imask, cmp);
                }

                int int_pass_mask = _mm256_movemask_ps(_mm256_castsi256_ps(imask));
                if (!int_pass_mask) continue;

                __m256d b_vx0 = _mm256_mul_pd(_mm256_cvtepi32_pd(_mm_loadu_si128((const __m128i*)&ivx[0])), v_inv65536);
                __m256d b_vx1 = _mm256_mul_pd(_mm256_cvtepi32_pd(_mm_loadu_si128((const __m128i*)&ivx[4])), v_inv65536);
                __m256d b_vy0 = _mm256_mul_pd(_mm256_cvtepi32_pd(_mm_loadu_si128((const __m128i*)&ivy[0])), v_inv65536);
                __m256d b_vy1 = _mm256_mul_pd(_mm256_cvtepi32_pd(_mm_loadu_si128((const __m128i*)&ivy[4])), v_inv65536);

                __m256d sq0 = _mm256_fmadd_pd(b_vx0, b_vx0, _mm256_mul_pd(b_vy0, b_vy0));
                __m256d sq1 = _mm256_fmadd_pd(b_vx1, b_vx1, _mm256_mul_pd(b_vy1, b_vy1));

                __m256d m0 = v_all_ones;
                __m256d m1 = v_all_ones;

                if (spd_sq_chk.active) {
                    m0 = _mm256_and_pd(m0, Fm_EvalLaneMaskAVX2(sq0, spd_sq_chk.op, spd_sq_chk.val));
                    m1 = _mm256_and_pd(m1, Fm_EvalLaneMaskAVX2(sq1, spd_sq_chk.op, spd_sq_chk.val));
                }
                if (cfg->angle.active && cfg->angle.op < 6) {
                    m0 = _mm256_and_pd(m0, Fm_EvalLaneMaskAVX2(_mm256_loadu_pd(&b_ang[0]), cfg->angle.op, cfg->angle.val));
                    m1 = _mm256_and_pd(m1, Fm_EvalLaneMaskAVX2(_mm256_loadu_pd(&b_ang[4]), cfg->angle.op, cfg->angle.val));
                }

                int mask8 = int_pass_mask & (_mm256_movemask_pd(m0) | (_mm256_movemask_pd(m1) << 4));
                if (!mask8) continue;

                double b_sq[8];
                _mm256_storeu_pd(&b_sq[0], sq0);
                _mm256_storeu_pd(&b_sq[4], sq1);

                for (int lane = 0; lane < 8; ++lane) {
                    if (!(mask8 & (1 << lane))) continue;

                    const uint64_t gidx = batch_gidx + (uint64_t)lane;
                    double spd = sqrt(b_sq[lane]);
                    if (cfg->speed.active && (cfg->speed.op == 0 || cfg->speed.op == 1)) {
                        if (!Fm_EvalOp(spd, cfg->speed.op, cfg->speed.val)) continue;
                    }

                    double score = spd;
                    double raw_metric = spd;
                    if (opt_chk) {
                        const double fv[7] = {
                            spd,
                            (double)ix[lane] * (1.0 / 65536.0),
                            (double)iy[lane] * (1.0 / 65536.0),
                            (double)iz[lane] * (1.0 / 65536.0),
                            (double)ivx[lane] * (1.0 / 65536.0),
                            (double)ivy[lane] * (1.0 / 65536.0),
                            b_ang[lane]
                        };
                        raw_metric = fv[opt_field_idx];
                        if (opt_chk->op == 6) score = -raw_metric;
                        else if (opt_chk->op == 7) score = raw_metric;
                        else score = -fabs(raw_metric - opt_chk->val);
                    }

                    int better = !local_found || (is_opt
                        ? ((score > local_best_score) || (score == local_best_score && gidx < local_best_idx))
                        : (gidx < local_best_idx));

                    if (better) {
                        local_found = 1;
                        local_best_score = score;
                        local_best_val = raw_metric;
                        local_best_idx = gidx;
                        seq[inner_off] = inner_cmds[i + (uint64_t)lane];
                        memcpy(local_best_seq, seq, (size_t)cfg->depth * sizeof(SimTicCmd));
                        if (!is_opt) {
                            #pragma omp critical
                            { if (gidx < global_best_idx) global_best_idx = gidx; }
                            break;
                        }
                    }
                }
            }
#elif defined(__SSE2__)
            for (; i + 4 <= inner_n; i += 4) {
                const uint64_t batch_gidx = base_global_idx + i;
                if (!is_opt) {
                    uint64_t cur_best_idx;
                    #pragma omp atomic read
                    cur_best_idx = global_best_idx;
                    if (batch_gidx >= cur_best_idx) break;
                }

                double b_spd[4], b_px[4], b_py[4], b_pz[4], b_vx[4], b_vy[4], b_ang[4];

                for (int lane = 0; lane < 4; ++lane) {
                    SimPlayerState st = prefix_st;
                    Sim_StepTicInline(&local_map, &st, inner_cmds[i + (uint64_t)lane]);
                    for (int32_t f = inner_off + 1; f < cfg->depth; ++f) {
                        Sim_StepTicInline(&local_map, &st, seq[f]);
                    }
                    b_px[lane]  = (double)st.x * (1.0 / 65536.0);
                    b_py[lane]  = (double)st.y * (1.0 / 65536.0);
                    b_pz[lane]  = (double)st.z * (1.0 / 65536.0);
                    b_vx[lane]  = (double)st.momx * (1.0 / 65536.0);
                    b_vy[lane]  = (double)st.momy * (1.0 / 65536.0);
                    b_ang[lane] = need_angle ? Fm_ConvertAngle(st.angle, cfg->angle_type) : 0.0;
                }

                __m128d vx0 = _mm_loadu_pd(&b_vx[0]);
                __m128d vx1 = _mm_loadu_pd(&b_vx[2]);
                __m128d vy0 = _mm_loadu_pd(&b_vy[0]);
                __m128d vy1 = _mm_loadu_pd(&b_vy[2]);

                __m128d spd0 = _mm_sqrt_pd(_mm_add_pd(_mm_mul_pd(vx0, vx0), _mm_mul_pd(vy0, vy0)));
                __m128d spd1 = _mm_sqrt_pd(_mm_add_pd(_mm_mul_pd(vx1, vx1), _mm_mul_pd(vy1, vy1)));
                _mm_storeu_pd(&b_spd[0], spd0);
                _mm_storeu_pd(&b_spd[2], spd1);

                const double* field_ptrs[7] = { b_spd, b_px, b_py, b_pz, b_vx, b_vy, b_ang };
                __m128d m0 = _mm_castsi128_pd(_mm_set1_epi32(-1));
                __m128d m1 = m0;

                for (int c = 0; c < 7; ++c) {
                    const SimFastMoveCheck* chk = all_chks[c];
                    if (!chk->active || chk->op >= 6) continue;
                    m0 = _mm_and_pd(m0, Fm_EvalLaneMaskSSE2(_mm_loadu_pd(&field_ptrs[c][0]), chk->op, chk->val));
                    m1 = _mm_and_pd(m1, Fm_EvalLaneMaskSSE2(_mm_loadu_pd(&field_ptrs[c][2]), chk->op, chk->val));
                }

                int mask4 = _mm_movemask_pd(m0) | (_mm_movemask_pd(m1) << 2);
                if (!mask4) continue;

                for (int lane = 0; lane < 4; ++lane) {
                    if (!(mask4 & (1 << lane))) continue;

                    const uint64_t gidx = batch_gidx + (uint64_t)lane;
                    double score = b_spd[lane];
                    double raw_metric = score;
                    if (opt_chk) {
                        const double fv[7] = {
                            b_spd[lane], b_px[lane], b_py[lane], b_pz[lane],
                            b_vx[lane], b_vy[lane], b_ang[lane]
                        };
                        raw_metric = fv[opt_field_idx];
                        if (opt_chk->op == 6) score = -raw_metric;
                        else if (opt_chk->op == 7) score = raw_metric;
                        else score = -fabs(raw_metric - opt_chk->val);
                    }

                    int better = !local_found || (is_opt
                        ? ((score > local_best_score) || (score == local_best_score && gidx < local_best_idx))
                        : (gidx < local_best_idx));

                    if (better) {
                        local_found = 1;
                        local_best_score = score;
                        local_best_val = raw_metric;
                        local_best_idx = gidx;
                        seq[inner_off] = inner_cmds[i + (uint64_t)lane];
                        memcpy(local_best_seq, seq, (size_t)cfg->depth * sizeof(SimTicCmd));
                        if (!is_opt) {
                            #pragma omp critical
                            { if (gidx < global_best_idx) global_best_idx = gidx; }
                            break;
                        }
                    }
                }
            }
#endif

            for (; i < inner_n; ++i) {
                const uint64_t gidx = base_global_idx + i;
                if (!is_opt) {
                    uint64_t cur_best_idx;
                    #pragma omp atomic read
                    cur_best_idx = global_best_idx;
                    if (gidx >= cur_best_idx) break;
                }

                SimPlayerState st = prefix_st;
                Sim_StepTicInline(&local_map, &st, inner_cmds[i]);
                for (int32_t f = inner_off + 1; f < cfg->depth; ++f) {
                    Sim_StepTicInline(&local_map, &st, seq[f]);
                }

                double px  = (double)st.x * (1.0 / 65536.0);
                double py  = (double)st.y * (1.0 / 65536.0);
                double pz  = (double)st.z * (1.0 / 65536.0);
                double vx  = (double)st.momx * (1.0 / 65536.0);
                double vy  = (double)st.momy * (1.0 / 65536.0);
                double spd = sqrt(vx * vx + vy * vy);
                double ang = need_angle ? Fm_ConvertAngle(st.angle, cfg->angle_type) : 0.0;

                const double field_vals[7] = { spd, px, py, pz, vx, vy, ang };
                int ok = 1;
                double score = spd;
                double raw_metric = spd;

                for (int c = 0; c < 7; ++c) {
                    const SimFastMoveCheck* chk = all_chks[c];
                    if (!chk->active) continue;
                    double fv = field_vals[c];
                    if (chk->op == 6) { score = -fv; raw_metric = fv; }
                    else if (chk->op == 7) { score = fv; raw_metric = fv; }
                    else if (chk->op == 8) { score = -fabs(fv - chk->val); raw_metric = fv; }
                    else if (!Fm_EvalOp(fv, chk->op, chk->val)) { ok = 0; break; }
                }

                if (ok) {
                    int better = !local_found || (is_opt
                        ? ((score > local_best_score) || (score == local_best_score && gidx < local_best_idx))
                        : (gidx < local_best_idx));

                    if (better) {
                        local_found = 1;
                        local_best_score = score;
                        local_best_val = raw_metric;
                        local_best_idx = gidx;
                        seq[inner_off] = inner_cmds[i];
                        memcpy(local_best_seq, seq, (size_t)cfg->depth * sizeof(SimTicCmd));
                        if (!is_opt) {
                            #pragma omp critical
                            { if (gidx < global_best_idx) global_best_idx = gidx; }
                            break;
                        }
                    }
                }
            }
        }

        if (local_found) {
            #pragma omp critical
            {
                int better = !global_found;
                if (!better) {
                    if (is_opt) {
                        better = (local_best_score > global_best_score) ||
                                 (local_best_score == global_best_score && local_best_idx < global_best_idx);
                    } else {
                        better = (local_best_idx < global_best_idx);
                    }
                }
                if (better) {
                    global_found = 1;
                    global_best_score = local_best_score;
                    global_best_val = local_best_val;
                    global_best_idx = local_best_idx;
                    memcpy(global_best_seq, local_best_seq, (size_t)cfg->depth * sizeof(SimTicCmd));
                }
            }
        }
    }

    for (int32_t m = 0; m < num_axes; ++m) {
        free(axis_cmds[m]);
    }

    if (global_found) {
        out_res->found = 1;
        out_res->best_metric = global_best_val;
        memcpy(out_res->best_cmds, global_best_seq, (size_t)cfg->depth * sizeof(SimTicCmd));
    }
}
