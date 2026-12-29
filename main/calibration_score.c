#include "calibration_score.h"

#include <math.h>
#include <stdio.h>

#define CALIBRATION_PX_PER_CM 52.0

static uint64_t squared_distance(const calibration_point_t *a, const calibration_point_t *b)
{
    const int64_t dx = (int64_t)a->x - b->x;
    const int64_t dy = (int64_t)a->y - b->y;
    return (uint64_t)(dx * dx + dy * dy);
}

static double pixels_to_mm(double pixels)
{
    return pixels * 10.0 / CALIBRATION_PX_PER_CM;
}

calibration_grade_t calibration_grade_for_px_squared(uint64_t numerator, uint64_t denominator)
{
    if (denominator == 0) {
        return CALIBRATION_GRADE_FAIL;
    }

    /*
     * D_mm = D_px * 5 / 26, so D_mm <= T is equivalent to
     * 25 * D_px^2 <= 676 * T^2. For an 800x480 screen the largest numerator
     * product below stays within uint64_t.
     */
    const uint64_t lhs = numerator * 25U;
    if (lhs <= denominator * 6084U) {
        return CALIBRATION_GRADE_EXCELLENT;
    }
    if (lhs <= denominator * 16900U) {
        return CALIBRATION_GRADE_GOOD;
    }
    if (lhs <= denominator * 43264U) {
        return CALIBRATION_GRADE_PASS;
    }
    return CALIBRATION_GRADE_FAIL;
}

calibration_result_t calibration_score_compute(const calibration_point_t points[4])
{
    calibration_result_t result = { 0 };
    for (uint8_t index = 0; index < 3; index++) {
        const double pixels = sqrt((double)squared_distance(&points[index + 1], &points[0]));
        result.point_error_mm[index] = pixels_to_mm(pixels);
        if (result.point_error_mm[index] > result.max_dispersion_mm) {
            result.max_dispersion_mm = result.point_error_mm[index];
        }
    }

    const calibration_point_t *a = &points[1];
    const calibration_point_t *b = &points[2];
    const calibration_point_t *c = &points[3];
    const uint64_t side_squared[3] = {
        squared_distance(a, b),
        squared_distance(a, c),
        squared_distance(b, c),
    };
    uint64_t max_side_squared = side_squared[0];
    uint8_t max_index = 0;
    for (uint8_t index = 1; index < 3; index++) {
        if (side_squared[index] > max_side_squared) {
            max_side_squared = side_squared[index];
            max_index = index;
        }
    }
    const uint64_t other_sum = side_squared[(max_index + 1U) % 3U] +
                               side_squared[(max_index + 2U) % 3U];

    uint64_t diameter_numerator = max_side_squared;
    uint64_t diameter_denominator = 1;
    if (max_side_squared < other_sum) {
        const int64_t abx = (int64_t)b->x - a->x;
        const int64_t aby = (int64_t)b->y - a->y;
        const int64_t acx = (int64_t)c->x - a->x;
        const int64_t acy = (int64_t)c->y - a->y;
        const int64_t cross = abx * acy - aby * acx;
        diameter_numerator = side_squared[0] * side_squared[1] * side_squared[2];
        diameter_denominator = (uint64_t)(cross * cross);
    }

    result.diameter_mm = pixels_to_mm(sqrt((double)diameter_numerator /
                                           (double)diameter_denominator));
    result.grade = calibration_grade_for_px_squared(diameter_numerator, diameter_denominator);
    return result;
}

const char *calibration_grade_text(calibration_grade_t grade)
{
    switch (grade) {
    case CALIBRATION_GRADE_EXCELLENT:
        return "优秀";
    case CALIBRATION_GRADE_GOOD:
        return "良好";
    case CALIBRATION_GRADE_PASS:
        return "及格";
    case CALIBRATION_GRADE_FAIL:
    default:
        return "不及格";
    }
}

size_t calibration_format_mm(char *buffer, size_t size, double millimetres)
{
    if (size == 0) {
        return 0;
    }
    const uint64_t tenths = (uint64_t)(millimetres * 10.0 + 0.5);
    const int written = snprintf(buffer, size, "%llu.%llu mm",
                                 (unsigned long long)(tenths / 10U),
                                 (unsigned long long)(tenths % 10U));
    return written > 0 ? (size_t)written : 0;
}
