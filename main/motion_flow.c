#include "motion_flow.h"

bool motion_confirm_gate_report(motion_confirm_gate_t *gate, uint16_t source,
                                bool down, uint64_t now_ms)
{
    if (!down) {
        if (gate->held && gate->source == source) {
            gate->held = false;
        }
        return false;
    }
    uint64_t elapsed_ms = now_ms >= gate->last_down_ms
                              ? now_ms - gate->last_down_ms
                              : UINT64_MAX;
    if (gate->held && gate->source == source &&
        elapsed_ms < MOTION_CONFIRM_REPEAT_WINDOW_MS) {
        gate->last_down_ms = now_ms;
        return false;
    }
    gate->held = true;
    gate->source = source;
    gate->last_down_ms = now_ms;
    return true;
}

void motion_flow_init(motion_flow_t *flow, motion_mode_t mode, uint64_t now_ms)
{
    *flow = (motion_flow_t) { .mode = mode, .ready_ms = now_ms, .active = true };
}

void motion_flow_cancel(motion_flow_t *flow)
{
    flow->active = false;
    flow->started = false;
    flow->paused = false;
    flow->training_score = (motion_training_score_t) { 0 };
    flow->exam_score = (motion_exam_result_t) { 0 };
}

motion_frame_t motion_flow_frame(const motion_flow_t *flow, uint64_t now_ms)
{
    if (!flow->active) {
        return (motion_frame_t) { .phase = MOTION_PHASE_INACTIVE };
    }
    if (!flow->started) {
        return (motion_frame_t) { .phase = MOTION_PHASE_WAIT };
    }

    uint64_t clock = flow->paused ? flow->pause_start_ms : now_ms;
    uint64_t origin = flow->start_ms + flow->total_pause_ms;
    uint64_t elapsed = clock >= origin ? clock - origin : 0;
    if (elapsed >= MOTION_ROUND_MS) {
        return (motion_frame_t) { .phase = MOTION_PHASE_FINISHED, .pass = MOTION_PASS_COUNT };
    }

    const uint32_t cycle_ms = MOTION_MOVE_MS + MOTION_GAP_MS;
    uint8_t pass = elapsed / cycle_ms + 1;
    uint32_t offset = elapsed % cycle_ms;
    motion_phase_t phase = MOTION_PHASE_MOVING;
    if (flow->paused) {
        phase = MOTION_PHASE_PAUSED;
    } else if (offset >= MOTION_MOVE_MS) {
        phase = MOTION_PHASE_GAP;
    }

    return (motion_frame_t) {
        .phase = phase,
        .pass = pass,
        .left_to_right = pass <= 3,
        .move_ms = offset < MOTION_MOVE_MS ? offset : MOTION_MOVE_MS,
        .pause_used = (flow->paused_passes & (1U << (pass - 1))) != 0,
    };
}

int32_t motion_target_x(motion_frame_t frame, int32_t field_width, int32_t target_width)
{
    int32_t distance = field_width + target_width;
    int32_t offset = (int32_t)((uint32_t)distance * frame.move_ms / MOTION_MOVE_MS);
    return frame.left_to_right ? -target_width + offset : field_width - offset;
}

motion_action_t motion_flow_confirm(motion_flow_t *flow, uint64_t pressed_ms,
                                    uint64_t now_ms, bool hit)
{
    if (!flow->active || pressed_ms < flow->ready_ms ||
        pressed_ms > now_ms ||
        (flow->mode == MOTION_MODE_TRAINING && pressed_ms < flow->last_action_ms) ||
        (flow->started && pressed_ms < flow->start_ms)) {
        return MOTION_ACTION_IGNORED;
    }
    if (!flow->started) {
        flow->started = true;
        flow->start_ms = now_ms;
        flow->last_action_ms = now_ms;
        return MOTION_ACTION_STARTED;
    }

    motion_frame_t at_press = motion_flow_frame(flow, pressed_ms);
    motion_frame_t current = motion_flow_frame(flow, now_ms);
    if (current.phase == MOTION_PHASE_FINISHED && at_press.phase == MOTION_PHASE_FINISHED) {
        motion_flow_init(flow, flow->mode, now_ms);
        return MOTION_ACTION_RESTARTED;
    }
    if (current.phase == MOTION_PHASE_PAUSED && at_press.phase == MOTION_PHASE_PAUSED) {
        flow->total_pause_ms += pressed_ms - flow->pause_start_ms;
        flow->paused = false;
        flow->last_action_ms = pressed_ms;
        return MOTION_ACTION_RESUMED;
    }
    /* Use the actual press time, so a queued gap press is always ignored. */
    if (at_press.phase != MOTION_PHASE_MOVING) {
        return MOTION_ACTION_IGNORED;
    }
    if (flow->mode == MOTION_MODE_EXAM) {
        /* Touch and queued remote presses can arrive out of timestamp order. */
        motion_exam_record(&flow->exam_score, hit);
        return MOTION_ACTION_EXAM_CONFIRM;
    }
    /* An already completed pass cannot be paused retroactively. */
    if (current.pass != at_press.pass || current.phase == MOTION_PHASE_FINISHED ||
        at_press.pause_used) {
        return MOTION_ACTION_IGNORED;
    }
    flow->paused_passes |= 1U << (at_press.pass - 1);
    motion_training_record(&flow->training_score, at_press.pass, hit);
    flow->paused = true;
    flow->pause_start_ms = pressed_ms;
    flow->last_action_ms = pressed_ms;
    return MOTION_ACTION_PAUSED;
}
