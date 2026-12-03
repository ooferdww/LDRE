#ifndef __SIM_WALLRUN_H__
#define __SIM_WALLRUN_H__

#include "sim_move.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SIM_MAX_NEARBY_WALLS    16
#define SIM_MAX_CANDIDATE_CMDS  2048
#define SIM_MAX_HORIZON_TICS    32

#define SIM_PRIOR_SPEED_BINS    4
#define SIM_PRIOR_SLIDE_BINS    3
#define SIM_PRIOR_ANGLE_BINS    4
#define SIM_PRIOR_MAX_THRUSTS   24

typedef struct {
    int8_t  fwd;
    int8_t  str;
    int32_t count;
} SimPriorThrustEntry;

typedef struct {
    int32_t sample_count;
    int32_t min_dspeed_q8;      /* empirical 10th-pct speed-drop floor (q8 units/tic) */
    int32_t mean_dspeed_q8;     /* mean speed delta (q8 units/tic) */
    int32_t return_4tic_q8;     /* discounted 4-tic future distance + speed return */
    int32_t return_8tic_q8;     /* discounted 8-tic future distance + speed return */
    int32_t flip_rate_q8;       /* empirical strafe-flip probability (0..256) */
    int32_t mean_abs_turn_q8;   /* mean |turn| magnitude in q8 units */
    SimPriorThrustEntry top_thrusts[SIM_PRIOR_MAX_THRUSTS];
    int32_t num_top_thrusts;
} SimPriorBin;

/* learned empirical feature bias weights (q8 normalized, 256 = 1.0x baseline) */
typedef struct {
    int32_t w_speed_q8;         /* primary momentum magnitude bias */
    int32_t w_dist_q8;          /* step distance / half-step arc bias */
    int32_t w_slide_q8;         /* active wall-slide count bias */
    int32_t w_chain_q8;         /* 2-tic consecutive wall-chain transition bias */
    int32_t w_halfstep_q8;      /* >15 u/t component momentum half-step bias */
    int32_t w_pivot_q8;         /* post-boost strafe-flip / angle-setup pivot bias */
    int32_t w_ret4_q8;          /* 4-tic discounted return bias */
    int32_t w_ret8_q8;          /* 8-tic discounted return bias */
} SimLearnedWeights;

typedef struct {
    int32_t trained_rows;
    int32_t files_loaded;
    SimLearnedWeights weights;
    /* 144-cell 2-tic transition table: [prev_speed][prev_slide][cur_slide][attack_angle] */
    SimPriorBin trans[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];
    /* 48-cell marginal fallback table: [prev_speed][cur_slide][attack_angle] */
    SimPriorBin bins[SIM_PRIOR_SPEED_BINS][SIM_PRIOR_SLIDE_BINS][SIM_PRIOR_ANGLE_BINS];
} SimTelemetryPrior;

typedef struct {
    int32_t  line_idx;
    uint32_t wall_angle;     /* bam angle along wall (v1 -> v2) */
    int32_t  d_perp;         /* signed distance from player aabb edge to wall (FRACUNIT) */
    int32_t  side;           /* P_PointOnLineSide(x, y, line) */
    uint8_t  is_cardinal;    /* 1 if horizontal or vertical */
    uint8_t  pad[3];
} SimNearbyWall;

typedef struct {
    /* optional goal target (set use_target = 0 for pure wallrun speed/arc buildup) */
    int32_t  use_target;
    int32_t  target_x;
    int32_t  target_y;

    /* search parameters */
    int32_t  horizon_tics;        /* 1..SIM_MAX_HORIZON_TICS */
    int32_t  beam_width;          /* max states kept per tic (e.g. 2048..8192 on cpu) */
    int32_t  setup_no_slide_tics; /* 0 = normal (pl03); n > 0 = forbid wall-slides on first n tics */
    int32_t  no_backpedal;        /* 1 = forbid fwd < 0 (eliminates mb50 camera flips, use sparingly though) */
    int32_t  max_run;             /* 50 for normal, 127 for turbo, 25 for stroller */
    int32_t  max_strafe;          /* 50 for normal, 127 for turbo, 0 for stroller */
    int32_t  min_turn;            /* -32 */
    int32_t  max_turn;            /* +32 */
    int32_t  stroller_mode;       /* 1 = enforce stroller (strafe=0, |run|<=25) */

    /* Scoring weights (fixed-point / float-free) */
    int32_t  weight_progress;     /* reward for arc distance / target progress */
    int32_t  weight_speed;        /* reward for tangential speed */
    int32_t  weight_wall_bonus;   /* bonus for active wall slides / .000000 */
    int32_t  weight_prior;        /* multiplier (0..100, default 100) for csv 4/8-tic return bonus */
    int32_t  snap_zero_frac;      /* 1 = post-search .000000 polish (last 2 tics rad 5, fallback last 3 tics rad 3) */
	int32_t  zero_frac_axis;      /* 0 = auto (X or Y), 1 = X axis only, 2 = Y axis only */
    int32_t  num_threads;         /* 0 = auto (all cpu cores), 1..32 = explicit openmp thread count */
    int32_t  subpixel_shift;      /* 10 = high (1x1, seems to be bad though), 12 = normal (4x4, always use this atm); 0 = auto-default (10) */

    /* Optional CSV-trained prior (NULL = use default prior) */
    const SimTelemetryPrior* prior;
} SimSearchConfig;

typedef struct {
    SimPlayerState end_state;
    SimTicCmd      cmds[SIM_MAX_HORIZON_TICS];
    int32_t        num_tics;
    int64_t        score;
} SimBeamBranch;

typedef struct {
    SimPlayerState best_state;
    SimTicCmd      cmds[SIM_MAX_HORIZON_TICS];
    int32_t        num_tics;
    int64_t        best_score;
    uint64_t       states_evaluated;
    uint64_t       candidates_generated;
    SimBeamBranch* out_branches;     /* caller-allocated array of size max_branches (optional) */
    int32_t        max_branches;
    int32_t        num_branches;
} SimSearchResult;

void Sim_InitDefaultPrior(SimTelemetryPrior* out_prior);
int32_t Sim_TrainPriorFromCSV(SimTelemetryPrior* prior, const char* csv_filepath);
int Sim_SavePrior(const SimTelemetryPrior* prior, const char* filepath);
int Sim_LoadPrior(SimTelemetryPrior* out_prior, const char* filepath);

int32_t Sim_DetectNearbyWalls(
    const SimMapSnapshot* map,
    const SimPlayerState* st,
    int32_t scan_radius,
    SimNearbyWall* out_walls,
    int32_t max_walls
);

int32_t Sim_GenerateCandidates(
    const SimMapSnapshot* map,
    const SimPlayerState* st,
    const SimSearchConfig* cfg,
    int32_t tic_idx,
    SimTicCmd* out_cmds,
    int32_t max_cmds
);

void Sim_WavefrontSearch(
    const SimMapSnapshot* map,
    const SimPlayerState* start_state,
    const SimSearchConfig* cfg,
    SimSearchResult* out_result
);

int32_t Sim_PolishZeroFracLock(
    const SimMapSnapshot* map,
    const SimPlayerState* start_state,
    const SimSearchConfig* cfg,
    SimTicCmd* io_cmds,
    int32_t num_tics,
    SimPlayerState* out_best_state,
    uint64_t* out_states_evaluated
);

typedef struct {
    int32_t frame_offset;
    int8_t  run_start, run_end;
    int8_t  strafe_start, strafe_end;
    int16_t turn_start, turn_end;
    uint8_t buttons;
} SimFastMoveAxis;

typedef struct {
    int32_t active;
    int32_t op;  /* 0:=, 1:!=, 2:>=, 3:>, 4:<=, 5:<, 6:min, 7:max, 8:acap */
    double  val;
} SimFastMoveCheck;

typedef struct {
    int32_t          depth;
    int32_t          is_longtics;
    int32_t          angle_type; /* 0: LT, 1: FA, 2: Deg, 3: BA */
	int32_t          num_threads; /* 0 = auto (all cpu cores), 1..32 = explicit openmp thread count */
    int32_t          num_axes;
    SimFastMoveAxis  axes[32];
    SimFastMoveCheck speed;
    SimFastMoveCheck x_pos;
    SimFastMoveCheck y_pos;
    SimFastMoveCheck z_pos;
    SimFastMoveCheck x_mom;
    SimFastMoveCheck y_mom;
    SimFastMoveCheck angle;
} SimFastMoveConfig;

typedef struct {
    int32_t   found;
    uint64_t  evaluated_combos;
    double    best_metric;
    SimTicCmd best_cmds[512];
} SimFastMoveResult;

void Sim_FastMoveBruteForce(
    const SimMapSnapshot* map,
    const SimPlayerState* start_state,
    const SimTicCmd* base_cmds,
    const SimFastMoveConfig* cfg,
    SimFastMoveResult* out_res
);

#ifdef __cplusplus
}
#endif

#endif /* __SIM_WALLRUN_H__ */
