#include "reveal_flow.h"

#define CHECK(condition) do { if (!(condition)) return __LINE__; } while (0)

typedef struct {
    uint32_t begin_ms;
    uint32_t end_ms;
    reveal_phase_t phase;
    uint8_t stage;
    uint8_t appearance;
    reveal_asset_t light_asset;
} interval_t;

static const interval_t staged_intervals[] = {
    { 0,      30000,  REVEAL_PHASE_COUNTDOWN, 0, 0, REVEAL_ASSET_NONE },
    { 30000,  40000,  REVEAL_PHASE_IMAGE,     0, 1, REVEAL_ASSET_HALF },
    { 40000,  50000,  REVEAL_PHASE_BLACK,     0, 1, REVEAL_ASSET_NONE },
    { 50000,  60000,  REVEAL_PHASE_IMAGE,     0, 2, REVEAL_ASSET_HALF },
    { 60000,  70000,  REVEAL_PHASE_BLACK,     0, 2, REVEAL_ASSET_NONE },
    { 70000,  80000,  REVEAL_PHASE_IMAGE,     0, 3, REVEAL_ASSET_HALF },
    { 80000,  83000,  REVEAL_PHASE_PROMPT,    1, 0, REVEAL_ASSET_NONE },
    { 83000,  103000, REVEAL_PHASE_COUNTDOWN, 1, 0, REVEAL_ASSET_NONE },
    { 103000, 113000, REVEAL_PHASE_IMAGE,     1, 1, REVEAL_ASSET_CHEST },
    { 113000, 123000, REVEAL_PHASE_BLACK,     1, 1, REVEAL_ASSET_NONE },
    { 123000, 133000, REVEAL_PHASE_IMAGE,     1, 2, REVEAL_ASSET_CHEST },
    { 133000, 143000, REVEAL_PHASE_BLACK,     1, 2, REVEAL_ASSET_NONE },
    { 143000, 153000, REVEAL_PHASE_IMAGE,     1, 3, REVEAL_ASSET_CHEST },
    { 153000, 156000, REVEAL_PHASE_PROMPT,    2, 0, REVEAL_ASSET_NONE },
    { 156000, 176000, REVEAL_PHASE_COUNTDOWN, 2, 0, REVEAL_ASSET_NONE },
    { 176000, 186000, REVEAL_PHASE_IMAGE,     2, 1, REVEAL_ASSET_HEAD },
    { 186000, 196000, REVEAL_PHASE_BLACK,     2, 1, REVEAL_ASSET_NONE },
    { 196000, 206000, REVEAL_PHASE_IMAGE,     2, 2, REVEAL_ASSET_HEAD },
    { 206000, 216000, REVEAL_PHASE_BLACK,     2, 2, REVEAL_ASSET_NONE },
    { 216000, 226000, REVEAL_PHASE_IMAGE,     2, 3, REVEAL_ASSET_HEAD },
    { 226000, 229000, REVEAL_PHASE_END,       0, 0, REVEAL_ASSET_NONE },
};

static const interval_t sniper_intervals[] = {
    { 0,     3000,  REVEAL_PHASE_IMAGE, 0, 1, REVEAL_ASSET_PORTRAIT },
    { 3000,  6000,  REVEAL_PHASE_BLACK, 0, 1, REVEAL_ASSET_NONE },
    { 6000,  9000,  REVEAL_PHASE_IMAGE, 0, 2, REVEAL_ASSET_PORTRAIT },
    { 9000,  12000, REVEAL_PHASE_BLACK, 0, 2, REVEAL_ASSET_NONE },
    { 12000, 15000, REVEAL_PHASE_IMAGE, 0, 3, REVEAL_ASSET_PORTRAIT },
    { 15000, 18000, REVEAL_PHASE_BLACK, 0, 3, REVEAL_ASSET_NONE },
    { 18000, 21000, REVEAL_PHASE_IMAGE, 0, 4, REVEAL_ASSET_PORTRAIT },
    { 21000, 24000, REVEAL_PHASE_END,   0, 0, REVEAL_ASSET_NONE },
};

static int test_timeline(reveal_mode_t mode, const interval_t *intervals, unsigned count)
{
    reveal_flow_t flow;
    const uint64_t start = UINT64_C(4294967000);
    reveal_flow_init(&flow, mode);
    CHECK(reveal_flow_frame(&flow, start + 999999).phase == REVEAL_PHASE_WAIT);
    CHECK(reveal_flow_start(&flow, start));
    CHECK(!reveal_flow_start(&flow, start + 10));

    for (unsigned i = 0; i < count; i++) {
        const interval_t *expected = &intervals[i];
        reveal_asset_t asset = expected->light_asset;
        if (mode == REVEAL_MODE_STEP && expected->phase == REVEAL_PHASE_IMAGE) {
            asset = REVEAL_ASSET_HALF;
        }
        /* Sample both sides of every second and every phase boundary. */
        for (uint32_t second = expected->begin_ms; second < expected->end_ms; second += 1000) {
            for (unsigned edge = 0; edge < 2; edge++) {
                uint32_t elapsed = second + (edge ? 999 : 0);
                reveal_frame_t frame = reveal_flow_frame(&flow, start + elapsed);
                CHECK(frame.phase == expected->phase);
                CHECK(frame.stage == expected->stage);
                CHECK(frame.appearance == expected->appearance);
                CHECK(frame.asset == asset);
                uint8_t seconds = expected->phase == REVEAL_PHASE_COUNTDOWN
                    ? (expected->end_ms - second) / 1000 : 0;
                CHECK(frame.seconds == seconds);
            }
        }
    }
    uint32_t end = intervals[count - 1].end_ms;
    CHECK(reveal_flow_frame(&flow, start + end).phase == REVEAL_PHASE_RETURN);
    CHECK(reveal_flow_frame(&flow, start + end + 500000).phase == REVEAL_PHASE_RETURN);
    return 0;
}

static int test_cancel(reveal_mode_t mode, uint32_t elapsed, reveal_phase_t expected)
{
    reveal_flow_t flow;
    reveal_flow_init(&flow, mode);
    CHECK(reveal_flow_start(&flow, 1000));
    CHECK(reveal_flow_frame(&flow, 1000 + elapsed).phase == expected);
    reveal_flow_cancel(&flow);
    CHECK(reveal_flow_frame(&flow, 1000 + elapsed).phase == REVEAL_PHASE_INACTIVE);
    CHECK(reveal_flow_frame(&flow, 1000000).phase == REVEAL_PHASE_INACTIVE);
    CHECK(!reveal_flow_start(&flow, 1000000));
    reveal_flow_init(&flow, mode);
    CHECK(reveal_flow_frame(&flow, 2000000).phase == REVEAL_PHASE_WAIT);
    CHECK(reveal_flow_start(&flow, 2000000));
    CHECK(reveal_flow_frame(&flow, 2000000).phase ==
          (mode == REVEAL_MODE_SNIPER ? REVEAL_PHASE_IMAGE : REVEAL_PHASE_COUNTDOWN));
    return 0;
}

int main(void)
{
    int result = test_timeline(REVEAL_MODE_STEP, staged_intervals,
                               sizeof(staged_intervals) / sizeof(staged_intervals[0]));
    if (result) return result;
    result = test_timeline(REVEAL_MODE_LIGHT, staged_intervals,
                           sizeof(staged_intervals) / sizeof(staged_intervals[0]));
    if (result) return result;
    result = test_timeline(REVEAL_MODE_SNIPER, sniper_intervals,
                           sizeof(sniper_intervals) / sizeof(sniper_intervals[0]));
    if (result) return result;

    for (reveal_mode_t mode = REVEAL_MODE_STEP; mode <= REVEAL_MODE_LIGHT; mode++) {
        result = test_cancel(mode, 15000, REVEAL_PHASE_COUNTDOWN);
        if (result) return result;
        result = test_cancel(mode, 45000, REVEAL_PHASE_BLACK);
        if (result) return result;
        result = test_cancel(mode, 227000, REVEAL_PHASE_END);
        if (result) return result;
    }
    result = test_cancel(REVEAL_MODE_SNIPER, 3000, REVEAL_PHASE_BLACK);
    if (result) return result;
    result = test_cancel(REVEAL_MODE_SNIPER, 21000, REVEAL_PHASE_END);
    if (result) return result;

    reveal_flow_t flow;
    reveal_flow_init(&flow, REVEAL_MODE_LIGHT);
    CHECK(reveal_flow_start(&flow, 1000));
    /* A delayed timer jumps directly to the correct stage and remaining time. */
    reveal_frame_t frame = reveal_flow_frame(&flow, 1000 + 165600);
    CHECK(frame.phase == REVEAL_PHASE_COUNTDOWN && frame.stage == 2 && frame.seconds == 11);
    frame = reveal_flow_frame(&flow, 1000 + 226999);
    CHECK(frame.phase == REVEAL_PHASE_END);
    CHECK(reveal_flow_frame(&flow, 1000 + 229000).phase == REVEAL_PHASE_RETURN);

    /* Repeat model entry/cancellation with different modes and a fresh clock. */
    for (unsigned i = 0; i < 20; i++) {
        reveal_mode_t mode = (reveal_mode_t)(i % 3);
        uint64_t start = UINT64_C(4000000) + i * UINT64_C(300000);
        reveal_flow_init(&flow, mode);
        CHECK(reveal_flow_frame(&flow, start).phase == REVEAL_PHASE_WAIT);
        CHECK(reveal_flow_start(&flow, start));
        CHECK(reveal_flow_frame(&flow, start).phase ==
              (mode == REVEAL_MODE_SNIPER ? REVEAL_PHASE_IMAGE : REVEAL_PHASE_COUNTDOWN));
        reveal_flow_cancel(&flow);
        CHECK(reveal_flow_frame(&flow, start + 300000).phase == REVEAL_PHASE_INACTIVE);
    }
    return 0;
}
