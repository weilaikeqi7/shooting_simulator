#include "motion_flow.h"
#include <string.h>

#define CHECK(condition) do { if (!(condition)) return __LINE__; } while (0)

static int test_round(motion_mode_t mode)
{
    motion_flow_t flow;
    const uint64_t start = UINT64_C(4294967000);
    const uint32_t starts[] = {0, 8000, 16000, 24000, 32000};
    motion_flow_init(&flow, mode, start - 10000);
    CHECK(motion_flow_frame(&flow, start - 1).phase == MOTION_PHASE_WAIT);
    CHECK(motion_flow_confirm(&flow, start, start, false) == MOTION_ACTION_STARTED);

    for (uint8_t i = 0; i < 5; i++) {
        bool right = i < 3;
        for (uint32_t offset = 0; offset < 4000; offset++) {
            motion_frame_t frame = motion_flow_frame(&flow, start + starts[i] + offset);
            CHECK(frame.phase == MOTION_PHASE_MOVING);
            CHECK(frame.pass == i + 1);
            CHECK(frame.left_to_right == right);
            CHECK(frame.move_ms == offset);
            int32_t expected_x = right ? -160 + (int32_t)(920 * offset / 4000)
                                       : 760 - (int32_t)(920 * offset / 4000);
            CHECK(motion_target_x(frame, 760, 160) == expected_x);
        }
        if (i == 4) {
            break;
        }
        for (uint32_t offset = 4000; offset < 8000; offset++) {
            uint64_t time = start + starts[i] + offset;
            motion_frame_t frame = motion_flow_frame(&flow, time);
            CHECK(frame.phase == MOTION_PHASE_GAP);
            CHECK(frame.pass == i + 1);
            CHECK(frame.move_ms == 4000);
            CHECK(motion_target_x(frame, 760, 160) == (right ? 760 : -160));
            CHECK(motion_flow_confirm(&flow, time, time, false) == MOTION_ACTION_IGNORED);
        }
    }
    CHECK(motion_flow_frame(&flow, start + 35999).phase == MOTION_PHASE_MOVING);
    CHECK(motion_flow_frame(&flow, start + 36000).phase == MOTION_PHASE_FINISHED);
    CHECK(motion_flow_frame(&flow, start + 40000).phase == MOTION_PHASE_FINISHED);
    return 0;
}

static int test_training_pause(void)
{
    motion_flow_t flow;
    const uint64_t start = 10000;
    motion_flow_init(&flow, MOTION_MODE_TRAINING, start);
    CHECK(motion_flow_confirm(&flow, start, start, false) == MOTION_ACTION_STARTED);
    CHECK(motion_flow_confirm(&flow, start + 1500, start + 1510, false) == MOTION_ACTION_PAUSED);
    CHECK(motion_flow_frame(&flow, start + 1500).move_ms == 1500);
    motion_frame_t frame = motion_flow_frame(&flow, start + 3499);
    CHECK(frame.phase == MOTION_PHASE_PAUSED && frame.move_ms == 1500);
    CHECK(frame.pause_used);
    CHECK(motion_flow_confirm(&flow, start + 3500, start + 3500, false) == MOTION_ACTION_RESUMED);
    CHECK(motion_flow_frame(&flow, start + 3500).move_ms == 1500);
    CHECK(motion_flow_confirm(&flow, start + 3600, start + 3600, false) == MOTION_ACTION_IGNORED);
    CHECK(motion_flow_frame(&flow, start + 5999).phase == MOTION_PHASE_MOVING);
    CHECK(motion_flow_frame(&flow, start + 6000).phase == MOTION_PHASE_GAP);
    CHECK(motion_flow_frame(&flow, start + 10000).pass == 2);
    CHECK(!motion_flow_frame(&flow, start + 10000).pause_used);
    CHECK(motion_flow_frame(&flow, start + 37999).phase == MOTION_PHASE_MOVING);
    CHECK(motion_flow_frame(&flow, start + 38000).phase == MOTION_PHASE_FINISHED);

    CHECK(motion_flow_confirm(&flow, start + 38000, start + 38000, false) == MOTION_ACTION_RESTARTED);
    CHECK(motion_flow_frame(&flow, start + 38000).phase == MOTION_PHASE_WAIT);
    CHECK(motion_flow_confirm(&flow, start + 39000, start + 39000, false) == MOTION_ACTION_STARTED);
    CHECK(motion_flow_confirm(&flow, start + 40000, start + 40000, false) == MOTION_ACTION_PAUSED);
    CHECK(motion_flow_confirm(&flow, start + 41000, start + 41000, false) == MOTION_ACTION_RESUMED);
    CHECK(motion_flow_confirm(&flow, start + 48000, start + 48000, false) == MOTION_ACTION_PAUSED);
    CHECK(motion_flow_frame(&flow, start + 49000).pass == 2);
    CHECK(motion_flow_confirm(&flow, start + 49000, start + 49000, false) == MOTION_ACTION_RESUMED);
    CHECK(motion_flow_frame(&flow, start + 77000).phase == MOTION_PHASE_FINISHED);
    return 0;
}

static int test_exam_and_delayed_input(void)
{
    motion_flow_t flow;
    const uint64_t start = 1000;
    motion_flow_init(&flow, MOTION_MODE_EXAM, start);
    CHECK(motion_flow_confirm(&flow, start - 1, start, false) == MOTION_ACTION_IGNORED);
    CHECK(motion_flow_confirm(&flow, start, start, false) == MOTION_ACTION_STARTED);
    CHECK(motion_flow_confirm(&flow, start + 10, start + 10, false) == MOTION_ACTION_EXAM_CONFIRM);
    CHECK(motion_flow_confirm(&flow, start + 2000, start + 2000, false) == MOTION_ACTION_EXAM_CONFIRM);
    CHECK(motion_flow_frame(&flow, start + 2000).move_ms == 2000);
    for (uint8_t pass = 0; pass < 4; pass++) {
        uint64_t gap = start + pass * 8000 + 4000;
        CHECK(motion_flow_confirm(&flow, gap - 1, gap, false) == MOTION_ACTION_EXAM_CONFIRM);
        CHECK(motion_flow_confirm(&flow, gap, gap, false) == MOTION_ACTION_IGNORED);
        CHECK(motion_flow_confirm(&flow, gap + 3999, gap + 4000, false) == MOTION_ACTION_IGNORED);
        CHECK(motion_flow_confirm(&flow, gap + 4000, gap + 4000, false) == MOTION_ACTION_EXAM_CONFIRM);
        CHECK(motion_flow_frame(&flow, gap + 4000).move_ms == 0);
    }
    CHECK(motion_flow_frame(&flow, start + 36000).phase == MOTION_PHASE_FINISHED);
    CHECK(motion_flow_confirm(&flow, start + 35999, start + 36000, false) == MOTION_ACTION_EXAM_CONFIRM);
    return 0;
}

static int test_held_report_and_cancel(void)
{
    motion_flow_t flow;
    motion_confirm_gate_t gate = { 0 };
    const uint64_t start = 1000;
    motion_flow_init(&flow, MOTION_MODE_TRAINING, start);
    CHECK(motion_flow_confirm(&flow, start, start, false) == MOTION_ACTION_STARTED);
    CHECK(motion_confirm_gate_report(&gate, 7, true, start));
    CHECK(motion_flow_confirm(&flow, start + 7999, start + 7999, false) == MOTION_ACTION_IGNORED);
    CHECK(!motion_confirm_gate_report(&gate, 7, true, start + 30));
    CHECK(!motion_confirm_gate_report(&gate, 8, false, start + 35));
    CHECK(!motion_confirm_gate_report(&gate, 7, true, start + 60));
    CHECK(motion_flow_frame(&flow, start + 8000).phase == MOTION_PHASE_MOVING);
    CHECK(!motion_confirm_gate_report(&gate, 7, false, start + 90));
    CHECK(motion_confirm_gate_report(&gate, 7, true, start + 110));
    CHECK(motion_flow_confirm(&flow, start + 8010, start + 8010, false) == MOTION_ACTION_PAUSED);
    CHECK(!motion_confirm_gate_report(&gate, 7, true, start + 140));
    CHECK(motion_flow_frame(&flow, start + 12000).phase == MOTION_PHASE_PAUSED);
    motion_flow_cancel(&flow);
    CHECK(motion_flow_frame(&flow, start + 100000).phase == MOTION_PHASE_INACTIVE);
    CHECK(motion_flow_confirm(&flow, start + 100001, start + 100001, false) == MOTION_ACTION_IGNORED);
    motion_flow_init(&flow, MOTION_MODE_EXAM, start + 100002);
    CHECK(motion_flow_frame(&flow, start + 100002).phase == MOTION_PHASE_WAIT);
    CHECK(motion_flow_confirm(&flow, start + 100001, start + 100002, false) == MOTION_ACTION_IGNORED);
    CHECK(motion_flow_confirm(&flow, start + 100003, start + 100003, false) == MOTION_ACTION_STARTED);
    CHECK(motion_flow_frame(&flow, start + 136003).phase == MOTION_PHASE_FINISHED);
    return 0;
}

static int test_confirm_gate_without_explicit_release(void)
{
    motion_confirm_gate_t gate = { 0 };
    /* Held reports are deduplicated even if the remote sends no release event. */
    CHECK(motion_confirm_gate_report(&gate, 9, true, 1000));
    CHECK(!motion_confirm_gate_report(&gate, 9, true, 1030));
    CHECK(!motion_confirm_gate_report(&gate, 9, true, 1060));
    CHECK(!motion_confirm_gate_report(&gate, 9, true, 1090));
    CHECK(!motion_confirm_gate_report(&gate, 9, true, 1120));
    /* A new press after the quiet window is accepted without a release packet. */
    CHECK(motion_confirm_gate_report(&gate, 9, true, 1300));
    CHECK(!motion_confirm_gate_report(&gate, 9, true, 1330));
    /* The repeat window boundary itself starts a new press. */
    gate = (motion_confirm_gate_t) { 0 };
    CHECK(motion_confirm_gate_report(&gate, 9, true, 2000));
    CHECK(!motion_confirm_gate_report(&gate, 9, true, 2030));
    CHECK(!motion_confirm_gate_report(&gate, 9, true, 2060));
    CHECK(motion_confirm_gate_report(&gate, 9, true,
                                     2060 + MOTION_CONFIRM_REPEAT_WINDOW_MS));
    CHECK(!motion_confirm_gate_report(&gate, 9, true,
                                      2061 + MOTION_CONFIRM_REPEAT_WINDOW_MS));
    return 0;
}

static int test_boundary_pause_and_exit(void)
{
    motion_flow_t flow;
    motion_flow_init(&flow, MOTION_MODE_TRAINING, 0);
    CHECK(motion_flow_confirm(&flow, 0, 0, false) == MOTION_ACTION_STARTED);
    CHECK(motion_flow_confirm(&flow, 4000, 4000, false) == MOTION_ACTION_IGNORED);
    CHECK(motion_flow_confirm(&flow, 7999, 8000, false) == MOTION_ACTION_IGNORED);
    CHECK(motion_flow_confirm(&flow, 8000, 8000, false) == MOTION_ACTION_PAUSED);
    CHECK(motion_flow_frame(&flow, 9000).move_ms == 0);
    CHECK(motion_flow_confirm(&flow, 9000, 9000, false) == MOTION_ACTION_RESUMED);
    CHECK(motion_flow_frame(&flow, 9000).move_ms == 0);
    CHECK(motion_flow_frame(&flow, 13000).phase == MOTION_PHASE_GAP);

    motion_flow_init(&flow, MOTION_MODE_TRAINING, 0);
    CHECK(motion_flow_confirm(&flow, 0, 0, false) == MOTION_ACTION_STARTED);
    /* A valid press just before the boundary keeps its captured position. */
    CHECK(motion_flow_confirm(&flow, 3999, 4000, false) == MOTION_ACTION_PAUSED);
    CHECK(motion_flow_frame(&flow, 5000).move_ms == 3999);
    CHECK(motion_flow_confirm(&flow, 5999, 5999, false) == MOTION_ACTION_RESUMED);
    CHECK(motion_flow_frame(&flow, 5999).phase == MOTION_PHASE_MOVING);
    CHECK(motion_flow_frame(&flow, 6000).phase == MOTION_PHASE_GAP);
    CHECK(motion_flow_frame(&flow, 38000).phase == MOTION_PHASE_FINISHED);

    const uint32_t exit_times[] = { 1000, 4000, 36000 };
    for (unsigned i = 0; i < sizeof(exit_times) / sizeof(exit_times[0]); i++) {
        motion_flow_init(&flow, MOTION_MODE_EXAM, 0);
        CHECK(motion_flow_confirm(&flow, 0, 0, false) == MOTION_ACTION_STARTED);
        CHECK(motion_flow_frame(&flow, exit_times[i]).phase != MOTION_PHASE_INACTIVE);
        motion_flow_cancel(&flow);
        CHECK(motion_flow_frame(&flow, exit_times[i] + 50000).phase == MOTION_PHASE_INACTIVE);
        CHECK(motion_flow_confirm(&flow, exit_times[i] + 1, exit_times[i] + 1, false) == MOTION_ACTION_IGNORED);
    }
    return 0;
}

static int test_training_scores(void)
{
    motion_flow_t flow;
    motion_flow_init(&flow, MOTION_MODE_TRAINING, 0);
    CHECK(motion_flow_confirm(&flow, 0, 0, true) == MOTION_ACTION_STARTED);
    CHECK(motion_flow_frame(&flow, 36000).phase == MOTION_PHASE_FINISHED);
    motion_training_result_t result = motion_training_result(&flow.training_score);
    CHECK(!result.any_hit);
    for (uint8_t i = 0; i < MOTION_PASS_COUNT; i++) {
        CHECK(!result.pass_hit[i]);
    }

    CHECK(motion_flow_confirm(&flow, 36000, 36000, true) == MOTION_ACTION_RESTARTED);
    CHECK(motion_flow_confirm(&flow, 37000, 37000, true) == MOTION_ACTION_STARTED);
    /* Pass 2 hit, then resume and additional confirmations cannot change it. */
    CHECK(motion_flow_confirm(&flow, 46500, 46500, true) == MOTION_ACTION_PAUSED);
    CHECK(motion_flow_confirm(&flow, 48500, 48500, false) == MOTION_ACTION_RESUMED);
    CHECK(motion_flow_confirm(&flow, 48501, 48501, false) == MOTION_ACTION_IGNORED);
    /* Pass 3 miss cannot be overwritten by a later hit. */
    CHECK(motion_flow_confirm(&flow, 56000, 56000, false) == MOTION_ACTION_PAUSED);
    CHECK(motion_flow_confirm(&flow, 56100, 56100, true) == MOTION_ACTION_RESUMED);
    CHECK(motion_flow_confirm(&flow, 56200, 56200, true) == MOTION_ACTION_IGNORED);
    CHECK(motion_flow_frame(&flow, 75100).phase == MOTION_PHASE_FINISHED);
    result = motion_training_result(&flow.training_score);
    CHECK(result.any_hit);
    CHECK(flow.training_score.recorded_mask == ((1U << 1) | (1U << 2)));
    for (uint8_t i = 0; i < MOTION_PASS_COUNT; i++) {
        CHECK(result.pass_hit[i] == (i == 1));
    }
    CHECK(flow.exam_score.shots == 0);
    CHECK(motion_flow_confirm(&flow, 75100, 75100, true) == MOTION_ACTION_RESTARTED);
    CHECK(flow.training_score.recorded_mask == 0);
    CHECK(!motion_training_result(&flow.training_score).any_hit);
    CHECK(motion_flow_confirm(&flow, 76000, 76000, false) == MOTION_ACTION_STARTED);
    CHECK(motion_flow_confirm(&flow, 76100, 76100, true) == MOTION_ACTION_PAUSED);
    motion_flow_cancel(&flow);
    CHECK(flow.training_score.recorded_mask == 0);
    CHECK(!motion_training_result(&flow.training_score).any_hit);
    CHECK(motion_flow_confirm(&flow, 76101, 76101, true) == MOTION_ACTION_IGNORED);
    return 0;
}

static int test_exam_scores(void)
{
    motion_flow_t flow;
    motion_flow_init(&flow, MOTION_MODE_EXAM, 0);
    CHECK(motion_flow_confirm(&flow, 0, 0, true) == MOTION_ACTION_STARTED);
    for (uint32_t gap = 4000; gap < 32000; gap += 8000) {
        CHECK(motion_flow_confirm(&flow, gap, gap, true) == MOTION_ACTION_IGNORED);
        CHECK(motion_flow_confirm(&flow, gap + 3999, gap + 4000, true) == MOTION_ACTION_IGNORED);
    }
    CHECK(motion_flow_frame(&flow, 36000).phase == MOTION_PHASE_FINISHED);
    CHECK(flow.exam_score.shots == 0 && flow.exam_score.hits == 0 && flow.exam_score.misses == 0);

    CHECK(motion_flow_confirm(&flow, 36000, 36000, true) == MOTION_ACTION_RESTARTED);
    const uint64_t start = 37000;
    CHECK(motion_flow_confirm(&flow, start, start, true) == MOTION_ACTION_STARTED);
    motion_confirm_gate_t gate = { 0 };
    /* Mixed touch and delayed remote presses, including out-of-order arrival. */
    CHECK(motion_flow_confirm(&flow, start + 1000, start + 1000, true) == MOTION_ACTION_EXAM_CONFIRM);
    CHECK(motion_confirm_gate_report(&gate, 7, true, start + 1000));
    CHECK(motion_flow_confirm(&flow, start + 900, start + 1010, false) == MOTION_ACTION_EXAM_CONFIRM);
    CHECK(!motion_confirm_gate_report(&gate, 7, true, start + 1030));
    CHECK(flow.exam_score.shots == 2);
    CHECK(!motion_confirm_gate_report(&gate, 7, false, start + 1035));
    CHECK(motion_confirm_gate_report(&gate, 7, true, start + 1040));
    CHECK(motion_flow_confirm(&flow, start + 2000, start + 2000, true) == MOTION_ACTION_EXAM_CONFIRM);
    CHECK(motion_flow_confirm(&flow, start + 3000, start + 3000, false) == MOTION_ACTION_EXAM_CONFIRM);
    CHECK(motion_flow_confirm(&flow, start + 4000, start + 4000, true) == MOTION_ACTION_IGNORED);
    CHECK(motion_flow_confirm(&flow, start + 8000, start + 8000, true) == MOTION_ACTION_EXAM_CONFIRM);
    CHECK(!motion_confirm_gate_report(&gate, 7, false, start + 8000));
    CHECK(motion_confirm_gate_report(&gate, 7, true, start + 8010));
    CHECK(motion_flow_confirm(&flow, start + 9000, start + 9000, false) == MOTION_ACTION_EXAM_CONFIRM);
    CHECK(motion_flow_confirm(&flow, start + 16000, start + 16000, false) == MOTION_ACTION_EXAM_CONFIRM);
    /* Last valid press recorded even when the finish frame has already arrived. */
    CHECK(motion_flow_frame(&flow, start + 36000).phase == MOTION_PHASE_FINISHED);
    CHECK(motion_flow_confirm(&flow, start + 35999, start + 36000, false) == MOTION_ACTION_EXAM_CONFIRM);
    CHECK(flow.exam_score.shots == 8 && flow.exam_score.hits == 3 && flow.exam_score.misses == 5);
    CHECK(flow.exam_score.shots == flow.exam_score.hits + flow.exam_score.misses);
    CHECK(flow.training_score.recorded_mask == 0);

    CHECK(motion_flow_confirm(&flow, start + 36000, start + 36000, true) == MOTION_ACTION_RESTARTED);
    CHECK(flow.exam_score.shots == 0 && flow.exam_score.hits == 0 && flow.exam_score.misses == 0);
    CHECK(motion_flow_confirm(&flow, start + 35999, start + 36001, true) == MOTION_ACTION_IGNORED);
    CHECK(motion_flow_confirm(&flow, start + 37000, start + 37000, false) == MOTION_ACTION_STARTED);
    CHECK(motion_flow_confirm(&flow, start + 37001, start + 37001, true) == MOTION_ACTION_EXAM_CONFIRM);
    motion_flow_cancel(&flow);
    CHECK(flow.exam_score.shots == 0 && flow.exam_score.hits == 0 && flow.exam_score.misses == 0);
    CHECK(motion_flow_confirm(&flow, start + 37002, start + 37002, true) == MOTION_ACTION_IGNORED);
    return 0;
}

static int test_score_and_alpha_boundaries(void)
{
    uint8_t band[MOTION_MARKER_HEIGHT][32];
    memset(band, 0, sizeof(band));
    const int32_t target_x = 10;
    const int32_t mark_x = 20;
    const int32_t local = mark_x - target_x;
    /* Row 2 is outside the image center row but still under the triangle. */
    band[2][local - 2] = 128;
    CHECK(motion_alpha_hit(&band[0][0], 32, MOTION_MARKER_HEIGHT, target_x, mark_x));
    band[2][local - 2] = 127;
    CHECK(!motion_alpha_hit(&band[0][0], 32, MOTION_MARKER_HEIGHT, target_x, mark_x));
    band[2][local - 3] = 255;
    CHECK(!motion_alpha_hit(&band[0][0], 32, MOTION_MARKER_HEIGHT, target_x, mark_x));
    memset(band, 0, sizeof(band));
    band[5][local + 3] = 255;
    CHECK(motion_alpha_hit(&band[0][0], 32, MOTION_MARKER_HEIGHT, target_x, mark_x));
    memset(band, 0, sizeof(band));
    band[11][local - 7] = 255;
    CHECK(motion_alpha_hit(&band[0][0], 32, MOTION_MARKER_HEIGHT, target_x, mark_x));
    memset(band, 0, sizeof(band));
    band[11][local + 7] = 255;
    CHECK(!motion_alpha_hit(&band[0][0], 32, MOTION_MARKER_HEIGHT, target_x, mark_x));
    CHECK(!motion_alpha_hit(NULL, 32, MOTION_MARKER_HEIGHT, target_x, mark_x));
    CHECK(!motion_alpha_hit(&band[0][0], 32, MOTION_MARKER_HEIGHT, 1000, mark_x));
    motion_training_score_t score = { 0 };
    motion_training_record(&score, 0, true);
    motion_training_record(&score, 6, true);
    CHECK(score.recorded_mask == 0 && score.hit_mask == 0);
    motion_training_record(&score, 2, false);
    motion_training_record(&score, 2, true);
    CHECK(score.recorded_mask == (1U << 1) && score.hit_mask == 0);
    return 0;
}

static int test_repeated_lifecycle(void)
{
    motion_flow_t flow;
    for (unsigned i = 0; i < 20; i++) {
        motion_mode_t mode = i % 2 ? MOTION_MODE_EXAM : MOTION_MODE_TRAINING;
        uint64_t start = UINT64_C(4000000) + i * UINT64_C(100000);
        motion_flow_init(&flow, mode, start);
        CHECK(motion_flow_frame(&flow, start).phase == MOTION_PHASE_WAIT);
        CHECK(flow.training_score.recorded_mask == 0 && flow.exam_score.shots == 0);
        CHECK(motion_flow_confirm(&flow, start, start, false) == MOTION_ACTION_STARTED);
        CHECK(motion_flow_confirm(&flow, start + 1000, start + 1000, true) ==
              (mode == MOTION_MODE_EXAM ? MOTION_ACTION_EXAM_CONFIRM : MOTION_ACTION_PAUSED));
        motion_flow_cancel(&flow);
        CHECK(motion_flow_frame(&flow, start + 90000).phase == MOTION_PHASE_INACTIVE);
        CHECK(flow.training_score.recorded_mask == 0 && flow.exam_score.shots == 0);
        CHECK(motion_flow_confirm(&flow, start + 90000, start + 90000, true) == MOTION_ACTION_IGNORED);
    }
    return 0;
}

int main(void)
{
    int result = test_round(MOTION_MODE_TRAINING);
    if (result) return result;
    result = test_round(MOTION_MODE_EXAM);
    if (result) return result;
    result = test_training_pause();
    if (result) return result;
    result = test_exam_and_delayed_input();
    if (result) return result;
    result = test_held_report_and_cancel();
    if (result) return result;
    result = test_confirm_gate_without_explicit_release();
    if (result) return result;
    result = test_boundary_pause_and_exit();
    if (result) return result;
    result = test_training_scores();
    if (result) return result;
    result = test_exam_scores();
    if (result) return result;
    result = test_score_and_alpha_boundaries();
    if (result) return result;
    return test_repeated_lifecycle();
}
