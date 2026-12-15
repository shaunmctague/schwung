/* Unit test for chain_to_move.h: the slot's "To Move" setting.
 *
 * To Move replaces midi_fx_pre_mode. Off / Same keep Pre mode's behaviour
 * exactly; a channel OTHER than the slot's receive channel is the new case,
 * where the echo cannot come back and nothing needs guarding -- which is what
 * lets an arpeggiator driven from one Move track play another. */
#include <stdio.h>
#include "modules/chain/dsp/chain_to_move.h"

static int failures = 0;
static void check(const char *name, int got, int want) {
    if (got != want) { printf("FAIL: %s -- got %d, want %d\n", name, got, want); failures++; }
    else printf("ok: %s\n", name);
}

int main(void) {
    /* the old on/off maps onto Off / Same */
    check("pre_mode 0 -> Off", chain_to_move_from_pre_mode(0), TO_MOVE_OFF);
    check("pre_mode 1 -> Same", chain_to_move_from_pre_mode(1), TO_MOVE_SAME);
    check("pre_mode 7 -> Same", chain_to_move_from_pre_mode(7), TO_MOVE_SAME);

    check("clamp -5", chain_to_move_clamp(-5), TO_MOVE_OFF);
    check("clamp 0", chain_to_move_clamp(0), TO_MOVE_SAME);
    check("clamp 16", chain_to_move_clamp(16), 16);
    check("clamp 99", chain_to_move_clamp(99), 16);

    check("Off is off", chain_to_move_on(TO_MOVE_OFF), 0);
    check("Same is on", chain_to_move_on(TO_MOVE_SAME), 1);
    check("Ch 5 is on", chain_to_move_on(5), 1);

    /* the channel injected on (0-15 on the wire) */
    check("Same, recv ch 2 -> ch 2", chain_to_move_channel(TO_MOVE_SAME, 1), 1);
    check("Same, recv All -> the message's own", chain_to_move_channel(TO_MOVE_SAME, -1), -1);
    check("Same, slot unknown -> the message's own", chain_to_move_channel(TO_MOVE_SAME, -2), -1);
    check("Ch 2, recv ch 5 -> ch 2", chain_to_move_channel(2, 4), 1);
    check("Ch 16, recv ch 1 -> ch 16", chain_to_move_channel(16, 0), 15);
    check("Ch 3, recv All -> ch 3", chain_to_move_channel(3, -1), 2);

    /* split: inject everything, guard nothing */
    check("Off is never split", chain_to_move_split(TO_MOVE_OFF, 1), 0);
    check("Same is never split", chain_to_move_split(TO_MOVE_SAME, 1), 0);
    check("Ch 2 on a slot receiving ch 2 is not split", chain_to_move_split(2, 1), 0);
    check("Ch 2 on a slot receiving ch 5 IS split", chain_to_move_split(2, 4), 1);
    check("Ch 5 on a slot receiving ch 2 IS split", chain_to_move_split(5, 1), 1);
    check("a slot receiving All is never split", chain_to_move_split(2, -1), 0);
    check("an unregistered instance is never split", chain_to_move_split(2, -2), 0);
    for (int ch = 1; ch <= 16; ch++)
        for (int recv = 0; recv <= 15; recv++)
            if (chain_to_move_split(ch, recv) != ((ch - 1) != recv)) {
                printf("FAIL: split(%d, %d)\n", ch, recv); failures++;
            }

    if (failures) { printf("\n%d FAILED\n", failures); return 1; }
    printf("\nall chain_to_move checks passed\n");
    return 0;
}
