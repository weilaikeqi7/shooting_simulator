#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int32_t x;
    int32_t y;
} calibration_point_t;

typedef enum {
    CALIBRATION_GRADE_EXCELLENT,
    CALIBRATION_GRADE_GOOD,
    CALIBRATION_GRADE_PASS,
    CALIBRATION_GRADE_FAIL,
} calibration_grade_t;

typedef struct {
    double diameter_mm;
    double point_error_mm[3];
    double max_dispersion_mm;
    calibration_grade_t grade;
} calibration_result_t;

/*
 * Grades an exact squared pixel diameter against the 3/5/8 mm boundaries.
 * The numerator and denominator must be positive and describe a screen-sized
 * calibration result; integer comparisons keep boundary points exact.
 */
calibration_grade_t calibration_grade_for_px_squared(uint64_t numerator, uint64_t denominator);

/* P1 is the reference only. P2, P3 and P4 determine the enclosing circle. */
calibration_result_t calibration_score_compute(const calibration_point_t points[4]);

const char *calibration_grade_text(calibration_grade_t grade);

/* Formats a non-negative millimetre value to one decimal, rounding half up. */
size_t calibration_format_mm(char *buffer, size_t size, double millimetres);
