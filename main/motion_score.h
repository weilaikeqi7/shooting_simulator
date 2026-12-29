#pragma once

#include <stdbool.h>
#include <stdint.h>

#define MOTION_PASS_COUNT 5U
#define MOTION_ALPHA_THRESHOLD 128U
#define MOTION_MARKER_TOP 5U
#define MOTION_MARKER_HEIGHT 12U

typedef struct {
    uint8_t recorded_mask;
    uint8_t hit_mask;
} motion_training_score_t;

typedef struct {
    bool pass_hit[MOTION_PASS_COUNT];
    bool any_hit;
} motion_training_result_t;

typedef struct {
    uint32_t shots;
    uint32_t hits;
    uint32_t misses;
} motion_exam_result_t;

void motion_training_record(motion_training_score_t *score, uint8_t pass, bool hit);
motion_training_result_t motion_training_result(const motion_training_score_t *score);
void motion_exam_record(motion_exam_result_t *score, bool hit);
/* The visible yellow triangle is the hit marker; alpha rows cover its top to bottom. */
void motion_marker_span(uint8_t row, int32_t *left, int32_t *right);
bool motion_alpha_hit(const uint8_t *alpha, uint16_t width, uint16_t height,
                      int32_t target_x, int32_t mark_x);
