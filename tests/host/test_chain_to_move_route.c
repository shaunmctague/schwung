/*
 * To Move, through the chain's REAL MIDI path (v2_on_midi, v2_tick_midi_fx).
 *
 * test_chain_to_move.c proves the rule in chain_to_move.h. It cannot prove the
 * rule is what the two inject paths and the echo filter in chain_midi.c obey,
 * and that is where this feature lives:
 *
 *   SAME (the slot's own receive channel, all Pre mode could ever do): an
 *     arpeggiator driven from a held note injects NOTHING at that pitch --
 *     Move is assumed to be sounding the pad -- and a chord FX loses its root.
 *   A CHANNEL THE SLOT DOES NOT LISTEN ON: every message is injected, on that
 *     channel, nothing is counted and nothing is filtered. This is what lets a
 *     Move track drive an arpeggiator that plays ANOTHER Move track.
 *
 * Two throwaway MIDI FX are built by the wrapper: "arp" swallows notes and
 * emits the held pitch from tick() (off/on each tick, like a real arp
 * retriggering); "chord" passes the note and adds a fifth, from process_midi.
 * The loader and the inject paths are the real ones; the host's
 * midi_inject_to_move is captured here.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "chain_internal.h"

/* ------------------------------------------------------------------ stubs */
CHAIN_INTERNAL void v2_chain_log(chain_instance_t *inst, const char *msg) { (void)inst; (void)msg; }
CHAIN_INTERNAL int parse_chain_params(const char *module_path, chain_param_info_t *params, int *count) {
    (void)module_path;
    snprintf(params[0].key, sizeof(params[0].key), "%s", "fixture_param");
    if (count) *count = 1;
    return 0;
}
CHAIN_INTERNAL void chain_child_keys_load(chain_child_keys_t *ck, const char *module_path) {
    (void)module_path;
    if (ck) { ck->ntmpl = 0; ck->nalias = 0; }
}
CHAIN_INTERNAL int parse_ui_hierarchy_cache(const char *module_path, char *out, int out_len) {
    (void)module_path;
    if (out && out_len > 0) out[0] = '\0';
    return 0;
}
CHAIN_INTERNAL int json_get_int_in_section(const char *json, const char *section_key, const char *key, int *out) {
    (void)json; (void)section_key; (void)key; (void)out; return -1;
}
CHAIN_INTERNAL int json_get_bool_in_section(const char *json, const char *section_key, const char *key, int *out) {
    (void)json; (void)section_key; (void)key; (void)out; return -1;
}
CHAIN_INTERNAL void chain_mod_clear_target_entries(chain_instance_t *inst, const char *target, int restore_base) {
    (void)inst; (void)target; (void)restore_base;
}
CHAIN_INTERNAL chain_param_info_t *knob_find_param(chain_instance_t *inst, const char *target, const char *param) {
    (void)inst; (void)target; (void)param; return NULL;
}
CHAIN_INTERNAL void knob_forward_value(chain_instance_t *inst, const char *target, const char *param, const char *val_str) {
    (void)inst; (void)target; (void)param; (void)val_str;
}
CHAIN_INTERNAL void knob_emit_cc_out(chain_instance_t *inst, int idx) { (void)inst; (void)idx; }
CHAIN_INTERNAL int valid_module_name(const char *name) { return name && name[0] && !strchr(name, '/'); }
CHAIN_INTERNAL int json_get_flag_in_section(const char *j, const char *s, const char *k) { (void)j; (void)s; (void)k; return 0; }
CHAIN_INTERNAL void smoother_reset(param_smoother_t *sm) { (void)sm; }
CHAIN_INTERNAL void chain_synth_async_stage(chain_instance_t *inst, const char *m) { (void)inst; (void)m; }
CHAIN_INTERNAL int chain_synth_async_swap_step(chain_instance_t *inst, int f) { (void)inst; (void)f; return 1; }
CHAIN_INTERNAL void chain_synth_async_retire(void) { }

/* ------------------------------------------------------------------ harness */
#ifndef FIXTURE_DIR
#error "FIXTURE_DIR must be defined by the test wrapper"
#endif

static int failures = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); failures++; } } while (0)

/* What reached Move: every packet handed to midi_inject_to_move. */
static uint8_t g_inj[256][4];
static int g_ninj;
static int g_recv_ch;           /* what slot_recv_channel answers: 0-15, -1 All, -2 unregistered */

static int fake_inject(const uint8_t *msg, int len) {
    if (len == 4 && g_ninj < 256) memcpy(g_inj[g_ninj++], msg, 4);
    return len;
}
static int fake_recv_channel(void *instance) { (void)instance; return g_recv_ch; }

static host_api_v1_t g_host;

static chain_instance_t *fresh(const char *fx, int recv_ch, int to_move) {
    chain_instance_t *inst = calloc(1, sizeof(*inst));
    if (!inst || !chain_alloc_position_storage(inst)) { fprintf(stderr, "out of memory\n"); exit(1); }
    snprintf(inst->module_dir, sizeof(inst->module_dir), "%s/chain", FIXTURE_DIR);
    memset(&g_host, 0, sizeof g_host);
    g_host.midi_inject_to_move = fake_inject;
    g_host.slot_recv_channel = fake_recv_channel;
    inst->host = &g_host;
    inst->to_move = TO_MOVE_OFF;
    g_recv_ch = recv_ch;
    g_ninj = 0;
    if (v2_load_midi_fx(inst, fx) != 0) { fprintf(stderr, "FAIL: could not load fixture %s\n", fx); exit(1); }
    chain_set_to_move(inst, to_move);
    return inst;
}
static void release(chain_instance_t *inst) {
    v2_unload_all_midi_fx(inst);
    chain_free_position_storage(inst);
    free(inst);
}

/* A note from Move's track, as the shim delivers it (already on the slot's channel). */
static void play(chain_instance_t *inst, int on, int ch, int note) {
    uint8_t m[3] = { (uint8_t)((on ? 0x90 : 0x80) | ch), (uint8_t)note, (uint8_t)(on ? 100 : 0) };
    v2_on_midi(inst, m, 3, MOVE_MIDI_SOURCE_EXTERNAL);
}
static int count_inj(int type, int note) {       /* type 0x90 / 0x80; note -1 = any */
    int n = 0;
    for (int i = 0; i < g_ninj; i++)
        if ((g_inj[i][1] & 0xF0) == type && (note < 0 || g_inj[i][2] == note)) n++;
    return n;
}
static int all_on_channel(int ch) {
    for (int i = 0; i < g_ninj; i++) if ((g_inj[i][1] & 0x0F) != ch) return 0;
    return 1;
}
static int all_cable2(void) {
    for (int i = 0; i < g_ninj; i++) if ((g_inj[i][0] >> 4) != 2) return 0;
    return 1;
}
static int sum_counts(const uint8_t *a) { int s = 0; for (int i = 0; i < 128; i++) s += a[i]; return s; }

int main(void) {
    /* =================== the arpeggiator (tick-driven) =================== */

    /* Off: nothing reaches Move at all */
    {
        chain_instance_t *in = fresh("arp", 1, TO_MOVE_OFF);
        CHECK(in->midi_fx_pre_mode == 0, "Off: the slot is not in Pre mode");
        play(in, 1, 1, 60);
        for (int i = 0; i < 4; i++) v2_tick_midi_fx(in, 128);
        CHECK(g_ninj == 0, "Off: nothing injected (%d)", g_ninj);
        release(in);
    }

    /* Same as Recv (the old Pre mode): the held pitch is never injected. This
     * is the behaviour To Move exists to get past, pinned so it cannot change
     * by accident for slots that rely on it. */
    {
        chain_instance_t *in = fresh("arp", 1, TO_MOVE_SAME);
        CHECK(in->midi_fx_pre_mode == 1, "Same: the slot is in Pre mode");
        play(in, 1, 1, 60);
        CHECK(in->pre_pad_held[60] == 1, "Same: the played note is tracked as held");
        for (int i = 0; i < 4; i++) v2_tick_midi_fx(in, 128);
        CHECK(g_ninj == 0, "Same: an arp on a held pitch injects nothing (%d packets)", g_ninj);
        play(in, 0, 1, 60);
        v2_tick_midi_fx(in, 128);
        CHECK(count_inj(0x90, -1) == 0, "Same: still nothing after release");
        release(in);
    }

    /* A channel the slot does not listen on: every arp note goes to Move, on
     * that channel, and nothing is counted. Track 1 (ch 5) -> slot -> track 2. */
    {
        chain_instance_t *in = fresh("arp", 4, 2);          /* recv ch 5, To Move ch 2 */
        CHECK(in->midi_fx_pre_mode == 1, "split: the slot injects");
        play(in, 1, 4, 60);
        for (int i = 0; i < 4; i++) v2_tick_midi_fx(in, 128);
        CHECK(count_inj(0x90, 60) == 4, "split: four ticks, four note-ons of the HELD pitch reach Move (%d)", count_inj(0x90, 60));
        CHECK(count_inj(0x80, 60) == 3, "split: and the note-offs between them (%d)", count_inj(0x80, 60));
        CHECK(all_on_channel(1), "split: all on channel 2, not the receive channel");
        CHECK(all_cable2(), "split: injected on cable 2 (channel-routed to a track)");
        CHECK(sum_counts(in->pre_injected_notes) == 0, "split: nothing is counted for echo filtering (%d)", sum_counts(in->pre_injected_notes));
        /* a second held note joins: both are played */
        play(in, 1, 4, 64);
        g_ninj = 0;
        v2_tick_midi_fx(in, 128);
        CHECK(count_inj(0x90, 60) == 1 && count_inj(0x90, 64) == 1, "split: both held pitches injected (%d, %d)", count_inj(0x90, 60), count_inj(0x90, 64));
        /* release: the arp's note-offs reach Move, so nothing hangs on track 2 */
        play(in, 0, 4, 60); play(in, 0, 4, 64);
        g_ninj = 0;
        v2_tick_midi_fx(in, 128);
        CHECK(count_inj(0x80, 60) == 1 && count_inj(0x80, 64) == 1, "split: release sends both note-offs to Move");
        CHECK(count_inj(0x90, -1) == 0, "split: and no more note-ons");
        g_ninj = 0;
        v2_tick_midi_fx(in, 128);
        CHECK(g_ninj == 0, "split: silent after release");
        release(in);
    }

    /* The echo cannot come back (it is on a channel the slot does not get),
     * but a note the user plays at a pitch the arp is sounding MUST get in:
     * with a count left behind it would be eaten as an echo. */
    {
        chain_instance_t *in = fresh("arp", 4, 2);
        play(in, 1, 4, 60);
        v2_tick_midi_fx(in, 128);
        play(in, 0, 4, 60);                                  /* release while the arp sounds 60 */
        g_ninj = 0;
        v2_tick_midi_fx(in, 128);
        CHECK(count_inj(0x80, 60) == 1 && count_inj(0x90, -1) == 0, "split: a release at a sounding pitch is heard (the arp stops)");
        play(in, 1, 4, 60);                                  /* and plays again */
        g_ninj = 0;
        v2_tick_midi_fx(in, 128);
        CHECK(count_inj(0x90, 60) == 1, "split: the same pitch plays again");
        release(in);
    }

    /* To Move on the SAME number as Recv is not split: it behaves as Same. */
    {
        chain_instance_t *in = fresh("arp", 1, 2);           /* recv ch 2, To Move ch 2 */
        play(in, 1, 1, 60);
        for (int i = 0; i < 3; i++) v2_tick_midi_fx(in, 128);
        CHECK(g_ninj == 0, "Ch = Recv: guarded like Same (%d)", g_ninj);
        release(in);
    }

    /* A slot that receives ALL channels hears every echo: never split. */
    {
        chain_instance_t *in = fresh("arp", -1, 2);
        play(in, 1, 7, 60);
        for (int i = 0; i < 3; i++) v2_tick_midi_fx(in, 128);
        CHECK(count_inj(0x90, 60) == 0, "Recv All: the held pitch is still guarded");
        release(in);
    }

    /* Changing To Move clears the bookkeeping, so nothing stale carries over. */
    {
        chain_instance_t *in = fresh("arp", 1, TO_MOVE_SAME);
        play(in, 1, 1, 60);
        in->pre_injected_notes[72] = 3;
        CHECK(chain_set_to_move(in, 5) == 1, "a change is reported");
        CHECK(sum_counts(in->pre_pad_held) == 0 && sum_counts(in->pre_injected_notes) == 0, "changing To Move clears the Pre-mode counts");
        CHECK(chain_set_to_move(in, 5) == 0, "the same value is not a change");
        CHECK(chain_set_to_move(in, 99) == 1 && in->to_move == 16, "out of range clamps to 16");
        CHECK(chain_set_to_move(in, -7) == 1 && in->to_move == TO_MOVE_OFF && in->midi_fx_pre_mode == 0, "below range is Off");
        release(in);
    }

    /* =================== the chord FX (note-driven) =================== */

    /* Same: the root is skipped (Move plays the pad), the added note goes. */
    {
        chain_instance_t *in = fresh("chord", 1, TO_MOVE_SAME);
        play(in, 1, 1, 60);
        CHECK(count_inj(0x90, 60) == 0 && count_inj(0x90, 67) == 1, "Same: chord injects the fifth, not the root (%d, %d)", count_inj(0x90, 60), count_inj(0x90, 67));
        CHECK(all_on_channel(1), "Same: on the receive channel");
        CHECK(in->pre_injected_notes[67] == 1, "Same: the injected note is counted for the echo filter");
        /* Move echoes the fifth back on the slot's channel: dropped, not re-chorded */
        g_ninj = 0;
        play(in, 1, 1, 67);
        CHECK(g_ninj == 0, "Same: the echo of an injected note is filtered (%d)", g_ninj);
        play(in, 0, 1, 67);                                  /* its echo off: balances the count */
        CHECK(in->pre_injected_notes[67] == 0, "Same: the echo's note-off clears the count");
        release(in);
    }

    /* Split: the other track never heard the pad, so the whole chord goes. */
    {
        chain_instance_t *in = fresh("chord", 4, 2);
        play(in, 1, 4, 60);
        CHECK(count_inj(0x90, 60) == 1 && count_inj(0x90, 67) == 1, "split: chord injects root AND fifth (%d, %d)", count_inj(0x90, 60), count_inj(0x90, 67));
        CHECK(all_on_channel(1), "split: on channel 2");
        CHECK(sum_counts(in->pre_injected_notes) == 0, "split: nothing counted");
        g_ninj = 0;
        play(in, 0, 4, 60);
        CHECK(count_inj(0x80, 60) == 1 && count_inj(0x80, 67) == 1, "split: both note-offs reach Move");
        /* a note the user really plays at 67 is processed, not taken for an echo */
        g_ninj = 0;
        play(in, 1, 4, 67);
        CHECK(count_inj(0x90, 67) == 1 && count_inj(0x90, 74) == 1, "split: a played 67 is a real note (chorded to 67 + 74)");
        release(in);
    }

    printf("to_move route: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
