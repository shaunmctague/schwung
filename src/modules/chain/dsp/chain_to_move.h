/* "To Move": where a slot's MIDI FX output also goes on Move's side.
 *
 * Pure, so tests/host can run it (test_chain_to_move). One slot setting:
 *
 *     TO_MOVE_OFF   (-1)   nothing is injected into Move
 *     TO_MOVE_SAME  (0)    inject on the slot's own receive channel
 *     1..16                inject on that channel
 *
 * It replaces midi_fx_pre_mode (0 = Off, 1 = Same), which could only ever
 * inject on the receive channel.
 *
 * WHY THE CHANNEL MATTERS. Move plays an injected note and echoes it back out
 * on the same channel. When that is the channel the slot listens on, the slot
 * cannot tell its own echo from a note someone played, so it has to (a) count
 * what it injected and drop the echoes, and (b) refuse to inject a pitch a pad
 * is holding (chain_pre_inject.h). (b) is what leaves an arpeggiator with
 * nothing to send when it is driven from ANOTHER Move track: every note it
 * plays is a held pitch, and that track is not sounding them.
 *
 * On a DIFFERENT channel none of that is needed. The echo comes back on a
 * channel this slot does not listen to, so it never re-enters the MIDI FX:
 * every message is injected, nothing is counted, nothing is skipped. That is
 * chain_to_move_split().
 *
 * A slot that receives ALL channels hears every echo whatever channel it
 * injects on, so it is never split: it keeps the guarded path.
 */
#ifndef CHAIN_TO_MOVE_H
#define CHAIN_TO_MOVE_H

#define TO_MOVE_OFF  (-1)
#define TO_MOVE_SAME 0

/* Clamp anything read from a patch or the wire into the legal range. */
static inline int chain_to_move_clamp(int v) {
    if (v < TO_MOVE_OFF) return TO_MOVE_OFF;
    if (v > 16) return 16;
    return v;
}

/* A patch written before this setting existed has only midi_fx_pre_mode. */
static inline int chain_to_move_from_pre_mode(int pre_mode) {
    return pre_mode ? TO_MOVE_SAME : TO_MOVE_OFF;
}

static inline int chain_to_move_on(int to_move) { return to_move != TO_MOVE_OFF; }

/* The channel byte (0-15) to inject on, or -1 for "leave the message's own
 * channel" (Same, on a slot that receives All: what Pre mode has always done).
 *   recv_ch  the slot's live receive channel: 0-15, or < 0 for All / unknown */
static inline int chain_to_move_channel(int to_move, int recv_ch) {
    if (to_move >= 1 && to_move <= 16) return to_move - 1;
    if (recv_ch >= 0 && recv_ch <= 15) return recv_ch;
    return -1;
}

/* 1 when the inject channel is one this slot does not listen on, so its echo
 * can never come back in: inject everything, track nothing. */
static inline int chain_to_move_split(int to_move, int recv_ch) {
    if (to_move < 1 || to_move > 16) return 0;      /* Off or Same */
    if (recv_ch < 0 || recv_ch > 15) return 0;      /* receives All: hears every echo */
    return (to_move - 1) != recv_ch;
}

#endif /* CHAIN_TO_MOVE_H */
