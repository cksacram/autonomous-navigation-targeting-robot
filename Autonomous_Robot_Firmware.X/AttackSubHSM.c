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
#include <stdbool.h>

/*******************************************************************************
 * DEBUG OUTPUT
 ******************************************************************************/

#define OUTPUT_EVENTS   // comment out to disable debug printing

#ifdef OUTPUT_EVENTS
#define DEBUG_PRINT(...) printf(__VA_ARGS__)
#else
#define DEBUG_PRINT(...)
#endif

/*******************************************************************************
 * TIMER NUMBERS
 ******************************************************************************/
#define SPINUP_TIMER  0
#define PULSE_TIMER  1
#define PAUSE_TIMER 2
#define BRAKE_TIMER  3

/*******************************************************************************
 * TIMING CONSTANTS
 ******************************************************************************/
#define BRAKE_MS     200UL    /* settle time after 75-deg turn */
#define SPINUP_MS    2000UL   /* flywheel spin-up at full speed */
#define PULSE_MS     450UL    /* agitator pulse duration */
#define PAUSE_MS     3000UL   // agitator pause duration

/*******************************************************************************
 * BEACON ALIGN CONSTANTS (same as FindISZSubHSM
 ******************************************************************************/
#define BEACON_ALIGN_SPEED  50
#define AGITATOR_PULSE_SPEED 20

#define ROTATE_INDEFINITE 1000

#define PWM_FOR_8FT  38
#define PWM_FOR_9FT  38
#define PWM_FOR_10FT  38.5
#define PWM_FOR_11FT  39
#define PWM_FOR_12FT  39
#define PWM_FOR_13FT  40
#define PWM_FOR_14FT  40


/*******************************************************************************
 * STATE ENUM
 ******************************************************************************/
typedef enum {
    InitPSubState,
    BRAKE,
    ALIGN,
    SHOOT,
} AttackSubHSMState_t;

static const char *StateNames[] = {
    "InitPSubState",
    "BRAKE",
    "ALIGN",
    "SHOOT",
};


/*******************************************************************************
 * MODULE VARIABLES
 ******************************************************************************/
static AttackSubHSMState_t CurrentState = ALIGN;
static bool Entry_Flag;
static uint8_t beaconDist; // in ft
static uint8_t shootPWM;
static uint8_t lastBeaconState;
static uint8_t fromRightWall;

// macro for transitioning states
#define STATE_TRANSITION(newState) Entry_Flag = TRUE; nextState = newState; makeTransition = TRUE; ThisEvent.EventType = ES_NO_EVENT


/*******************************************************************************
 * PUBLIC FUNCTIONS
 ******************************************************************************/
uint8_t InitAttackSubHSM(uint16_t lidarDist)
{
    ES_Event returnEvent;
    CurrentState         = InitPSubState;

    Entry_Flag = false;
    fromRightWall = (lidarDist >> 15) & 1;
    beaconDist = (uint8_t)((lidarDist & 0x7FFF) / 30);  /* cm -> ft, rounded */
    shootPWM = 0;
    lastBeaconState = BEACON_NOT_DETECTED;

    returnEvent = RunAttackSubHSM(INIT_EVENT);
    if (returnEvent.EventType == ES_NO_EVENT) {
        return TRUE;
    }
    return FALSE;
}

ES_Event RunAttackSubHSM(ES_Event ThisEvent) {
    uint8_t makeTransition = FALSE; // use to flag transition
    AttackSubHSMState_t nextState;

    switch (CurrentState) {
    case InitPSubState: // If current state is initial Psedudo State
        if (ThisEvent.EventType == ES_INIT)// only respond to ES_Init
        {
            // this is where you would put any actions associated with the
            // transition from the initial pseudo-state into the actual
            // initial state
            
            // select shoot PWM based on lidar distance passed in from FindISZ
            switch (beaconDist) {
                case 8:
                    shootPWM = PWM_FOR_8FT;
                    break;
                case 9:
                    shootPWM = PWM_FOR_9FT;
                    break;
                case 10:
                    shootPWM = PWM_FOR_10FT;
                    break;
                case 11:
                    shootPWM = PWM_FOR_11FT;
                    break;
                case 12:
                    shootPWM = PWM_FOR_12FT;
                    break;
                case 13:
                    shootPWM = PWM_FOR_13FT;
                    break;
                case 14:
                    shootPWM = PWM_FOR_14FT;
                    break;
            }
            
            DEBUG_PRINT("[Attack:InitPSubState] ES_INIT  beaconDist=%u  shootPWM=%u  wall=%s -> BRAKE\r\n",
                        (unsigned)beaconDist, (unsigned)shootPWM, fromRightWall ? "right" : "left");
            // now put the machine into the actual initial state
            STATE_TRANSITION(BRAKE);
        }
        break;

/********************    STATE: BRAKE    ***********************/

    case BRAKE:
        switch (ThisEvent.EventType) {
            case ES_ENTRY:
                DEBUG_PRINT("[Attack:BRAKE] entry  braking %u ms\r\n", (unsigned)BRAKE_MS);
                StopEncoders();
                Drivetrain_Brake();
                ES_Timer_InitTimer(BRAKE_TIMER, BRAKE_MS);
                break;
            case ES_EXIT:
                ES_Timer_StopTimer(BRAKE_TIMER);
                break;
            case ES_TIMEOUT:
                if (ThisEvent.EventParam == BRAKE_TIMER)
                    STATE_TRANSITION(ALIGN);
                break;
            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

/********************    STATE: ALIGN    ***********************/

    case ALIGN:
        switch (ThisEvent.EventType) {
            case ES_ENTRY:
                DEBUG_PRINT("\n\n[Attack:ALIGN] entry  scanning %s for beacon\r\n",
                            fromRightWall ? "CCW" : "CW");
                Drivetrain_RotateRaw(fromRightWall ? -BEACON_ALIGN_SPEED : BEACON_ALIGN_SPEED);
                break;
            case ES_EXIT:
                StopEncoders();
                Drivetrain_Brake();
                break;
            case BEACON_EVENT:
                if (ThisEvent.EventParam != BEACON_DETECTED) break;
                DEBUG_PRINT("[Attack:ALIGN] beacon detected -- transitioning to SHOOT\r\n");
                STATE_TRANSITION(SHOOT);
                break;
            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

/********************    STATE: SHOOT    ***********************/
        
    case SHOOT:
        
        // entry: rev up flywheel shooters
        if (Entry_Flag) {
            Entry_Flag = FALSE;
            DEBUG_PRINT("\n\n[Attack:SHOOT] entry  spinning up flywheel @ 100%%  spinup=%u ms\r\n",
                        (unsigned)SPINUP_MS);
            Shooter_SetFlywheelSpeed(80);
            ES_Timer_InitTimer(SPINUP_TIMER, SPINUP_MS);
        }

        switch (ThisEvent.EventType) {

            case ES_TIMEOUT:
                // finished spinning up, slow down to shooting pwm
                if (ThisEvent.EventParam == SPINUP_TIMER) {
                    DEBUG_PRINT("[Attack:SHOOT] SPINUP_TIMER  flywheel -> %u%%  pausing %u ms\r\n",
                                (unsigned)shootPWM, (unsigned)PAUSE_MS);
                    Shooter_SetFlywheelSpeed(shootPWM);
                    ES_Timer_InitTimer(PAUSE_TIMER, PAUSE_MS);

                // finished pausing, pulse agitator
                } else if (ThisEvent.EventParam == PAUSE_TIMER) {
                    DEBUG_PRINT("[Attack:SHOOT] PAUSE_TIMER  agitator pulse @ %u%%  pulse=%u ms\r\n",
                                (unsigned)AGITATOR_PULSE_SPEED, (unsigned)PULSE_MS);
                    Shooter_SetAgitatorSpeed(AGITATOR_PULSE_SPEED);
                    ES_Timer_InitTimer(PULSE_TIMER, PULSE_MS);

                // finished pulsing, pause briefly
                } else if (ThisEvent.EventParam == PULSE_TIMER) {
                    DEBUG_PRINT("[Attack:SHOOT] PULSE_TIMER  agitator off  pausing %u ms\r\n",
                                (unsigned)PAUSE_MS);
                    Shooter_SetAgitatorSpeed(0);
                    ES_Timer_InitTimer(PAUSE_TIMER, PAUSE_MS);
                }

                break;

            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;


    default: break;
    }

    if (makeTransition == TRUE) {
        RunAttackSubHSM(EXIT_EVENT);
        CurrentState = nextState;
        RunAttackSubHSM(ENTRY_EVENT);
    }

    return ThisEvent;
}
