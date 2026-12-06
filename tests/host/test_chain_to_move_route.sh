#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/../.."

# Runs the REAL MIDI path out of chain_midi.c (v2_on_midi, v2_tick_midi_fx) on
# the dev machine, against two throwaway MIDI FX built here, and checks what a
# slot's To Move setting sends to Move. See test_chain_to_move_route.c.

work="$(mktemp -d "${TMPDIR:-/tmp}/schwung-to-move.XXXXXX")"
trap 'rm -rf "$work"' EXIT

# chain_internal.h includes <malloc.h>, which is glibc-only.
mkdir -p "$work/shim"
cat > "$work/shim/malloc.h" <<'EOFH'
#include <stdlib.h>
EOFH

# "arp": swallows notes; each tick sends note-off for what it last played and
# note-on for every held pitch (an arpeggiator retriggering, reduced to its
# shape). "chord": passes the note and adds one a fifth up.
cat > "$work/fx_arp.c" <<'EOFC'
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "host/midi_fx_api_v1.h"
typedef struct { uint8_t held[128]; uint8_t sounding[128]; uint8_t ch; } arp_t;
static void *fx_create(const char *d, const char *c) { (void)d; (void)c; return calloc(1, sizeof(arp_t)); }
static void fx_destroy(void *i) { free(i); }
static int fx_process(void *i, const uint8_t *in, int len, uint8_t out[][3], int lens[], int max) {
    arp_t *a = i; (void)out; (void)lens; (void)max;
    if (len < 3) return 0;
    uint8_t t = in[0] & 0xF0;
    if (t == 0x90 && in[2] > 0) { a->held[in[1] & 0x7F] = 1; a->ch = in[0] & 0x0F; }
    else if (t == 0x80 || t == 0x90) a->held[in[1] & 0x7F] = 0;
    return 0;                                   /* swallowed */
}
static int fx_tick(void *i, int frames, int sr, uint8_t out[][3], int lens[], int max) {
    arp_t *a = i; int n = 0; (void)frames; (void)sr;
    for (int k = 0; k < 128 && n < max; k++) if (a->sounding[k]) {
        out[n][0] = 0x80 | a->ch; out[n][1] = (uint8_t)k; out[n][2] = 0; lens[n++] = 3; a->sounding[k] = 0; }
    for (int k = 0; k < 128 && n < max; k++) if (a->held[k]) {
        out[n][0] = 0x90 | a->ch; out[n][1] = (uint8_t)k; out[n][2] = 100; lens[n++] = 3; a->sounding[k] = 1; }
    return n;
}
static void fx_set(void *i, const char *k, const char *v) { (void)i; (void)k; (void)v; }
static int fx_get(void *i, const char *k, char *b, int n) { (void)i; (void)k; (void)b; (void)n; return -1; }
static midi_fx_api_v1_t api = { MIDI_FX_API_VERSION, fx_create, fx_destroy, fx_process, fx_tick, fx_set, fx_get };
midi_fx_api_v1_t *move_midi_fx_init(const struct host_api_v1 *host) { (void)host; return &api; }
EOFC
cat > "$work/fx_chord.c" <<'EOFC'
#include <stdint.h>
#include <stdlib.h>
#include "host/midi_fx_api_v1.h"
static void *fx_create(const char *d, const char *c) { (void)d; (void)c; return malloc(1); }
static void fx_destroy(void *i) { free(i); }
static int fx_process(void *i, const uint8_t *in, int len, uint8_t out[][3], int lens[], int max) {
    (void)i;
    if (len < 3 || max < 2) return 0;
    out[0][0] = in[0]; out[0][1] = in[1]; out[0][2] = in[2]; lens[0] = 3;
    uint8_t t = in[0] & 0xF0;
    if (t != 0x90 && t != 0x80) return 1;
    out[1][0] = in[0]; out[1][1] = (uint8_t)((in[1] + 7) & 0x7F); out[1][2] = in[2]; lens[1] = 3;
    return 2;
}
static int fx_tick(void *i, int f, int sr, uint8_t out[][3], int lens[], int max) {
    (void)i; (void)f; (void)sr; (void)out; (void)lens; (void)max; return 0; }
static void fx_set(void *i, const char *k, const char *v) { (void)i; (void)k; (void)v; }
static int fx_get(void *i, const char *k, char *b, int n) { (void)i; (void)k; (void)b; (void)n; return -1; }
static midi_fx_api_v1_t api = { MIDI_FX_API_VERSION, fx_create, fx_destroy, fx_process, fx_tick, fx_set, fx_get };
midi_fx_api_v1_t *move_midi_fx_init(const struct host_api_v1 *host) { (void)host; return &api; }
EOFC

mkdir -p "$work/chain"   # must exist: the loader path goes through "chain/.."
for name in arp chord; do
  mkdir -p "$work/midi_fx/$name"
  cc -std=gnu11 -shared -fPIC -Isrc "$work/fx_$name.c" -o "$work/midi_fx/$name/dsp.so"
done

bin="build/tests/test_chain_to_move_route"
mkdir -p "$(dirname "$bin")"

dl_flag=""
if ! cc -std=gnu11 -x c -o /dev/null - <<'EOFD' >/dev/null 2>&1
#include <dlfcn.h>
int main(void) { return dlopen("", 0) != 0; }
EOFD
then
  dl_flag="-ldl"
fi

cc -std=gnu11 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function \
  -I"$work/shim" -Isrc -Isrc/modules/chain/dsp -Isrc/host \
  -DFIXTURE_DIR="\"$work\"" \
  tests/host/test_chain_to_move_route.c src/modules/chain/dsp/chain_midi.c \
  src/modules/chain/dsp/chain_reorder.c src/modules/chain/dsp/chain_chance.c \
  src/modules/chain/dsp/chain_fx_load.c \
  -lm -o "$bin" $dl_flag

"$bin"
