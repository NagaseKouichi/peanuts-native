// What a counter timestamp report (nvnCommandBufferReportCounter, TIMESTAMP / TIMESTAMP_TOP) records, on both replays (vka_exec.c seg_ts, nvn_mtl.m seg_ts).
// On hardware a report is written when the GPU reaches it, so two reports of one submission bracket the GPU work between them: "segment", each report gets the GPU time of
// its place in the submission. "submission" gives every report of a submission the time the whole submission completed (the host's default until 0.1.11), which reads 0 for
// a game that times its GPU work between two reports of one submission and the time between completions for one whose reports span submissions.
// Segment is the default for every game: it is what the console records, and a submission with one report reads the same either way. The profile key gpu_timestamps
// (dm/games/README.md) forces either one (profile value 1 segment, 2 submission, 0 not set), and DM_NVN_GPU_TS=segment / submission wins over both for one run.
// Pure, so that the unit test (dm/gfx/tests/t_gpu_ts.c) checks it without a GPU
#pragma once
#include <string.h>

enum { NVN_GPU_TS_UNSET = 0, NVN_GPU_TS_SEGMENT = 1, NVN_GPU_TS_SUBMISSION = 2 };   // the profile's gpu_timestamps (DM_GAME_GPU_TS_SEGMENT)
enum { NVN_GPU_TS_FROM_HOST, NVN_GPU_TS_FROM_PROFILE, NVN_GPU_TS_FROM_ENV };

// 1 = per segment, 0 = per submission. env: DM_NVN_GPU_TS (NULL or empty: not set; any other value than "segment" is submission, as before); profile: the profile's value.
// *from (may be NULL): which of the three decided
static inline int nvn_gpu_ts_segment(const char *env, unsigned profile, int *from) {
    int f, seg;
    if (env && *env) { f = NVN_GPU_TS_FROM_ENV; seg = !strcmp(env, "segment"); }
    else if (profile == NVN_GPU_TS_SEGMENT || profile == NVN_GPU_TS_SUBMISSION) { f = NVN_GPU_TS_FROM_PROFILE; seg = profile == NVN_GPU_TS_SEGMENT; }
    else { f = NVN_GPU_TS_FROM_HOST; seg = 1; }
    if (from) *from = f;
    return seg;
}
static inline const char *nvn_gpu_ts_from_name(int from) {
    return from == NVN_GPU_TS_FROM_ENV ? "DM_NVN_GPU_TS" : from == NVN_GPU_TS_FROM_PROFILE ? "the profile's gpu_timestamps" : "the host's default";
}
// PEANUTS: DM_NVN_REPORT_VALUE_TS=1: a value report (nvnCommandBufferReportValue) also records the GPU time at +8, as a timestamp counter report does (off by default:
// a game that packs value reports 4 bytes apart would have its next word overwritten). For a game whose renderer subtracts +8 of two value reports to time its GPU work
static inline int nvn_report_value_ts(const char *env) { return env && env[0] == '1' && !env[1]; }
