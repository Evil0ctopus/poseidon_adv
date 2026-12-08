/* Native Unity tests for ir_learn_decode.cpp — the pure RMT-symbol → mark/space
 * µs flattener. No hardware: feeds synthetic symbol pairs and checks the
 * flattened durations, the end-of-frame stop, and the truncation cap. */
#include <unity.h>
#include "../../src/ir_learn_decode.cpp"

/* A short NEC-ish frame: header 9000/4500, one bit 560/1690, trailer 560 then
 * an end-of-frame zero. */
static const ir_edge_pair_t FRAME[] = {
    {9000, 1, 4500, 0},
    { 560, 1, 1690, 0},
    { 560, 1,    0, 0},   /* second duration 0 = end of frame */
};

static uint16_t make_sirc(uint16_t *timings, int bits, bool trailing_space)
{
    timings[0] = 2400;
    timings[1] = 600;
    for (int i = 0; i < bits; ++i) {
        timings[2 + i * 2] = 600;
        if (i < bits - 1) timings[3 + i * 2] = 600;
    }
    if (trailing_space) timings[2 + bits * 2] = 5000;
    return (uint16_t)(2 + bits * 2 - (trailing_space ? 0 : 1));
}

void setUp(void) {}
void tearDown(void) {}

static void test_flatten(void) {
    uint16_t out[16]; bool trunc = true;
    uint16_t n = ir_symbols_to_us(FRAME, 3, out, 16, &trunc);
    TEST_ASSERT_EQUAL_UINT16(5, n);
    TEST_ASSERT_FALSE(trunc);
    uint16_t expect[5] = {9000, 4500, 560, 1690, 560};
    for (int i = 0; i < 5; ++i) TEST_ASSERT_EQUAL_UINT16(expect[i], out[i]);
}

static void test_truncation(void) {
    uint16_t out[3]; bool trunc = false;
    uint16_t n = ir_symbols_to_us(FRAME, 3, out, 3, &trunc);
    TEST_ASSERT_EQUAL_UINT16(3, n);
    TEST_ASSERT_TRUE(trunc);
    TEST_ASSERT_EQUAL_UINT16(9000, out[0]);
    TEST_ASSERT_EQUAL_UINT16(4500, out[1]);
    TEST_ASSERT_EQUAL_UINT16( 560, out[2]);
}

static void test_sirc_supported_lengths_and_final_mark(void) {
    const int bit_lengths[] = {12, 15, 20};
    uint16_t timings[42];
    ir_decoded_t decoded;
    for (int bits : bit_lengths) {
        for (int trailing = 0; trailing <= 1; ++trailing) {
            uint16_t count = make_sirc(timings, bits, trailing != 0);
            TEST_ASSERT_TRUE(ir_decode_pulses(timings, count, &decoded));
            TEST_ASSERT_EQUAL(IR_PROTO_SONY, decoded.proto);
            TEST_ASSERT_EQUAL_UINT8(bits, decoded.bits);
        }
    }
}

static void test_sirc_rejects_bad_length_and_inter_bit_space(void) {
    uint16_t timings[42];
    ir_decoded_t decoded;

    uint16_t count = make_sirc(timings, 13, false);
    TEST_ASSERT_FALSE(ir_decode_pulses(timings, count, &decoded));

    count = make_sirc(timings, 12, true);
    timings[3] = 3000;
    TEST_ASSERT_FALSE(ir_decode_pulses(timings, count, &decoded));

    count = make_sirc(timings, 12, true);
    timings[count - 1] = 5000;
    TEST_ASSERT_TRUE(ir_decode_pulses(timings, count, &decoded));
}

int main(int, char **) {
    UNITY_BEGIN();
    RUN_TEST(test_flatten);
    RUN_TEST(test_truncation);
    RUN_TEST(test_sirc_supported_lengths_and_final_mark);
    RUN_TEST(test_sirc_rejects_bad_length_and_inter_bit_space);
    return UNITY_END();
}
