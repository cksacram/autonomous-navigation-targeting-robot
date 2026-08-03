/*
 * File: AttackSubHSM.c
 *
 * Sub-state machine for the ATTACK phase of the TQC robot mission.
 * Called by RobotHSM when in the ATTACK top-level state.
 *
 * State sequence:
 *   SM_ALIGN  -- center on beacon (copied from FindISZSubHSM)
 *   SM_FIRE   -- spin up flywheel then run agitator to fire balls
 *   SM_DONE   -- terminal state
 */

#include "ES_Configure.h"
#include "ES_Framework.h"
#include "BOARD.h"
#include "RobotHSM.h"
#include "AttackSubHSM.h"
#include "drivetrain.h"
#include "sensors.h"
#include "shooter.h"
#include <stdio.h>
#include "SensorEventChecker.h"

/*******************************************************************************
 * TIMER NUMBERS
 ******************************************************************************/
#define TIMER_FIRE  0

/*******************************************************************************
 * TIMING CONSTANTS
 ******************************************************************************/
#define SPINUP_MS    2000UL   /* flywheel spin-up at full speed */
#define AGITATOR_MS  1000UL   /* agitator pulse duration */

/*******************************************************************************
 * BEACON ALIGN CONSTANTS (same as FindISZSubHSM)
 ******************************************************************************/
#define BEACON_ALIGN_SPEED  40

/*******************************************************************************
 * STATE ENUM
 ******************************************************************************/
typedef enum {
    SM_ALIGN,
    SM_FIRE,
    SM_DONE,
} AttackState_t;

/*******************************************************************************
 * MODULE VARIABLES
 ******************************************************************************/
static AttackState_t CurrentState = SM_ALIGN;

static uint8_t align_phase       = 0;
static uint8_t align_beacon_seen = 0;
static uint8_t fire_phase        = 0;   /* 0=spinup, 1=firing */

/*******************************************************************************
 * FORWARD DECLARATION
 ******************************************************************************/
static void Attack_GotoState(AttackState_t new_state);

/*******************************************************************************
 * MOTOR HELPERS
 ******************************************************************************/
static void Drive_Stop(void)          { Drivetrain_LeftMtrSpeed(0);  Drivetrain_RightMtrSpeed(0); }
static void Drive_RotateRight(char s) { Drivetrain_LeftMtrSpeed(s);  Drivetrain_RightMtrSpeed(-s); }
static void Drive_RotateLeft(char s)  { Drivetrain_LeftMtrSpeed(-s); Drivetrain_RightMtrSpeed(s); }

/*******************************************************************************
 * STATE TRANSITION
 ******************************************************************************/
static void Attack_GotoState(AttackState_t new_state) {
    RunAttackSubHSM(EXIT_EVENT);
    CurrentState = new_state;
    RunAttackSubHSM(ENTRY_EVENT);
}

/*******************************************************************************
 * PUBLIC FUNCTIONS
 ******************************************************************************/

uint8_t InitAttackSubHSM(void) {
    CurrentState      = SM_ALIGN;
    align_phase       = 0;
    align_beacon_seen = 0;
    fire_phase        = 0;
    ES_Event returnEvent = RunAttackSubHSM(INIT_EVENT);
    return (returnEvent.EventType == ES_NO_EVENT);
}

ES_Event RunAttackSubHSM(ES_Event ThisEvent) {
    ES_EventTyp_t EventType = ThisEvent.EventType;
    uint16_t      Param     = ThisEvent.EventParam;

    if (EventType == ES_INIT) {
        RunAttackSubHSM(ENTRY_EVENT);
        ThisEvent.EventType = ES_NO_EVENT;
        return ThisEvent;
    }

    switch (CurrentState) {

    /* ---------------------------------------------------------------------- */
    /*  SM_ALIGN: center robot on beacon using edge-bracketing.
     *  Phase 0: already on beacon -> spin CW until beacon goes OFF (right edge)
     *  Phase 1: spin CCW, count ticks, until beacon goes OFF again (left edge)
     *  Phase 2: spin CW for ticks/2 -> centered
     *  If not on beacon on entry: skip directly to SM_FIRE. */
    case SM_ALIGN:
        switch (EventType) {
            case ES_ENTRY:
                align_phase       = 0;
                align_beacon_seen = 0;
                if (Sensors_ReadBeaconDetector(BEACON_NOT_DETECTED) == BEACON_DETECTED) {
                    Drive_RotateRight(BEACON_ALIGN_SPEED);
                } else {
                    Drive_Stop();
                    Attack_GotoState(SM_FIRE);
                }
                break;
            case ES_EXIT:
                StopEncoders();
                Drive_Stop();
                break;
            case BEACON_EVENT:
                if (align_phase == 0 && (int8_t)Param == BEACON_NOT_DETECTED) {
                    align_phase       = 1;
                    align_beacon_seen = 0;
                    Sensors_EncoderReset();
                    Drive_RotateLeft(BEACON_ALIGN_SPEED);
                } else if (align_phase == 1) {
                    if ((int8_t)Param == BEACON_DETECTED) {
                        align_beacon_seen = 1;
                    } else if (align_beacon_seen) {
                        unsigned int ticks = (Sensors_LeftEncoderGet() + Sensors_RightEncoderGet()) / 2U;
                        align_phase = 2;
                        InitEncoders(ticks / 2U, +1, +1);
                        Drive_RotateRight(BEACON_ALIGN_SPEED);
                    }
                }
                break;
            case ENCODER_EVENT:
                Attack_GotoState(SM_FIRE);
                break;
            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    /* ---------------------------------------------------------------------- */
    /*  SM_FIRE: spin up flywheel then pulse agitator to fire balls.
     *  fire_phase 0: flywheel at 50 (5V full speed), wait SPINUP_MS
     *  fire_phase 1: agitator at 15, wait AGITATOR_MS, then stop agitator
     *  done: stop both, go to SM_DONE */
    case SM_FIRE:
        switch (EventType) {
            case ES_ENTRY:
                fire_phase = 0;
                Shooter_SetFlywheelSpeed(50);
                ES_Timer_InitTimer(TIMER_FIRE, SPINUP_MS);
                break;
            case ES_EXIT:
                ES_Timer_StopTimer(TIMER_FIRE);
                Shooter_SetFlywheelSpeed(0);
                Shooter_SetAgitatorSpeed(0);
                break;
            case ES_TIMEOUT:
                if (Param == TIMER_FIRE) {
                    if (fire_phase == 0) {
                        fire_phase = 1;
                        Shooter_SetAgitatorSpeed(15);
                        ES_Timer_InitTimer(TIMER_FIRE, AGITATOR_MS);
                    } else {
                        Attack_GotoState(SM_DONE);
                    }
                }
                break;
            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    /* ---------------------------------------------------------------------- */
    case SM_DONE:
        if (EventType == ES_ENTRY) {
            Drive_Stop();
            Shooter_SetFlywheelSpeed(0);
            Shooter_SetAgitatorSpeed(0);
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    default: break;
    }

    return ThisEvent;
}
