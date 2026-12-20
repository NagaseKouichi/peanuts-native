// PEANUTS begin: restricted reviewed memory-row evaluator and dynamic timing extensions.
// PEANUTS: reviewed FPSLocker Warehouse operations; no runtime YAML or
// arbitrary expression evaluation.
#ifndef DM_FPSLOCKER_ROWS_H
#define DM_FPSLOCKER_ROWS_H
#include <errno.h>
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#define FPW_MAX_ROWS 16
#define FPW_SPEC_SIZE 4096
struct fpw_row {
  uint64_t offset, chain[4]; // Four offsets after the module-relative pointer.
  unsigned nchain, kind, copies, direct, aux;
  union { // PEANUTS: keep integer tick scales exact.
    float a;
    uint32_t ticks;
  };
  union { // PEANUTS: an elapsed tick row has an exact integer ceiling.
    float b;
    uint32_t ticks_max;
  };
};
struct fpw_rows {
  struct fpw_row row[FPW_MAX_ROWS];
  unsigned n;
};
static inline int fpw_hex(const char *s, uint64_t *v) {
  if (strncmp(s, "0x", 2) || !s[2])
    return 0;
  for (const char *p = s + 2; *p; p++)
    if (!strchr("0123456789abcdefABCDEF", *p))
      return 0;
  errno = 0;
  char *end;
  *v = strtoull(s, &end, 16);
  return !errno && !*end;
}
static inline int fpw_factors(char *s, float *a, float *b) {
  char *end;
  errno = 0;
  *a = strtof(s, &end);
  if (errno || *end != ':' || !isfinite(*a) || *a < 0)
    return 0;
  *b = strtof(end + 1, &end);
  return !errno && !*end && isfinite(*b) && *b > 0;
}
static inline int fpw_parse(const char *spec, const char *build,
                            struct fpw_rows *out) {
  struct fpw_rows result = {0};
  char buf[FPW_SPEC_SIZE];
  if (!spec || !*spec) {
    *out = result;
    return 0;
  }
  if (strlen(spec) >= sizeof buf)
    return -1;
  strcpy(buf, spec);
  char *save = NULL;
  for (char *row = strtok_r(buf, ";", &save); row;
       row = strtok_r(NULL, ";", &save)) {
    char *f[5], *p = row;
    for (unsigned i = 0; i < 5; i++) {
      f[i] = p;
      char *comma = strchr(p, ',');
      if (i < 4) {
        if (!comma)
          return -1;
        *comma = 0;
        p = comma + 1;
      } else if (comma)
        return -1;
    }
    size_t n = strlen(f[0]);
    if (n < 28 || n > 64)
      return -1;
    for (size_t i = 0; i < n; i++)
      if (!strchr("0123456789abcdef", f[0][i]))
        return -1;
    struct fpw_row r = {0};
    // Integer constants, reciprocal elapsed FPS and 32-bit state caps extend
    // the same reviewed row format; none evaluates an arbitrary expression.
    const char *kinds[] = {"zero_i32",         "target_f32",
                           "frame_ms_f32",     "frame_ms2_f32",
                           "vsync_u32",        "inverse_f32",
                           "frame_scaled_f32", "target_scaled_f32",
                           "time_ratio_f32",   "flag_cap_u8", "target_i32", "zero_u16",
                           "time_step_pair_f32", "constant_i32",
                           "elapsed_fps_f32", "flag_cap_u32_gt", "step_ticks_u32", // PEANUTS: integer fixed step
                           "target_offset_f32", "frame_offset_ms_f32", // PEANUTS: (fps + a) * b and b * 1000 / (fps + a)
                           "vsync_index_u32", // PEANUTS: 60 / fps - 1, a vsync count's index (Kirby Star Allies: 0 for 60, 1 for 30, 3 for 15)
                           "vsync_floor_u32", // PEANUTS: Use a 60 Hz integer engine interval of at least one.
                           "zero_u8"}; // PEANUTS: one byte cleared, at any alignment (fpw_apply_bytes): INAZUMA ELEVEN: Victory Road's FPS lock flag
    for (unsigned i = 0; i < sizeof kinds / sizeof *kinds; i++)
      if (!strcmp(f[1], kinds[i]))
        r.kind = i + 1;
    if (!r.kind)
      return -1;
    char *path = f[2];
    r.aux = *path == '%';
    r.direct = r.aux || *path == '@';
    if (r.direct)
      path++;
    char *slash = strchr(path, '/');
    if (slash)
      *slash = 0;
    if (!fpw_hex(path, &r.offset) || (!r.aux && !r.offset) ||
        (r.offset & (r.direct ? (r.kind == 22 ? 0 : 3) : 7)))   // PEANUTS: a zero_u8 field at any byte
      return -1;
    if (r.direct && slash)
      return -1;
    while (slash) {
      path = slash + 1;
      slash = strchr(path, '/');
      if (slash)
        *slash = 0;
      if (r.nchain == sizeof r.chain / sizeof *r.chain ||
          !fpw_hex(path, &r.chain[r.nchain]))
        return -1;
      r.nchain++;
    }
    r.copies = !strcmp(f[3], "1") ? 1 : !strcmp(f[3], "2") ? 2 : 0;
    if (!r.copies || (r.kind == 13 && r.copies != 1) ||
        (r.kind == 13 && r.direct && (r.offset & 7)))
      return -1;
    if (r.kind == 17) { // PEANUTS: ticks per second, then 1 for a fixed step or the maximum elapsed step in ticks.
      size_t digits = strspn(f[4], "0123456789");
      if (!digits || f[4][digits] != ':')
        return -1;
      const char *max = f[4] + digits + 1;
      if (!*max || max[strspn(max, "0123456789")])
        return -1;
      errno = 0;
      unsigned long long ticks = strtoull(f[4], NULL, 10);
      unsigned long long ceiling = strtoull(max, NULL, 10);
      if (errno || ticks < 120 || ticks > UINT32_MAX ||
          (ceiling != 1 && (ceiling < ticks / 15 || ceiling > ticks)))
        return -1;
      r.ticks = (uint32_t)ticks;
      r.ticks_max = (uint32_t)ceiling;
    } else if ((r.kind >= 6 && r.kind <= 10) || (r.kind >= 13 && r.kind != 20 && r.kind != 21 && r.kind != 22)) { // PEANUTS: Integer vsync rows take no factors
      if (!fpw_factors(f[4], &r.a, &r.b) ||
          (r.kind != 10 && r.kind != 14 && r.kind != 16 && r.a == 0))
        return -1;
      if ((r.kind == 14 || r.kind == 16) &&
          (r.a > 16777215 || truncf(r.a) != r.a))
        return -1;
      // PEANUTS: an offset added to the rate keeps fps + a above zero for every
      // supported rate (15 to 120)
      if ((r.kind == 18 || r.kind == 19) && (r.a <= -15 || r.a > 1000 || r.b == 0))
        return -1;
      if ((r.kind == 10 || r.kind == 16) &&
          (r.b < 15 || r.b > 120 || truncf(r.b) != r.b))
        return -1;
    } else if (strcmp(f[4], "0"))
      return -1;
    if (strcmp(f[0], build))
      continue;
    if (result.n == FPW_MAX_ROWS)
      return -1;
    result.row[result.n++] = r;
  }
  *out = result;
  return (int)result.n;
}
typedef int (*fpw_read_fn)(uint64_t, void *, size_t);
typedef void (*fpw_write_fn)(uint64_t, uint32_t);
typedef void (*fpw_write16_fn)(uint64_t, uint16_t);
typedef void (*fpw_write64_fn)(uint64_t, uint64_t);
/* Five-frame time sampling and the ratio/seconds pair follow MacNativeGames'
 * Wonder runtime/game_patches_wonder.c, commit f7fda5e32a532e5101fee10c2a1fb5c207d6056c.
 *
 * MIT License
 * Copyright (c) 2026 MacNativeGames contributors
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in all
 * copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
 * AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
 * SOFTWARE.
 */
struct fpw_step_filter {
  double sample[5];
  double carry;
  unsigned count, next;
};
#define FPW_STEP_SNAP 0.1   // PEANUTS: fpw_step_whole: a pair step within 10 % of 1/fps is published in whole frames, with the difference carried
// A pause or an invalid interval clears history and leaves the current pair.
static inline int fpw_step_filter_push(struct fpw_step_filter *filter,
                                       double elapsed, double *step) {
  if (!isfinite(elapsed) || elapsed < .001 || elapsed > .25) {
    filter->count = filter->next = 0;
    filter->carry = 0;
    return 0;
  }
  filter->sample[filter->next] = elapsed;
  filter->next = (filter->next + 1) % 5;
  if (filter->count < 5)
    filter->count++;
  double total = 0;
  for (unsigned i = 0; i < filter->count; i++)
    total += filter->sample[i];
  *step = total / filter->count;
  return 1;
}
// PEANUTS: Wonder truncates the ratio to whole frames, so 0.98 becomes 0 (#533).
// Carry the rounding difference so a phone holding about 55 fps at a 60 fps target
// still advances the game clock in real time. Bound the debt from fast frames.
static inline void fpw_step_whole(struct fpw_step_filter *filter, int fps,
                                  double *step) {
  if (fps < 15 || fps > 120) {
    filter->carry = 0;
    return;
  }
  double nominal = 1.0 / fps;
  if (fabs(*step - nominal) > nominal * FPW_STEP_SNAP) {
    filter->carry = 0;
    return;
  }
  double total = *step + filter->carry;
  *step = fmax(1.0, round(total / nominal)) * nominal;
  filter->carry = fmax(-nominal, fmin(nominal, total - *step));
}
static inline int fpw_rate_ok(const struct fpw_rows *rows, int fps) {
  if (fps < 15 || fps > 120)
    return 0;
  for (unsigned i = 0; i < rows->n; i++)
    if ((rows->row[i].kind == 5 || rows->row[i].kind == 20) && 60 % fps) // PEANUTS: vsync_index_u32
      return 0;
  return 1;
}
// PEANUTS: the seconds a time_step_pair_f32 row publishes for this frame (fpw_apply_context_storage); 0 without such a row, or with no step to publish.
static inline double fpw_pair_seconds(const struct fpw_rows *rows, int fps,
                                      double pair_elapsed) {
  if (!fpw_rate_ok(rows, fps) || !isfinite(pair_elapsed) || pair_elapsed <= 0)
    return 0;
  for (unsigned i = 0; i < rows->n; i++)
    if (rows->row[i].kind == 13)
      return pair_elapsed > rows->row[i].b ? rows->row[i].b : pair_elapsed;
  return 0;
}
// PEANUTS: Apply the time-step ceiling even if the nominal floor exceeds it.
static inline double fpw_clamp_step(double elapsed, double floor, double ceiling) {
  if (elapsed < floor)
    elapsed = floor;
  return elapsed > ceiling ? ceiling : elapsed;
}
static inline uint64_t fpw_address(const struct fpw_row *r, uint64_t base,
                                   uint64_t aux, fpw_read_fn read) {
  uint64_t p = r->aux ? aux : base;
  if (!p || r->offset > UINT64_MAX - p)
    return 0;
  p += r->offset;
  if (!r->direct) {
    if (!read(p, &p, 8) || !p)
      return 0;
    for (unsigned k = 0; k < r->nchain; k++) {
      if (r->chain[k] > UINT64_MAX - p)
        return 0;
      p += r->chain[k];
      if (k + 1 < r->nchain && (!read(p, &p, 8) || !p))
        return 0;
    }
  }
  return p;
}
static inline int fpw_effective_cap(const struct fpw_rows *rows, uint64_t base,
                                    uint64_t aux, int fps, fpw_read_fn read) {
  for (unsigned i = 0; i < rows->n; i++) {
    const struct fpw_row *r = &rows->row[i];
    if (r->kind != 10 && r->kind != 16)
      continue;
    uint64_t a = fpw_address(r, base, aux, read);
    uint32_t v = 0;
    if (a && read(a, &v, r->kind == 16 ? 4 : 1) &&
        (r->kind == 16 ? v > (unsigned)r->a : v == (unsigned)r->a))
      fps = (int)r->b;
  }
  return fps;
}
static inline unsigned fpw_apply_context_storage(const struct fpw_rows *rows,
                                         uint64_t base, uint64_t aux, int fps,
                                         double elapsed, double pair_elapsed,
                                         fpw_read_fn read, fpw_write_fn write,
                                         fpw_write16_fn write16, fpw_write64_fn write64) {
  if (!fpw_rate_ok(rows, fps))
    return 0;
  unsigned applied = 0;
  for (unsigned i = 0; i < rows->n; i++) {
    const struct fpw_row *r = &rows->row[i];
    if (r->kind == 10 || r->kind == 16 || r->kind == 22)   // PEANUTS: zero_u8: fpw_apply_bytes
      continue;
    uint64_t ptr = fpw_address(r, base, aux, read);
    if (r->kind == 13) {
      uint64_t cur;
      if (!write64 || !ptr || (ptr & 7) || ptr > UINT64_MAX - 8 ||
          !isfinite(pair_elapsed) || pair_elapsed <= 0 || !read(ptr, &cur, 8))
        continue;
      double held = pair_elapsed > r->b ? r->b : pair_elapsed;
      float seconds = (float)held;
      float ratio = (float)(held * r->a);
      if (!isfinite(seconds) || !isfinite(ratio))
        continue;
      uint32_t lo, hi;
      memcpy(&lo, &ratio, 4); memcpy(&hi, &seconds, 4);
      uint64_t value = (uint64_t)lo | ((uint64_t)hi << 32);
      if (cur != value) { write64(ptr, value); applied++; }
      continue;
    }
    if (r->kind == 12) {
      uint16_t cur[2];
      if (!write16 || !ptr || (ptr & 1) || ptr > UINT64_MAX - r->copies * 2 ||
          !read(ptr, cur, r->copies * 2)) continue;
      for (unsigned c = 0; c < r->copies; c++)
        if (cur[c]) { write16(ptr + c * 2, 0); applied++; }
      continue;
    }
    uint32_t cur[2];
    if (!ptr || (ptr & 3) || ptr > UINT64_MAX - r->copies * 4 ||
        !read(ptr, cur, r->copies * 4))
      continue;
    uint32_t value = 0;
    if (r->kind == 14)
      value = (uint32_t)r->a;
    else if (r->kind == 17) { // PEANUTS: integer ticks per frame
      value = r->ticks / (unsigned)fps;
      if (r->ticks_max > 1 && isfinite(elapsed) && elapsed > 0) {
        double measured = elapsed * r->ticks;
        if (measured > value)
          value = measured >= r->ticks_max ? r->ticks_max : (uint32_t)(measured + 0.5);
      }
    }
    else if (r->kind == 11)
      value = (uint32_t)fps;
    else if (r->kind == 5)
      value = 60 / (unsigned)fps;
    else if (r->kind == 20) // PEANUTS: vsync_index_u32
      value = 60 / (unsigned)fps - 1;
    else if (r->kind == 21) // PEANUTS: The host paces presents at rates that do not divide 60.
      value = fps >= 60 ? 1 : 60 / (unsigned)fps;
    else if (r->kind != 1) {
      float f = r->kind == 2 ? (float)fps : 1000.f / (float)fps;
      if (r->kind == 4)
        f = truncf(f * 100.f) / 100.f;
      if (r->kind == 6)
        f = (r->a / (float)fps) * r->b;
      if (r->kind == 7)
        f = r->a * (1000.f / (float)fps) * r->b;
      if (r->kind == 8)
        f = ((float)fps / r->a) * r->b;
      if (r->kind == 18) // PEANUTS: target_offset_f32
        f = ((float)fps + r->a) * r->b;
      if (r->kind == 19) // PEANUTS: frame_offset_ms_f32
        f = r->b * (1000.f / ((float)fps + r->a));
      if (r->kind == 9) // PEANUTS: Shared time-step limits also apply to scaled elapsed time.
        f = (float)fpw_clamp_step(elapsed * r->a, r->a / fps, r->b);
      // Reciprocal of the same clamped elapsed time used by time_ratio_f32:
      // games can consume seconds, a speed ratio and FPS in separate paths.
      if (r->kind == 15) {
        if (!isfinite(elapsed) || elapsed < 0) continue;
        double seconds = fpw_clamp_step(elapsed, r->a / fps, r->b); // PEANUTS
        f = (float)(r->a / seconds);
      }
      memcpy(&value, &f, 4);
    }
    for (unsigned c = 0; c < r->copies; c++)
      if (cur[c] != value) {
        write(ptr + c * 4, value);
        applied++;
      }
  }
  return applied;
}
// PEANUTS: the zero_u8 rows, a byte each cleared through write8 (an atomic byte store: the neighbouring bytes are the game's), at any address; the
// other kinds are fpw_apply_context_storage's. Returns how many bytes were written
typedef void (*fpw_write8_fn)(uint64_t, uint8_t);
static inline unsigned fpw_apply_bytes(const struct fpw_rows *rows, uint64_t base, uint64_t aux, int fps, fpw_read_fn read, fpw_write8_fn write8) {
  if (!write8 || !fpw_rate_ok(rows, fps))
    return 0;
  unsigned applied = 0;
  for (unsigned i = 0; i < rows->n; i++) {
    const struct fpw_row *r = &rows->row[i];
    if (r->kind != 22)
      continue;
    uint64_t ptr = fpw_address(r, base, aux, read);
    if (!ptr || ptr > UINT64_MAX - r->copies)
      continue;
    for (unsigned c = 0; c < r->copies; c++) {
      uint8_t cur;
      if (read(ptr + c, &cur, 1) && cur) { write8(ptr + c, 0); applied++; }
    }
  }
  return applied;
}
static inline unsigned fpw_apply_context_width(const struct fpw_rows *rows,
                                         uint64_t base, uint64_t aux, int fps,
                                         double elapsed, fpw_read_fn read,
                                         fpw_write_fn write, fpw_write16_fn write16) {
  return fpw_apply_context_storage(rows, base, aux, fps, elapsed, elapsed,
                                    read, write, write16, NULL);
}
static inline unsigned fpw_apply_context(const struct fpw_rows *rows,
                                         uint64_t base, uint64_t aux, int fps,
                                         double elapsed, fpw_read_fn read,
                                         fpw_write_fn write) {
  return fpw_apply_context_width(rows, base, aux, fps, elapsed, read, write, NULL);
}
static inline unsigned fpw_apply(const struct fpw_rows *rows, uint64_t base,
                                 int fps, fpw_read_fn read,
                                 fpw_write_fn write) {
  return fpw_apply_context(rows, base, 0, fps, 0, read, write);
}
// A profile's engine frame-limit rows (game.tsv fps_lock, DM_FPS_LOCK_ROWS; android/app/build.gradle fpsLockOf). Unlike the reviewed
// rows above, these are not applied here: each becomes one of hle_fpslock.c's lock_t rows, which follow the frame rate cap (fps_target) with their own
// guards, restore and presentation rules. One row: <main build>,<kind>,<path>,<copies>,<scale>,<what>, ';' between rows. The path is @0x<field> (the field
// at main + field) or 0x<global>/0x<member>.../0x<field> (the pointer at main + global, then up to three more pointers at the object reached + each member,
// then the field at the last object + field). scale: the ticks a second of ticks_u32 (at least 120), 0 for every other kind. what: the row's name in the log.
// The kind numbers are hle_fpslock.c's enum (checked there); 9, the framework step count, is the profile's fps_steps rows, not a row here.
// interval_i32 and interval_mode_u32 (one copy each): a game's own present interval (1 or 2 vsyncs) and its interval mode (0 or 1, vsyncs - 1), which it sets
// itself; the host writes them only while they hold one of those values, and never puts them back
#define FPL_MAX_ROWS 16
#define FPL_WHAT 48
enum { FPL_FPS_F32, FPL_VSYNCS_I32, FPL_MS_F32, FPL_FPS_I32, FPL_TICKS_U32, FPL_SECS_F32, FPL_MODE_U32, FPL_FPS_F64, FPL_MIN_VSYNCS_I32, FPL_STEPS_I32,
       FPL_EXTRA_VSYNCS_U8, FPL_INTERVAL_I32, FPL_INTERVAL_MODE_U32, FPL_NKINDS };
struct fpl_row {
  char what[FPL_WHAT];
  uint64_t ptr_off;
  uint32_t field, scale;
  uint8_t kind, copies, nderef;
  uint16_t deref[3];
};
struct fpl_rows {
  struct fpl_row row[FPL_MAX_ROWS];
  unsigned n;
};
static inline unsigned fpl_width(unsigned kind) {   // the bytes one copy of a kind's field takes (its alignment)
  return kind == FPL_FPS_F64 ? 8 : kind == FPL_EXTRA_VSYNCS_U8 ? 2 : 4;
}
// The rows of build in spec (0 when none is that build's), or -1 when any row of spec is malformed (then none applies)
static inline int fpl_parse(const char *spec, const char *build, struct fpl_rows *out) {
  static const char *const kinds[FPL_NKINDS] = {"fps_f32", "vsyncs_i32", "ms_f32", "fps_i32", "ticks_u32", "secs_f32", "mode_u32", "fps_f64",
                                                "min_vsyncs_i32", NULL, "extra_vsyncs_u8", "interval_i32", "interval_mode_u32"};
  struct fpl_rows result = {0};
  char buf[FPW_SPEC_SIZE];
  if (!spec || !*spec) {
    *out = result;
    return 0;
  }
  if (strlen(spec) >= sizeof buf)
    return -1;
  strcpy(buf, spec);
  char *save = NULL;
  for (char *row = strtok_r(buf, ";", &save); row; row = strtok_r(NULL, ";", &save)) {
    char *f[6], *p = row;
    for (unsigned i = 0; i < 6; i++) {
      f[i] = p;
      char *comma = strchr(p, ',');
      if (i < 5) {
        if (!comma)
          return -1;
        *comma = 0;
        p = comma + 1;
      } else if (comma)
        return -1;
    }
    size_t n = strlen(f[0]);
    if (n < 28 || n > 64 || f[0][strspn(f[0], "0123456789abcdef")])
      return -1;
    struct fpl_row r = {0};
    unsigned kind = FPL_NKINDS;
    for (unsigned i = 0; i < FPL_NKINDS; i++)
      if (kinds[i] && !strcmp(f[1], kinds[i]))
        kind = i;
    if (kind == FPL_NKINDS)
      return -1;
    r.kind = (uint8_t)kind;
    unsigned w = fpl_width(kind);
    char *path = f[2];
    int direct = *path == '@';
    if (direct)
      path++;
    uint64_t v[5];
    unsigned nv = 0;
    for (char *s = path, *slash;; s = slash + 1) {
      slash = strchr(s, '/');
      if (slash)
        *slash = 0;
      if (nv == 5 || !fpw_hex(s, &v[nv]))
        return -1;
      nv++;
      if (!slash)
        break;
    }
    if (direct) {   // the field at main + field
      if (nv != 1 || !v[0] || v[0] > UINT32_MAX || (v[0] & (w - 1)))
        return -1;
      r.field = (uint32_t)v[0];
    } else {   // a global pointer, up to three members, then the field
      if (nv < 2 || !v[0] || (v[0] & 7) || v[nv - 1] > UINT32_MAX || (v[nv - 1] & (w - 1)))
        return -1;
      r.ptr_off = v[0];
      r.nderef = (uint8_t)(nv - 2);
      for (unsigned i = 0; i < r.nderef; i++) {
        if (v[1 + i] > 0xffff)
          return -1;
        r.deref[i] = (uint16_t)v[1 + i];
      }
      r.field = (uint32_t)v[nv - 1];
    }
    r.copies = !strcmp(f[3], "1") ? 1 : !strcmp(f[3], "2") ? 2 : 0;
    if (!r.copies || ((kind == FPL_EXTRA_VSYNCS_U8 || kind == FPL_INTERVAL_I32 || kind == FPL_INTERVAL_MODE_U32) && r.copies != 1))
      return -1;
    if (!*f[4] || f[4][strspn(f[4], "0123456789")] || strlen(f[4]) > 10)
      return -1;
    unsigned long long scale = strtoull(f[4], NULL, 10);
    if (kind == FPL_TICKS_U32 ? scale < 120 || scale > UINT32_MAX : scale != 0)
      return -1;
    r.scale = (uint32_t)scale;
    size_t wn = strlen(f[5]);
    if (!wn || wn >= FPL_WHAT ||
        f[5][strspn(f[5], "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 ._/()'+:-")])
      return -1;
    memcpy(r.what, f[5], wn + 1);
    if (strcmp(f[0], build))
      continue;
    if (result.n == FPL_MAX_ROWS)
      return -1;
    result.row[result.n++] = r;
  }
  *out = result;
  return (int)result.n;
}

// A profile's dynamic-resolution floor (game.tsv drs_floor, DM_DRS_FLOOR_ROWS; android/app/build.gradle drsFloorOf): a game's native resolution controller whose
// scale range is two floats, the minimum then the maximum, at main + place. With DM_DYNAMIC_RESOLUTION=1 and every check holding (the words the rewrite of the
// controller leaves, at main + offset), the host keeps the minimum at the row's floor (the maximum stays the game's); otherwise both at 1.0, full resolution.
// One row: <main build>,@0x<place>,0x<floor as f32 bits>,<check>[/<check>...],<what>, ';' between rows; a check is @0x<offset>=0x<8 hex digits (a word) or
// 16 (a doubleword)>. One row per build
#define DFL_MAX_CHECKS 8
struct dfl_check {
  uint32_t off;
  uint8_t width;
  uint64_t want;
};
struct dfl_row {
  char what[FPL_WHAT];
  uint32_t place, floor_bits;
  unsigned nchecks;
  struct dfl_check check[DFL_MAX_CHECKS];
};
// The row of build in spec: 1, 0 when none is that build's, -1 when any row of spec is malformed or a build has two (then none applies)
static inline int dfl_parse(const char *spec, const char *build, struct dfl_row *out) {
  struct dfl_row found = {0};
  int have = 0;
  char buf[FPW_SPEC_SIZE], seen[FPL_MAX_ROWS][65];
  unsigned nseen = 0;
  if (!spec || !*spec) {
    *out = found;
    return 0;
  }
  if (strlen(spec) >= sizeof buf)
    return -1;
  strcpy(buf, spec);
  char *save = NULL;
  for (char *row = strtok_r(buf, ";", &save); row; row = strtok_r(NULL, ";", &save)) {
    char *f[5], *p = row;
    for (unsigned i = 0; i < 5; i++) {
      f[i] = p;
      char *comma = strchr(p, ',');
      if (i < 4) {
        if (!comma)
          return -1;
        *comma = 0;
        p = comma + 1;
      } else if (comma)
        return -1;
    }
    size_t n = strlen(f[0]);
    if (n < 28 || n > 64 || f[0][strspn(f[0], "0123456789abcdef")])
      return -1;
    for (unsigned i = 0; i < nseen; i++)
      if (!strcmp(seen[i], f[0]))
        return -1;
    if (nseen == FPL_MAX_ROWS)
      return -1;
    strcpy(seen[nseen++], f[0]);
    struct dfl_row r = {0};
    uint64_t v;
    if (*f[1] != '@' || !fpw_hex(f[1] + 1, &v) || !v || v > UINT32_MAX - 8 || (v & 3))
      return -1;
    r.place = (uint32_t)v;
    if (strlen(f[2]) != 10 || !fpw_hex(f[2], &v))
      return -1;
    r.floor_bits = (uint32_t)v;
    float fl;
    memcpy(&fl, &r.floor_bits, sizeof fl);
    if (!(fl > 0.0f && fl < 1.0f))
      return -1;
    char *csave = NULL;
    for (char *c = strtok_r(f[3], "/", &csave); c; c = strtok_r(NULL, "/", &csave)) {
      char *eq = strchr(c, '=');
      if (r.nchecks == DFL_MAX_CHECKS || *c != '@' || !eq)
        return -1;
      *eq = 0;
      size_t hw = strlen(eq + 1);
      uint64_t off;
      if (!fpw_hex(c + 1, &off) || !off || off > UINT32_MAX || (hw != 10 && hw != 18) || !fpw_hex(eq + 1, &v))
        return -1;
      struct dfl_check k = {(uint32_t)off, (uint8_t)(hw == 10 ? 4 : 8), v};
      if (off & 3)   // instruction words: a doubleword check is two words, 4-aligned
        return -1;
      r.check[r.nchecks++] = k;
    }
    if (!r.nchecks)
      return -1;
    size_t wn = strlen(f[4]);
    if (!wn || wn >= FPL_WHAT ||
        f[4][strspn(f[4], "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 ._/()'+:-")])
      return -1;
    memcpy(r.what, f[4], wn + 1);
    if (!strcmp(f[0], build)) {
      found = r;
      have = 1;
    }
  }
  *out = found;
  return have;
}
#endif

// PEANUTS end
