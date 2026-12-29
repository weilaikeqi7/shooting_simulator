#include "calibration_score.h"

#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned checks;

static void require_true(bool condition, const char *expression, int line)
{
    checks++;
    if (!condition) {
        fprintf(stderr, "FAIL line %d: %s\n", line, expression);
        exit(1);
    }
}

#define REQUIRE(expression) require_true((expression), #expression, __LINE__)

static void require_near(double actual, double expected, double tolerance, int line)
{
    checks++;
    if (!(fabs(actual - expected) <= tolerance)) {
        fprintf(stderr, "FAIL line %d: actual %.12f expected %.12f\n",
                line, actual, expected);
        exit(1);
    }
}

#define NEAR(actual, expected) require_near((actual), (expected), 1e-9, __LINE__)

static void require_grade_for_mm_hundredths(unsigned hundredths,
                                            calibration_grade_t expected, int line)
{
    const uint64_t scaled = hundredths;
    const uint64_t numerator = 169U * scaled * scaled;
    checks++;
    if (calibration_grade_for_px_squared(numerator, 62500U) != expected) {
        fprintf(stderr, "FAIL line %d: boundary %.2f mm\n", line, hundredths / 100.0);
        exit(1);
    }
}

#define GRADE(mm_hundredths, expected) \
    require_grade_for_mm_hundredths((mm_hundredths), (expected), __LINE__)

static void test_reference_errors_and_coincident_points(void)
{
    const calibration_point_t points[4] = {
        { 100, 100 }, { 300, 400 }, { 300, 400 }, { 300, 400 },
    };
    const calibration_result_t result = calibration_score_compute(points);
    const double expected_error = sqrt(130000.0) * 10.0 / 52.0;
    NEAR(result.diameter_mm, 0.0);
    REQUIRE(result.grade == CALIBRATION_GRADE_EXCELLENT);
    for (unsigned i = 0; i < 3; i++) {
        NEAR(result.point_error_mm[i], expected_error);
    }
    NEAR(result.max_dispersion_mm, expected_error);

    const calibration_point_t same[4] = {
        { 12, 34 }, { 12, 34 }, { 12, 34 }, { 12, 34 },
    };
    const calibration_result_t zero = calibration_score_compute(same);
    NEAR(zero.diameter_mm, 0.0);
    NEAR(zero.max_dispersion_mm, 0.0);
    REQUIRE(zero.grade == CALIBRATION_GRADE_EXCELLENT);
}

static void test_duplicate_and_collinear_points(void)
{
    const calibration_point_t duplicate[4] = {
        { 0, 0 }, { 10, 10 }, { 10, 10 }, { 40, 50 },
    };
    const calibration_result_t first = calibration_score_compute(duplicate);
    NEAR(first.diameter_mm, 50.0 * 5.0 / 26.0);
    REQUIRE(first.grade == CALIBRATION_GRADE_FAIL);

    const calibration_point_t collinear[4] = {
        { 0, 0 }, { 0, 0 }, { 30, 40 }, { 60, 80 },
    };
    const calibration_result_t second = calibration_score_compute(collinear);
    NEAR(second.diameter_mm, 100.0 * 5.0 / 26.0);
    REQUIRE(second.grade == CALIBRATION_GRADE_FAIL);
    REQUIRE(!isnan(second.diameter_mm) && !isinf(second.diameter_mm));
}

static void test_triangle_shapes(void)
{
    const calibration_point_t right[4] = {
        { 0, 0 }, { 0, 0 }, { 30, 0 }, { 0, 40 },
    };
    const calibration_result_t right_result = calibration_score_compute(right);
    NEAR(right_result.diameter_mm, 50.0 * 5.0 / 26.0);

    const calibration_point_t obtuse[4] = {
        { 0, 0 }, { 0, 0 }, { 10, 0 }, { 2, 3 },
    };
    const calibration_result_t obtuse_result = calibration_score_compute(obtuse);
    NEAR(obtuse_result.diameter_mm, 10.0 * 5.0 / 26.0);

    const calibration_point_t acute[4] = {
        { 0, 0 }, { 0, 0 }, { 4, 0 }, { 2, 3 },
    };
    const calibration_result_t acute_result = calibration_score_compute(acute);
    const double expected_diameter_px = (4.0 * sqrt(13.0) * sqrt(13.0)) / 12.0;
    NEAR(acute_result.diameter_mm, expected_diameter_px * 5.0 / 26.0);
    REQUIRE(acute_result.grade == CALIBRATION_GRADE_EXCELLENT);
}

static void test_exact_grade_boundaries(void)
{
    GRADE(299, CALIBRATION_GRADE_EXCELLENT);
    GRADE(300, CALIBRATION_GRADE_EXCELLENT);
    GRADE(301, CALIBRATION_GRADE_GOOD);
    GRADE(499, CALIBRATION_GRADE_GOOD);
    GRADE(500, CALIBRATION_GRADE_GOOD);
    GRADE(501, CALIBRATION_GRADE_PASS);
    GRADE(799, CALIBRATION_GRADE_PASS);
    GRADE(800, CALIBRATION_GRADE_PASS);
    GRADE(801, CALIBRATION_GRADE_FAIL);

    char displayed[24];
    calibration_format_mm(displayed, sizeof(displayed), 3.01);
    REQUIRE(strcmp(displayed, "3.0 mm") == 0);
    GRADE(301, CALIBRATION_GRADE_GOOD);
}

static void test_reference_permutation_and_translation(void)
{
    const calibration_point_t base[4] = {
        { 20, 30 }, { 100, 100 }, { 130, 100 }, { 100, 130 },
    };
    const calibration_result_t expected = calibration_score_compute(base);

    calibration_point_t moved_reference[4];
    memcpy(moved_reference, base, sizeof(moved_reference));
    moved_reference[0].x += 500;
    moved_reference[0].y -= 25;
    const calibration_result_t moved = calibration_score_compute(moved_reference);
    NEAR(moved.diameter_mm, expected.diameter_mm);
    REQUIRE(moved.grade == expected.grade);
    REQUIRE(moved.point_error_mm[0] != expected.point_error_mm[0]);

    const calibration_point_t reversed[4] = {
        base[0], base[3], base[2], base[1],
    };
    const calibration_result_t swapped = calibration_score_compute(reversed);
    NEAR(swapped.diameter_mm, expected.diameter_mm);
    REQUIRE(swapped.grade == expected.grade);
    NEAR(swapped.point_error_mm[0], expected.point_error_mm[2]);
    NEAR(swapped.point_error_mm[1], expected.point_error_mm[1]);
    NEAR(swapped.point_error_mm[2], expected.point_error_mm[0]);

    calibration_point_t translated[4];
    for (unsigned i = 0; i < 4; i++) {
        translated[i].x = base[i].x + 317;
        translated[i].y = base[i].y - 19;
    }
    const calibration_result_t shifted = calibration_score_compute(translated);
    NEAR(shifted.diameter_mm, expected.diameter_mm);
    REQUIRE(shifted.grade == expected.grade);
    for (unsigned i = 0; i < 3; i++) {
        NEAR(shifted.point_error_mm[i], expected.point_error_mm[i]);
    }
    NEAR(shifted.max_dispersion_mm, expected.max_dispersion_mm);
}

static void test_screen_extremes(void)
{
    const calibration_point_t corners[4] = {
        { 0, 0 }, { 799, 479 }, { 799, 0 }, { 0, 479 },
    };
    const calibration_result_t corner_result = calibration_score_compute(corners);
    NEAR(corner_result.diameter_mm, sqrt(867842.0) * 5.0 / 26.0);
    REQUIRE(corner_result.grade == CALIBRATION_GRADE_FAIL);
    REQUIRE(isfinite(corner_result.diameter_mm));
    REQUIRE(isfinite(corner_result.max_dispersion_mm));

    const calibration_point_t acute[4] = {
        { 0, 479 }, { 0, 0 }, { 799, 0 }, { 400, 479 },
    };
    const calibration_result_t acute_result = calibration_score_compute(acute);
    const double expected_diameter_px =
        sqrt(638401.0) * sqrt(389441.0) * sqrt(388642.0) / (799.0 * 479.0);
    NEAR(acute_result.diameter_mm, expected_diameter_px * 5.0 / 26.0);
    REQUIRE(isfinite(acute_result.diameter_mm));
    REQUIRE(acute_result.grade == CALIBRATION_GRADE_FAIL);

    const calibration_point_t reset[4] = {
        { 0, 0 }, { 0, 0 }, { 0, 0 }, { 0, 0 },
    };
    const calibration_result_t reset_result = calibration_score_compute(reset);
    NEAR(reset_result.diameter_mm, 0.0);
    NEAR(reset_result.max_dispersion_mm, 0.0);
    REQUIRE(reset_result.grade == CALIBRATION_GRADE_EXCELLENT);
}

int main(void)
{
    test_reference_errors_and_coincident_points();
    test_duplicate_and_collinear_points();
    test_triangle_shapes();
    test_exact_grade_boundaries();
    test_reference_permutation_and_translation();
    test_screen_extremes();
    REQUIRE(strcmp(calibration_grade_text(CALIBRATION_GRADE_EXCELLENT), "优秀") == 0);
    REQUIRE(strcmp(calibration_grade_text(CALIBRATION_GRADE_GOOD), "良好") == 0);
    REQUIRE(strcmp(calibration_grade_text(CALIBRATION_GRADE_PASS), "及格") == 0);
    REQUIRE(strcmp(calibration_grade_text(CALIBRATION_GRADE_FAIL), "不及格") == 0);
    const uint64_t max_screen_product = 867842ULL * 867842ULL * 867842ULL;
    REQUIRE(max_screen_product * 25ULL <= UINT64_MAX);
    printf("PASS calibration_score: %u checks\n", checks);
    return 0;
}
