// Automatic defaults by driver (dm/gfx/vk_android/vka_auto.h): which switches Auto sets on Qualcomm's driver, an old Qualcomm driver and Turnip, that the profile- and
// feature-dependent ones need their condition, and the "[auto]" log line's form
#include <stdio.h>
#include <string.h>
#include "../../gfx/vk_android/vka_auto.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const char *val(const vka_auto_rule *r, int n, const char *key) {
    for (int i = 0; i < n; i++) if (!strcmp(r[i].key, key)) return r[i].val;
    return NULL;
}

int main(void) {
    vka_auto_rule r[16]; int n;
    const char *v;
    char b0[256];   // PEANUTS: push_desc_qcom_old line

    // Turnip: the Turnip rules only
    n = vka_auto_rules(&(vka_auto_in){.driver_id = VKA_DRV_TURNIP, .mesh_ext = 1, .vin_dyn_ext = 1, .prof_one_lane = 1, .prof_prepass_cut = 1, .prof_push_desc_off = 1}, r, 16);   // PEANUTS: push_desc_qcom_old
    CHECK((v = val(r, n, "DM_VK_PSO_SLOTS")) && !strcmp(v, "1"), "Turnip: one compile slot");
    CHECK((v = val(r, n, "DM_VK_PRESENT_GATE_WAIT")) && !strcmp(v, "30"), "Turnip: 30 ms present gate wait");
    CHECK((v = val(r, n, "DM_VK_ZSHARE_MAX_MB")) && !strcmp(v, "0"), "Turnip: no color zero-share limit");
    CHECK((v = val(r, n, "DM_VK_FSR3_WAVE")) && !strcmp(v, "1"), "Turnip: FSR 3.1 quad shuffles");
    CHECK((v = val(r, n, "DM_VK_SUBGROUP_GS")) && !strcmp(v, "0"), "Turnip: one-lane geometry subgroups");
    CHECK((v = val(r, n, "DM_VK_SHUFFLE_LDS")) && !strcmp(v, "1"), "Turnip: shuffles through workgroup memory");
    CHECK((v = val(r, n, "DM_VK_QUAD_SHFL")) && !strcmp(v, "1"), "Turnip: quad shuffles as quad operations");   // PEANUTS
    CHECK((v = val(r, n, "DM_VK_CS_WARM")) && !strcmp(v, "1"), "Turnip: the compute warm-up");   // PEANUTS
    CHECK(!val(r, n, "DM_VK_MESH") && !val(r, n, "DM_VK_GS_FILL") && !val(r, n, "DM_VK_ONE_LANE") && !val(r, n, "DM_VK_PREWARM") && !val(r, n, "DM_VK_DYN_FILTER") && !val(r, n, "DM_VK_SUBGROUP_PIN"),   // PEANUTS(upstream-candidate); PEANUTS: DM_VK_SUBGROUP_PIN
          "Turnip: no Qualcomm rule");
    CHECK(!val(r, n, "DM_VK_DEPTH_ONLY_BLEND"), "Turnip: draws that write no colour drawn as asked");   // PEANUTS: DM_VK_DEPTH_ONLY_BLEND
    CHECK((v = val(r, n, "DM_VK_PUSH_DELTA")) && !strcmp(v, "1"), "Turnip: partial pushes");   // PEANUTS: #503
    CHECK(!val(r, n, "DM_VK_PUSH_DESC"), "Turnip: push descriptors stay on with the profile's push_desc_qcom_old off");   // PEANUTS
    CHECK(!val(r, n, "DM_VK_DESC_LOCK"), "Turnip: descriptor writes not serialized");   // PEANUTS: DM_VK_DESC_LOCK
    CHECK(n == 9, "Turnip: 9 rules, got %d", n);   // PEANUTS: 9 (DM_VK_QUAD_SHFL, DM_VK_CS_WARM, DM_VK_PUSH_DELTA)

    // Qualcomm's driver (512.800 or later), mesh draws through compute, profile with every key
    n = vka_auto_rules(&(vka_auto_in){.driver_id = VKA_DRV_QCOM, .mesh_ext = 1, .memu = 1, .vin_dyn_ext = 1, .prof_one_lane = 2, .prof_prepass_cut = 3, .prof_push_desc_off = 1}, r, 16);   // PEANUTS: push_desc_qcom_old
    CHECK((v = val(r, n, "DM_VK_MESH")) && !strcmp(v, "0"), "Qualcomm: mesh extension off");
    CHECK((v = val(r, n, "DM_VK_GS_FILL")) && !strcmp(v, "1"), "Qualcomm: GS fill");
    CHECK(!val(r, n, "DM_VK_DEPTH_ONLY_BLEND"), "Qualcomm 512.800 or later: draws that write no colour drawn as asked");   // PEANUTS: DM_VK_DEPTH_ONLY_BLEND before 512.800 only
    CHECK((v = val(r, n, "DM_VK_ONE_LANE")) && !strcmp(v, "1"), "Qualcomm: profile's one-lane shaders");
    CHECK(!val(r, n, "DM_VK_MESH_PREPASS_SKIP"), "Qualcomm through compute: the prepass cut does not apply");
    CHECK(!val(r, n, "DM_VK_PUSH_DESC"), "Qualcomm 512.800+: push descriptors stay on with the profile's push_desc_qcom_old off");   // PEANUTS
    CHECK(!val(r, n, "DM_VK_DESC_LOCK"), "Qualcomm 512.800+: descriptor writes not serialized");   // PEANUTS: DM_VK_DESC_LOCK
    CHECK(!val(r, n, "DM_VK_PREWARM") && !val(r, n, "DM_VK_VIN_DYN") && !val(r, n, "DM_VK_DYN_FILTER") && !val(r, n, "DM_VK_PSO_SLOTS") && !val(r, n, "DM_VK_CS_WARM") && !val(r, n, "DM_VK_QUAD_SHFL"), "Qualcomm 512.800+: no old-driver or Turnip rule");   // PEANUTS(upstream-candidate): DM_VK_DYN_FILTER, DM_VK_CS_WARM, DM_VK_QUAD_SHFL
    // ... with its mesh shaders (DM_VK_MESH=1): the prepass cut is on
    n = vka_auto_rules(&(vka_auto_in){.driver_id = VKA_DRV_QCOM, .mesh_ext = 1, .prof_prepass_cut = 3}, r, 16);
    CHECK((v = val(r, n, "DM_VK_MESH_PREPASS_SKIP")) && !strcmp(v, "1"), "Qualcomm with mesh shaders: prepass cut");
    // ... a profile without those keys and a device without the mesh extension: only GS fill (and partial pushes, PEANUTS: #503)
    n = vka_auto_rules(&(vka_auto_in){.driver_id = VKA_DRV_QCOM, .memu = 1}, r, 16);
    CHECK(n == 5 && val(r, n, "DM_VK_GS_FILL") && (v = val(r, n, "DM_VK_PUSH_DELTA")) && !strcmp(v, "1"), "Qualcomm, no mesh extension, empty profile: GS fill, push delta, declared image formats off, scaled vertex formats converted and no subgroup pinning only (%d)", n);   // PEANUTS: #503, DM_VK_IMG_DECL, DM_VK_VIN_SCALED_CVT, DM_VK_SUBGROUP_PIN
    CHECK((v = val(r, n, "DM_VK_SUBGROUP_PIN")) && !strcmp(v, "0"), "Qualcomm: subgroup sizes not pinned (its compiler crashes on pinned compute subgroup shaders)");   // PEANUTS
    CHECK((v = val(r, n, "DM_VK_VIN_SCALED_CVT")) && !strcmp(v, "1"), "Qualcomm: integers read as floats converted in the vertex shader");   // PEANUTS
    CHECK((v = val(r, n, "DM_VK_IMG_DECL")) && !strcmp(v, "0"), "Qualcomm: shader images not viewed in their declared format");   // PEANUTS

    // Qualcomm before 512.800: prewarm off, vertex input in the pipeline (only where the device has the dynamic state)
    n = vka_auto_rules(&(vka_auto_in){.driver_id = VKA_DRV_QCOM, .qcom_old = 1, .vin_dyn_ext = 1, .memu = 1}, r, 16);
    CHECK((v = val(r, n, "DM_VK_PREWARM")) && !strcmp(v, "0"), "old Qualcomm: no prewarm");
    CHECK((v = val(r, n, "DM_VK_VIN_DYN")) && !strcmp(v, "0"), "old Qualcomm: vertex input dynamic state off");
    CHECK((v = val(r, n, "DM_VK_DYN_FILTER")) && !strcmp(v, "0"), "old Qualcomm: dynamic state filter off");   // PEANUTS(upstream-candidate)
    CHECK((v = val(r, n, "DM_VK_DEPTH_ONLY_BLEND")) && !strcmp(v, "1"), "old Qualcomm: draws that write no colour blend their targets");   // PEANUTS
    CHECK((v = val(r, n, "DM_VK_DESC_LOCK")) && !strcmp(v, "1"), "old Qualcomm: descriptor writes one thread at a time, whatever the profile");   // PEANUTS: DM_VK_DESC_LOCK
    n = vka_auto_rules(&(vka_auto_in){.driver_id = VKA_DRV_QCOM, .qcom_old = 1, .memu = 1}, r, 16);
    CHECK(!val(r, n, "DM_VK_VIN_DYN"), "old Qualcomm without the extension: nothing to turn off");
    // PEANUTS begin: push descriptors off for layouts only with the profile's push_desc_qcom_old off (#888); a profile without it keeps them on, as before the switch
    CHECK(!val(r, n, "DM_VK_PUSH_DESC"), "old Qualcomm, profile without push_desc_qcom_old: push descriptors stay on");
    CHECK(n == 9 && (v = val(r, n, "DM_VK_DEPTH_ONLY_BLEND")) && !strcmp(v, "1") && val(r, n, "DM_VK_DESC_LOCK"), "old Qualcomm, empty profile: 9 rules with the depth-only blend and the descriptor lock, got %d", n);   // PEANUTS: DM_VK_DEPTH_ONLY_BLEND, DM_VK_DESC_LOCK (prewarm, dynamic filter, depth-only blend, descriptor lock, GS fill, declared image formats off, scaled vertex formats converted, no subgroup pinning, push delta)
    int n0 = n;
    n = vka_auto_rules(&(vka_auto_in){.driver_id = VKA_DRV_QCOM, .qcom_old = 1, .memu = 1, .prof_push_desc_off = 1}, r, 16);
    CHECK((v = val(r, n, "DM_VK_PUSH_DESC")) && !strcmp(v, "0") && n == n0 + 1, "old Qualcomm, push_desc_qcom_old off: push descriptors off for layouts (%d rules, %d without)", n, n0);
    CHECK(n == 10 && val(r, n, "DM_VK_DEPTH_ONLY_BLEND") && val(r, n, "DM_VK_DESC_LOCK"), "old Qualcomm, push_desc_qcom_old off: the depth-only blend and the descriptor lock as well, 10 rules, got %d", n);   // PEANUTS: DM_VK_DEPTH_ONLY_BLEND does not depend on the key
    vka_auto_line(b0, sizeof b0, &r[n - 1], VKA_DRV_QCOM, "");
    CHECK(!strcmp(b0, "[auto] DM_VK_PUSH_DESC=0 because driver_id=8 (?), driver version before 512.800, the profile's push_desc_qcom_old off"), "push_desc line: %s", b0);
    // PEANUTS end

    // PEANUTS begin: which driver versions are "Qualcomm before 512.800" (vka_qcom_old, V.qcom_old in vka_dev.c): driverID 8 and 512.x below 512.800 only
    CHECK(vka_qcom_old(VKA_DRV_QCOM, 0x802a4000u), "512.676.0 (AYN Thor, Adreno 740) is old");
    CHECK(vka_qcom_old(VKA_DRV_QCOM, 512u << 22 | 676u << 12 | 53u), "512.676.53 is old");
    CHECK(vka_qcom_old(VKA_DRV_QCOM, 0x802fa029u), "512.762.41 (Snapdragon 8 Gen 3) is old");
    CHECK(vka_qcom_old(VKA_DRV_QCOM, 512u << 22 | 799u << 12 | 0xfffu), "512.799.4095 is old");
    CHECK(vka_qcom_old(VKA_DRV_QCOM, 512u << 22), "512.0.0 is old");
    CHECK(!vka_qcom_old(VKA_DRV_QCOM, 512u << 22 | 800u << 12), "512.800.0 is not");
    CHECK(!vka_qcom_old(VKA_DRV_QCOM, 512u << 22 | 863u << 12 | 7u), "512.863.7 is not");
    CHECK(!vka_qcom_old(VKA_DRV_QCOM, 512u << 22 | 1023u << 12), "512.1023 is not");
    CHECK(!vka_qcom_old(VKA_DRV_QCOM, 511u << 22 | 676u << 12) && !vka_qcom_old(VKA_DRV_QCOM, 513u << 22 | 676u << 12) && !vka_qcom_old(VKA_DRV_QCOM, 842u << 22 | 8u << 12), "another major is not");
    CHECK(!vka_qcom_old(VKA_DRV_TURNIP, 0x802a4000u) && !vka_qcom_old(9, 0x802a4000u) && !vka_qcom_old(0, 0x802a4000u), "another driver with the same version number is not");
    CHECK(!vka_qcom_old(VKA_DRV_TURNIP, 0x06802063u), "Turnip T30 is not");
    vka_qcom_version(0x802fa029u, b0, sizeof b0);
    CHECK(!strcmp(b0, "512.762.41"), "version as written: %s", b0);
    n = vka_auto_rules(&(vka_auto_in){.driver_id = VKA_DRV_QCOM, .qcom_old = vka_qcom_old(VKA_DRV_QCOM, 0x802a4000u), .memu = 1}, r, 16);
    for (int i = 0; i < n; i++) if (!strcmp(r[i].key, "DM_VK_DESC_LOCK")) vka_auto_line(b0, sizeof b0, &r[i], VKA_DRV_QCOM, "Qualcomm Technologies Inc. Adreno Vulkan Driver");
    CHECK(!strcmp(b0, "[auto] DM_VK_DESC_LOCK=1 because driver_id=8 (Qualcomm Technologies Inc. Adreno Vulkan Driver), driver version before 512.800"), "descriptor lock line: %s", b0);
    n = vka_auto_rules(&(vka_auto_in){.driver_id = VKA_DRV_QCOM, .qcom_old = vka_qcom_old(VKA_DRV_QCOM, 512u << 22 | 863u << 12), .memu = 1}, r, 16);
    CHECK(!val(r, n, "DM_VK_DESC_LOCK"), "512.863: no descriptor lock");
    // PEANUTS end

    // Another driver (Mali, 9): nothing; the cap on the output is kept
    CHECK(vka_auto_rules(&(vka_auto_in){.driver_id = 9, .mesh_ext = 1, .vin_dyn_ext = 1, .prof_one_lane = 1, .prof_prepass_cut = 1, .prof_push_desc_off = 1}, r, 16) == 0, "other driver: no rule");   // PEANUTS: push_desc_qcom_old
    CHECK(vka_auto_rules(&(vka_auto_in){.driver_id = VKA_DRV_TURNIP}, r, 2) == 2, "at most max rules");

    // The line
    char b[256];
    n = vka_auto_rules(&(vka_auto_in){.driver_id = VKA_DRV_TURNIP}, r, 16);
    vka_auto_line(b, sizeof b, &r[0], VKA_DRV_TURNIP, "turnip Mesa driver");
    CHECK(!strcmp(b, "[auto] DM_VK_PSO_SLOTS=1 because driver_id=18 (turnip Mesa driver)"), "line: %s", b);
    n = vka_auto_rules(&(vka_auto_in){.driver_id = VKA_DRV_QCOM, .qcom_old = 1, .memu = 1}, r, 16);
    vka_auto_line(b, sizeof b, &r[0], VKA_DRV_QCOM, "");
    CHECK(!strcmp(b, "[auto] DM_VK_PREWARM=0 because driver_id=8 (?), driver version before 512.800"), "line with a reason, no name: %s", b);

    printf("t_android_auto: %s\n", fails ? "FAILED" : "ok");
    return fails != 0;
}
