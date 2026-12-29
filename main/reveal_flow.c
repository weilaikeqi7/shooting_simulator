#include "reveal_flow.h"

#define SECOND_MS 1000U
#define END_MS (3U * SECOND_MS)

typedef struct {
    uint32_t prompt_ms;
    uint32_t countdown_ms;
    reveal_asset_t light_asset;
} reveal_stage_t;

static const reveal_stage_t stages[] = {
    { 0,                 30 * SECOND_MS, REVEAL_ASSET_HALF },
    { 3 * SECOND_MS,     20 * SECOND_MS, REVEAL_ASSET_CHEST },
    { 3 * SECOND_MS,     20 * SECOND_MS, REVEAL_ASSET_HEAD },
};

void reveal_flow_init(reveal_flow_t *flow, reveal_mode_t mode)
{
    *flow = (reveal_flow_t) { .mode = mode, .active = true };
}

bool reveal_flow_start(reveal_flow_t *flow, uint64_t now_ms)
{
    if (!flow->active || flow->started) {
        return false;
    }
    flow->started = true;
    flow->start_ms = now_ms;
    return true;
}

void reveal_flow_cancel(reveal_flow_t *flow)
{
    flow->active = false;
    flow->started = false;
}

static reveal_frame_t finish_frame(uint64_t elapsed_ms)
{
    return (reveal_frame_t) {
        .phase = elapsed_ms < END_MS ? REVEAL_PHASE_END : REVEAL_PHASE_RETURN,
    };
}

static reveal_frame_t sniper_frame(uint64_t elapsed_ms)
{
    const uint32_t interval_ms = 3 * SECOND_MS;
    if (elapsed_ms >= 7 * interval_ms) {
        return finish_frame(elapsed_ms - 7 * interval_ms);
    }

    uint8_t slot = elapsed_ms / interval_ms;
    bool visible = slot % 2 == 0;
    return (reveal_frame_t) {
        .phase = visible ? REVEAL_PHASE_IMAGE : REVEAL_PHASE_BLACK,
        .appearance = slot / 2 + 1,
        .asset = visible ? REVEAL_ASSET_PORTRAIT : REVEAL_ASSET_NONE,
    };
}

static reveal_frame_t staged_frame(reveal_mode_t mode, uint64_t elapsed_ms)
{
    const uint32_t interval_ms = 10 * SECOND_MS;
    for (uint8_t i = 0; i < sizeof(stages) / sizeof(stages[0]); i++) {
        const reveal_stage_t *stage = &stages[i];
        if (elapsed_ms < stage->prompt_ms) {
            return (reveal_frame_t) { .phase = REVEAL_PHASE_PROMPT, .stage = i };
        }
        elapsed_ms -= stage->prompt_ms;
        if (elapsed_ms < stage->countdown_ms) {
            return (reveal_frame_t) {
                .phase = REVEAL_PHASE_COUNTDOWN,
                .stage = i,
                .seconds = (stage->countdown_ms - elapsed_ms + SECOND_MS - 1) / SECOND_MS,
            };
        }
        elapsed_ms -= stage->countdown_ms;
        if (elapsed_ms < 5 * interval_ms) {
            uint8_t slot = elapsed_ms / interval_ms;
            bool visible = slot % 2 == 0;
            return (reveal_frame_t) {
                .phase = visible ? REVEAL_PHASE_IMAGE : REVEAL_PHASE_BLACK,
                .stage = i,
                .appearance = slot / 2 + 1,
                .asset = visible ? (mode == REVEAL_MODE_STEP ? REVEAL_ASSET_HALF : stage->light_asset)
                                 : REVEAL_ASSET_NONE,
            };
        }
        elapsed_ms -= 5 * interval_ms;
    }
    return finish_frame(elapsed_ms);
}

reveal_frame_t reveal_flow_frame(const reveal_flow_t *flow, uint64_t now_ms)
{
    if (!flow->active) {
        return (reveal_frame_t) { .phase = REVEAL_PHASE_INACTIVE };
    }
    if (!flow->started) {
        return (reveal_frame_t) { .phase = REVEAL_PHASE_WAIT };
    }

    uint64_t elapsed_ms = now_ms >= flow->start_ms ? now_ms - flow->start_ms : 0;
    if (flow->mode == REVEAL_MODE_SNIPER) {
        return sniper_frame(elapsed_ms);
    }
    return staged_frame(flow->mode, elapsed_ms);
}
