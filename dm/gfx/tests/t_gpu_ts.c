// What counter timestamp reports record (nvn_gpu_ts.h): per segment for every game unless the profile's gpu_timestamps or DM_NVN_GPU_TS says otherwise.
#include "../nvn/nvn_gpu_ts.h"
#include <stdio.h>

static int checks, fails;
#define CHECK(c, why) do { checks++; if (!(c)) { fails++; fprintf(stderr, "FAIL: %s\n", why); } } while (0)

int main(void) {
    int from = -1;
    // no row, no switch: the host's default is per segment (what the console records)
    CHECK(nvn_gpu_ts_segment(NULL, NVN_GPU_TS_UNSET, &from) == 1 && from == NVN_GPU_TS_FROM_HOST, "no row: segment from the host's default");
    CHECK(nvn_gpu_ts_segment("", NVN_GPU_TS_UNSET, &from) == 1 && from == NVN_GPU_TS_FROM_HOST, "empty switch is not set");
    // a row forces its mode
    CHECK(nvn_gpu_ts_segment(NULL, NVN_GPU_TS_SEGMENT, &from) == 1 && from == NVN_GPU_TS_FROM_PROFILE, "segment row");
    CHECK(nvn_gpu_ts_segment(NULL, NVN_GPU_TS_SUBMISSION, &from) == 0 && from == NVN_GPU_TS_FROM_PROFILE, "submission row forces the old timestamps");
    // an unknown profile value (a newer profile.bin) falls back to the host's default
    CHECK(nvn_gpu_ts_segment(NULL, 7, &from) == 1 && from == NVN_GPU_TS_FROM_HOST, "unknown profile value");
    // the switch wins over both; any value other than segment is submission, as before
    CHECK(nvn_gpu_ts_segment("submission", NVN_GPU_TS_UNSET, &from) == 0 && from == NVN_GPU_TS_FROM_ENV, "switch submission over the default");
    CHECK(nvn_gpu_ts_segment("submission", NVN_GPU_TS_SEGMENT, NULL) == 0, "switch submission over a segment row");
    CHECK(nvn_gpu_ts_segment("segment", NVN_GPU_TS_SUBMISSION, NULL) == 1, "switch segment over a submission row");
    CHECK(nvn_gpu_ts_segment("1", NVN_GPU_TS_UNSET, NULL) == 0, "other switch values are submission");
    CHECK(!strcmp(nvn_gpu_ts_from_name(NVN_GPU_TS_FROM_HOST), "the host's default"), "log source name");
    // PEANUTS: value reports carry the GPU time only when DM_NVN_REPORT_VALUE_TS is exactly 1
    CHECK(!nvn_report_value_ts(NULL) && !nvn_report_value_ts("") && !nvn_report_value_ts("0"), "value report timestamps off by default");
    CHECK(nvn_report_value_ts("1") && !nvn_report_value_ts("10") && !nvn_report_value_ts("yes"), "value report timestamps on with 1 only");
    printf("gpu timestamps: %d checks, %d failed\n", checks, fails);
    return fails != 0;
}
