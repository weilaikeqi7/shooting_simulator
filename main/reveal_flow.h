#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    REVEAL_MODE_STEP,
    REVEAL_MODE_LIGHT,
    REVEAL_MODE_SNIPER,
} reveal_mode_t;

typedef enum {
    REVEAL_PHASE_INACTIVE,
    REVEAL_PHASE_WAIT,
    REVEAL_PHASE_PROMPT,
    REVEAL_PHASE_COUNTDOWN,
    REVEAL_PHASE_IMAGE,
    REVEAL_PHASE_BLACK,
    REVEAL_PHASE_END,
    REVEAL_PHASE_RETURN,
} reveal_phase_t;

typedef enum {
    REVEAL_ASSET_NONE,
    REVEAL_ASSET_HALF,
    REVEAL_ASSET_CHEST,
    REVEAL_ASSET_HEAD,
    REVEAL_ASSET_PORTRAIT,
} reveal_asset_t;

typedef struct {
    reveal_phase_t phase;
    uint8_t stage;
    uint8_t appearance;
    uint8_t seconds;
    reveal_asset_t asset;
} reveal_frame_t;

typedef struct {
    reveal_mode_t mode;
    uint64_t start_ms;
    bool active;
    bool started;
} reveal_flow_t;

void reveal_flow_init(reveal_flow_t *flow, reveal_mode_t mode);
bool reveal_flow_start(reveal_flow_t *flow, uint64_t now_ms);
void reveal_flow_cancel(reveal_flow_t *flow);
reveal_frame_t reveal_flow_frame(const reveal_flow_t *flow, uint64_t now_ms);
