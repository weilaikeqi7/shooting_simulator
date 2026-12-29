#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "motion_score.h"

#define MOTION_MOVE_MS 4000U
#define MOTION_GAP_MS 4000U
#define MOTION_ROUND_MS (MOTION_PASS_COUNT * MOTION_MOVE_MS + (MOTION_PASS_COUNT - 1U) * MOTION_GAP_MS)

typedef enum {
    MOTION_MODE_TRAINING,
    MOTION_MODE_EXAM,
} motion_mode_t;

typedef enum {
    MOTION_PHASE_INACTIVE,
    MOTION_PHASE_WAIT,
    MOTION_PHASE_MOVING,
    MOTION_PHASE_PAUSED,
    MOTION_PHASE_GAP,
    MOTION_PHASE_FINISHED,
} motion_phase_t;

typedef enum {
    MOTION_ACTION_IGNORED,
    MOTION_ACTION_STARTED,
    MOTION_ACTION_PAUSED,
    MOTION_ACTION_RESUMED,
    MOTION_ACTION_EXAM_CONFIRM,
    MOTION_ACTION_RESTARTED,
} motion_action_t;

typedef struct {
    motion_phase_t phase;
    uint8_t pass;
    bool left_to_right;
    uint32_t move_ms;
    bool pause_used;
} motion_frame_t;

typedef struct {
    motion_mode_t mode;
    uint64_t ready_ms;
    uint64_t start_ms;
    uint64_t pause_start_ms;
    uint64_t total_pause_ms;
    uint64_t last_action_ms;
    uint8_t paused_passes;
    motion_training_score_t training_score;
    motion_exam_result_t exam_score;
    bool active;
    bool started;
    bool paused;
} motion_flow_t;

/* A LOOKBON report can repeat while a button is physically held. Some keys do
 * not send a release report, so a quiet gap also completes the held state. */
#define MOTION_CONFIRM_REPEAT_WINDOW_MS 120U
typedef struct {
    bool held;
    uint16_t source;
    uint64_t last_down_ms;
} motion_confirm_gate_t;

void motion_flow_init(motion_flow_t *flow, motion_mode_t mode, uint64_t now_ms);
void motion_flow_cancel(motion_flow_t *flow);
motion_frame_t motion_flow_frame(const motion_flow_t *flow, uint64_t now_ms);
int32_t motion_target_x(motion_frame_t frame, int32_t field_width, int32_t target_width);
/* hit is sampled at pressed_ms. Only accepted moving confirmations record it. */
motion_action_t motion_flow_confirm(motion_flow_t *flow, uint64_t pressed_ms,
                                    uint64_t now_ms, bool hit);
bool motion_confirm_gate_report(motion_confirm_gate_t *gate, uint16_t source,
                                bool down, uint64_t now_ms);
