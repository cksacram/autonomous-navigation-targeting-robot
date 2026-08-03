/*
 * AdvanceSubHSM_stub.c
 *
 * Temporary stub so the project links while AdvanceSubHSM.c is excluded from
 * the build (pseudocode, not yet compilable).
 *
 * TODO: When AdvanceSubHSM.c is ready:
 *   1. Delete this file
 *   2. Re-add AdvanceSubHSM.c to Makefile-Mission.mk (see TODO comments there)
 *   3. Remove AdvanceSubHSM_stub.c from Makefile-Mission.mk
 */

#include "AdvanceSubHSM.h"

uint8_t InitAdvanceSubHSM(void) { return 1; }

ES_Event RunAdvanceSubHSM(ES_Event ThisEvent) {
    ThisEvent.EventType = ES_NO_EVENT;
    return ThisEvent;
}
