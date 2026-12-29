#include "motion_score.h"

void motion_training_record(motion_training_score_t *score, uint8_t pass, bool hit)
{
    if (pass < 1 || pass > MOTION_PASS_COUNT) {
        return;
    }
    uint8_t bit = 1U << (pass - 1);
    if (score->recorded_mask & bit) {
        return;
    }
    score->recorded_mask |= bit;
    if (hit) {
        score->hit_mask |= bit;
    }
}

motion_training_result_t motion_training_result(const motion_training_score_t *score)
{
    motion_training_result_t result = { .any_hit = score->hit_mask != 0 };
    for (uint8_t i = 0; i < MOTION_PASS_COUNT; i++) {
        result.pass_hit[i] = (score->hit_mask & (1U << i)) != 0;
    }
    return result;
}

void motion_exam_record(motion_exam_result_t *score, bool hit)
{
    if (score->shots == UINT32_MAX) {
        return;
    }
    score->shots++;
    if (hit) {
        score->hits++;
    } else {
        score->misses++;
    }
}

void motion_marker_span(uint8_t row, int32_t *left, int32_t *right)
{
    static const int8_t s_left[MOTION_MARKER_HEIGHT] = {
        -1, -1, -2, -2, -3, -4, -4, -5, -5, -6, -6, -7
    };
    static const int8_t s_right[MOTION_MARKER_HEIGHT] = {
        0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6
    };
    if (row >= MOTION_MARKER_HEIGHT) {
        *left = 0;
        *right = -1;
        return;
    }
    *left = s_left[row];
    *right = s_right[row];
}

bool motion_alpha_hit(const uint8_t *alpha, uint16_t width, uint16_t height,
                      int32_t target_x, int32_t mark_x)
{
    if (!alpha || width == 0 || height < MOTION_MARKER_HEIGHT) {
        return false;
    }
    int32_t mark_local_x = mark_x - target_x;
    for (uint8_t row = 0; row < MOTION_MARKER_HEIGHT; row++) {
        int32_t left;
        int32_t right;
        motion_marker_span(row, &left, &right);
        const uint8_t *source = alpha + (uint32_t)row * width;
        for (int32_t dx = left; dx <= right; dx++) {
            int32_t x = mark_local_x + dx;
            if (x >= 0 && x < width && source[x] >= MOTION_ALPHA_THRESHOLD) {
                return true;
            }
        }
    }
    return false;
}
