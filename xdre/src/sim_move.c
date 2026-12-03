#include "sim_move.h"

void Sim_StepTic(const SimMapSnapshot* map, SimPlayerState* st, SimTicCmd cmd) {
    Sim_StepTicInline(map, st, cmd);
}