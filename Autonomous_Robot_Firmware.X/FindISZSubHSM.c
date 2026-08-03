/*
 * File: FindISZSubHSM.c
 *
 * Sub-state machine for the FIND_ISZ phase of the TQC robot mission.
 * Called by RobotHSM when in the FIND_ISZ top-level state.
 *
 * State sequence:
 *   INIT -> ALIGN(stub) -> DRIVE_TO_TAPE -> SQUARE_TO_TAPE ->
 *   FOLLOW_FRONT_TAPE -> TURN_CORNER -> FOLLOW_RIGHT_TAPE -> ARRIVED_ISZ
 *
 * Obstacle avoidance (triggered from either follow-side state):
 *   -> OBS_TURN (-90 deg) -> OBS_DRIVE (encoder dist) -> OBS_CLEAR (drive to tape)
 *   -> OBS_REALIGN (square to tape) -> FOLLOW_LEFT_TAPE  (or RIGHT if was LEFT)
 *
 * Timer assignments (all route to PostRobotHSM via ES_Configure.h):
 *   STARTUP_TIMER (0) -- INIT delay, TURN_CORRECTION timeout
 *   CORNER_TIMER  (1) -- sustained FC trip for corner detection
 *   LOSTTAPE_TIMER(2) -- lost-tape arc/stop (reserved)
 *
 * Uncomment FULLAUTO to disable serial step control and run autonomously.
 */

//#define FULLAUTO

#include "ES_Configure.h"
#include "ES_Framework.h"
#include "BOARD.h"
#include "RobotHSM.h"
#include "FindISZSubHSM.h"
#include "drivetrain.h"
#include "sensors.h"
#include "SensorEventChecker.h"
#include "serial.h"
#include "lidar.h"
#include <stdio.h>
#include <string.h>

#define LOG(...) printf(__VA_ARGS__)

/*******************************************************************************
 * TIMER NUMBERS -- must match TIMERX_RESP_FUNC entries in ES_Configure.h
 ******************************************************************************/
#define TIMER_STARTUP    0
#define TIMER_CORNER     1
#define TIMER_LOST_TAPE  2

/*******************************************************************************
 * SPEED CONSTANTS
 ******************************************************************************/
#define DRIVE_SPEED      60
#define DRIVE_SLOW       55
#define ROTATE_SPEED     60
#define STEER_STRONG     70
#define STEER_WEAK        0

/*******************************************************************************
 * TIMING CONSTANTS (milliseconds)
 ******************************************************************************/
#define STARTUP_DELAY_MS   2000UL
#define CORNER_HOLD_MS      100UL

#define TURN_MS            1000UL

/*******************************************************************************
 * BEACON ALIGN CONSTANTS
 ******************************************************************************/
#define BEACON_ALIGN_SPEED        50
#define BEACON_ALIGN_SAFETY_TICKS (TICKS_FOR_90DEG * 5U)
#define BEACON_ALIGN_SPAN_MIN     4U
#define ALIGN_BACKUP_TICKS        133U   /* ~2.5 inches back after centering */

/* Noise gate: weak signals (above BEACON_DETECT_THRESHOLD but below
 * BEACON_RAIL_THRESHOLD) must come from at least this far away to be real. */
#define BEACON_WEAK_MIN_DIST_CM   30
extern uint16_t Sensors_ReadBeaconADValue(void);

static uint8_t BeaconIsReal(void) {
    uint16_t adVal = Sensors_ReadBeaconADValue();
    uint16_t dist  = LIDAR_GetDistance();
    LOG("BEACON: signal detected (ADC=%u, LiDAR=%u cm)\r\n", adVal, dist);
    if (adVal >= BEACON_RAIL_THRESHOLD) return TRUE;
    if (dist < BEACON_WEAK_MIN_DIST_CM) {
        LOG("BEACON: weak signal blocked -- LiDAR too close (%u cm < %d cm)\r\n",
            dist, BEACON_WEAK_MIN_DIST_CM);
        return FALSE;
    }
    return TRUE;
}

/*******************************************************************************
 * OBSTACLE AVOIDANCE CONSTANTS
 ******************************************************************************/
#define AVOID_DRIVE_SPEED  100
#define AVOID_DRIVE_DIST   700U   /* encoder ticks across field */
#define OBS_BACK_SPEED     50     /* reverse speed during pre-turn backup */
#define OBS_BACK_STEER     30     /* weaker-side speed when tape-correcting in reverse */
#define OBS_BACK_TICKS     133U   /* ~2.5 inches */
#define OBS_TURN_DEG       90    /* commanded degrees to achieve ~90 deg physical (framework encoder undercounts vs blocking test) */
#define OBS_ROTATE_SPEED   85     /* higher than ROTATE_SPEED to overcome friction and sync-correction throttling */


/*******************************************************************************
 * TAPE STATE BITMASK HELPERS
 ******************************************************************************/
#define TAPE_BIT(s)   (1u << (uint8_t)(s))
#define TAPE_FL       TAPE_BIT(TAPE_FRONT_LEFT)
#define TAPE_FR       TAPE_BIT(TAPE_FRONT_RIGHT)
#define TAPE_FC       TAPE_BIT(TAPE_FRONT_CENTER)
#define TAPE_BL       TAPE_BIT(TAPE_BACK_LEFT)
#define TAPE_BR       TAPE_BIT(TAPE_BACK_RIGHT)

/*******************************************************************************
 * SERIAL COMMAND BUFFER
 ******************************************************************************/
#define CMD_BUF_LEN  16
static char          CmdBuf[CMD_BUF_LEN];
static unsigned char CmdLen = 0;

/*******************************************************************************
 * STATE ENUM
 ******************************************************************************/
typedef enum {
    SM_INIT,
    SM_ALIGN,
    SM_DRIVE_TO_TAPE,
    SM_SQUARE_TO_TAPE,
    SM_FOLLOW_FRONT_TAPE,
    SM_OBS_TURN,
    SM_OBS_DRIVE,
    SM_OBS_CORRECT,
    SM_OBS_CLEAR,
    SM_OBS_REALIGN,
    SM_TURN_CORNER,
    SM_FOLLOW_RIGHT_TAPE,   /* original side tape: FL-primary, tape on left */
    SM_FOLLOW_LEFT_TAPE,    /* after crossing field: FR-primary, tape on right */
    SM_TURN_CORRECTION,
    SM_BRAKING,
    SM_ARRIVED_ISZ,
} FindISZState_t;

/*******************************************************************************
 * MODULE VARIABLES
 ******************************************************************************/
static FindISZState_t CurrentState    = SM_INIT;
static FindISZState_t obs_return_state;

static uint8_t tape_state = 0;
static uint8_t prox_state = 0;

static uint8_t state_ready_to_adv = 0;
static uint8_t prev_ready_printed = 0;
static uint8_t auto_mode          = 0;

static uint8_t obs_pending    = 0;
static uint8_t obs_turn_phase = 0;   /* 0=backing up, 1=rotating */
static uint8_t obs_corrected  = 0;   /* set after correction fires; blocks a second one same cross */
static uint16_t obs_correct_remaining = 0;  /* remaining encoder ticks when correction triggered */
static FindISZState_t obs_goto = SM_ARRIVED_ISZ;   /* pending OBS step target, SM_ARRIVED_ISZ = none */
static uint8_t corr_allowed   = 0;

#define NO_PENDING_TRANSITION ((FindISZState_t)0xFF)
static FindISZState_t pending_transition = NO_PENDING_TRANSITION;

static uint8_t  fc_correcting      = 0;   /* 0=off  1=FC hit, waiting FL ON  2=FL seen, waiting FL OFF */
static uint8_t  front_tape_settled = 0;   /* set once 500 ms after entering FOLLOW_FRONT_TAPE; never cleared mid-state */

static uint8_t  sq_phase    = 0;
static uint8_t  sq_fr_first = 0;

static uint8_t  align_phase       = 0;
static uint8_t  align_beacon_seen = 0;
static uint16_t align_lidar_dist  = 0;   /* LiDAR distance (cm) captured after beacon lock */
static uint8_t  came_from_right_wall = 1; /* captured from CurrentState when corner fires */

static FindISZState_t brake_next_state = SM_INIT;  /* state to enter after 200 ms brake */

/*******************************************************************************
 * FORWARD DECLARATION
 ******************************************************************************/
static void FindISZ_GotoState(FindISZState_t new_state);
static void FindISZ_DirectGoto(FindISZState_t new_state);

/*******************************************************************************
 * MOTOR HELPERS
 ******************************************************************************/
static void Drive_Stop(void)       { StopEncoders(); Drivetrain_LeftMtrSpeed(0); Drivetrain_RightMtrSpeed(0); }
static void Drive_SteerRight(void) { Drivetrain_LeftMtrSpeed(STEER_STRONG); Drivetrain_RightMtrSpeed(STEER_WEAK); }
static void Drive_SteerLeft(void)  { Drivetrain_LeftMtrSpeed(STEER_WEAK);   Drivetrain_RightMtrSpeed(STEER_STRONG); }

/*******************************************************************************
 * STATE NAME / SEQUENCE HELPERS
 ******************************************************************************/
static const char *ProxName(uint16_t p) {
    switch (p) {
        case PROX_FRONT_CENTER: return "FRONT_CENTER";
        case PROX_FRONT_RIGHT:  return "FRONT_RIGHT";
        case PROX_FRONT_LEFT:   return "FRONT_LEFT";
        case PROX_BACK_RIGHT:   return "BACK_RIGHT";
        case PROX_BACK_LEFT:    return "BACK_LEFT";
        default:                return "UNKNOWN";
    }
}

static const char *StateName(FindISZState_t s) {
    switch (s) {
        case SM_INIT:              return "INIT";
        case SM_ALIGN:             return "ALIGN";
        case SM_DRIVE_TO_TAPE:     return "DRIVE_TO_TAPE";
        case SM_SQUARE_TO_TAPE:    return "SQUARE_TO_TAPE";
        case SM_FOLLOW_FRONT_TAPE: return "FOLLOW_FRONT_TAPE";
        case SM_OBS_TURN:          return "OBS_TURN";
        case SM_OBS_DRIVE:         return "OBS_DRIVE";
        case SM_OBS_CORRECT:       return "OBS_CORRECT";
        case SM_OBS_CLEAR:         return "OBS_CLEAR";
        case SM_OBS_REALIGN:       return "OBS_REALIGN";
        case SM_TURN_CORNER:       return "TURN_CORNER";
        case SM_FOLLOW_RIGHT_TAPE: return "FOLLOW_RIGHT_TAPE";
        case SM_FOLLOW_LEFT_TAPE:  return "FOLLOW_LEFT_TAPE";
        case SM_TURN_CORRECTION:   return "TURN_CORRECTION";
        case SM_BRAKING:           return "BRAKING";
        case SM_ARRIVED_ISZ:       return "ARRIVED_ISZ";
        default:                   return "?";
    }
}

static FindISZState_t NextState(FindISZState_t s) {
    switch (s) {
        case SM_INIT:              return SM_ALIGN;
        case SM_ALIGN:             return SM_DRIVE_TO_TAPE;
        case SM_DRIVE_TO_TAPE:     return SM_SQUARE_TO_TAPE;
        case SM_SQUARE_TO_TAPE:    return SM_FOLLOW_FRONT_TAPE;
        case SM_FOLLOW_FRONT_TAPE: return SM_TURN_CORNER;
        case SM_TURN_CORNER:       return SM_FOLLOW_RIGHT_TAPE;
        case SM_FOLLOW_RIGHT_TAPE: return SM_ARRIVED_ISZ;
        case SM_FOLLOW_LEFT_TAPE:  return SM_ARRIVED_ISZ;
        default:                   return SM_ARRIVED_ISZ;
    }
}

/*******************************************************************************
 * READY / AUTO ADVANCE
 ******************************************************************************/
static void FindISZ_ReadyOrAuto(void) {
    if (auto_mode && CurrentState != SM_ARRIVED_ISZ) {
        if (obs_pending) {
            obs_pending = 0;
            pending_transition = SM_OBS_TURN;
        } else if (obs_goto != SM_ARRIVED_ISZ) {
            pending_transition = obs_goto;
            obs_goto = SM_ARRIVED_ISZ;
        } else {
            pending_transition = NextState(CurrentState);
        }
    } else if (!prev_ready_printed) {
        LOG(">>> %s ready -- type 'next' to continue\r\n", StateName(CurrentState));
        prev_ready_printed = 1;
    }
}

/*******************************************************************************
 * SERIAL COMMAND DISPATCH
 ******************************************************************************/
static void PrintHelp(void) {
    LOG("Commands: next  reset  stop  auto  step  help\r\n");
    LOG("Jump: init(0) align(1) drive(2) square(3) front(4) corner(5) right(6) left(7) arrived(8)\r\n\r\n");
}

static void Cmd_Reset(void) { CmdLen = 0; CmdBuf[0] = '\0'; }

static int ParseStateCmd(const char *cmd, FindISZState_t *out) {
    if (!strcmp(cmd,"init")    || !strcmp(cmd,"0")) { *out=SM_INIT;              return 1; }
    if (!strcmp(cmd,"align")   || !strcmp(cmd,"1")) { *out=SM_ALIGN;             return 1; }
    if (!strcmp(cmd,"drive")   || !strcmp(cmd,"2")) { *out=SM_DRIVE_TO_TAPE;     return 1; }
    if (!strcmp(cmd,"square")  || !strcmp(cmd,"3")) { *out=SM_SQUARE_TO_TAPE;    return 1; }
    if (!strcmp(cmd,"front")   || !strcmp(cmd,"4")) { *out=SM_FOLLOW_FRONT_TAPE; return 1; }
    if (!strcmp(cmd,"corner")  || !strcmp(cmd,"5")) { *out=SM_TURN_CORNER;       return 1; }
    if (!strcmp(cmd,"right")   || !strcmp(cmd,"6")) { *out=SM_FOLLOW_RIGHT_TAPE; return 1; }
    if (!strcmp(cmd,"left")    || !strcmp(cmd,"7")) { *out=SM_FOLLOW_LEFT_TAPE;  return 1; }
    if (!strcmp(cmd,"arrived") || !strcmp(cmd,"8")) { *out=SM_ARRIVED_ISZ;       return 1; }
    return 0;
}

static void DispatchCommand(const char *cmd) {
    FindISZState_t target;
    if (!strcmp(cmd, "next")) {
        if (obs_pending) {
            obs_pending = 0;
            FindISZ_GotoState(SM_OBS_TURN);
        } else if (obs_goto != SM_ARRIVED_ISZ) {
            FindISZState_t t = obs_goto;
            obs_goto = SM_ARRIVED_ISZ;
            FindISZ_GotoState(t);
        } else {
            FindISZ_GotoState(NextState(CurrentState));
        }
    } else if (!strcmp(cmd, "reset")) {
        LOG("FindISZ: RESET\r\n");
        tape_state  = 0;
        prox_state  = 0;
        auto_mode   = 0;
        obs_pending = 0;
        FindISZ_GotoState(SM_INIT);
    } else if (!strcmp(cmd, "stop")) {
        auto_mode = 0;
        Drive_Stop();
        FindISZ_GotoState(SM_ARRIVED_ISZ);
    } else if (!strcmp(cmd, "auto")) {
        auto_mode = 1;
        LOG("FindISZ: AUTO mode ON\r\n");
        if (state_ready_to_adv && CurrentState != SM_ARRIVED_ISZ) {
            FindISZ_GotoState(NextState(CurrentState));
        }
    } else if (!strcmp(cmd, "step")) {
        auto_mode = 0;
        LOG("FindISZ: STEP mode\r\n");
    } else if (!strcmp(cmd, "help")) {
        PrintHelp();
    } else if (ParseStateCmd(cmd, &target)) {
        FindISZ_GotoState(target);
    } else {
        LOG("Unknown: '%s' (type 'help')\r\n", cmd);
    }
}

/*******************************************************************************
 * STATE TRANSITION
 ******************************************************************************/
/* Direct transition — bypasses brake. Used only by SM_BRAKING itself. */
static void FindISZ_DirectGoto(FindISZState_t new_state) {
    LOG("FindISZ: BRAKING -> %s\r\n", StateName(new_state));
    RunFindISZSubHSM(EXIT_EVENT);
    CurrentState       = new_state;
    state_ready_to_adv = 0;
    prev_ready_printed = 0;
    RunFindISZSubHSM(ENTRY_EVENT);
}

/* Normal transition — always brakes for 200 ms before entering new state. */
static void FindISZ_GotoState(FindISZState_t new_state) {
    LOG("FindISZ: %s -> BRAKING -> %s\r\n", StateName(CurrentState), StateName(new_state));
    RunFindISZSubHSM(EXIT_EVENT);
    brake_next_state   = new_state;
    CurrentState       = SM_BRAKING;
    state_ready_to_adv = 0;
    prev_ready_printed = 0;
    RunFindISZSubHSM(ENTRY_EVENT);
}

/*******************************************************************************
 * PUBLIC FUNCTIONS
 ******************************************************************************/

uint8_t InitFindISZSubHSM(void) {
    CurrentState       = SM_INIT;
    state_ready_to_adv = 0;
    prev_ready_printed = 0;
    auto_mode          = 0;
    tape_state         = 0;
    prox_state         = 0;
    obs_pending        = 0;
    obs_goto           = SM_ARRIVED_ISZ;
    fc_correcting      = 0;
    pending_transition = NO_PENDING_TRANSITION;
    Cmd_Reset();

#ifdef FULLAUTO
    auto_mode = 1;
    LOG("\r\n=== FindISZ SubHSM -- FULLAUTO mode ===\r\n");
#else
    LOG("\r\n=== FindISZ SubHSM -- step mode ===\r\n");
    LOG("Sequence: INIT -> ALIGN -> DRIVE_TO_TAPE -> SQUARE_TO_TAPE\r\n");
    LOG("       -> FOLLOW_FRONT_TAPE -> TURN_CORNER -> FOLLOW_RIGHT_TAPE -> ARRIVED_ISZ\r\n");
    PrintHelp();
#endif

    ES_Event returnEvent = RunFindISZSubHSM(INIT_EVENT);
    return (returnEvent.EventType == ES_NO_EVENT);
}

ES_Event RunFindISZSubHSM(ES_Event ThisEvent) {
    ES_EventTyp_t EventType = ThisEvent.EventType;
    uint16_t      Param     = ThisEvent.EventParam;

    if (EventType == ES_INIT) {
        RunFindISZSubHSM(ENTRY_EVENT);
        ThisEvent.EventType = ES_NO_EVENT;
        return ThisEvent;
    }

    if (EventType == TAPE_ON)        tape_state |=  TAPE_BIT(Param);
    if (EventType == TAPE_OFF)       tape_state &= ~TAPE_BIT(Param);
    if (EventType == PROX_TRIGGERED) prox_state |=  (1u << Param);
    if (EventType == PROX_CLEARED)   prox_state &= ~(1u << Param);

#ifndef FULLAUTO
    if (EventType == ES_KEYINPUT) {
        char c = (char)Param;
        if (c == '\r' || c == '\n') {
            CmdBuf[CmdLen] = '\0';
            if (CmdLen > 0) {
                LOG("\r\n");
                DispatchCommand(CmdBuf);
                Cmd_Reset();
            }
        } else if (CmdLen < CMD_BUF_LEN - 1) {
            PutChar(c);
            CmdBuf[CmdLen++] = c;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        return ThisEvent;
    }
#endif

    /* ---------------------------------------------------------------------- */
    switch (CurrentState) {

    /* ---------------------------------------------------------------------- */
    case SM_INIT:
        switch (EventType) {
            case ES_ENTRY:
                Drive_Stop();
                ES_Timer_InitTimer(TIMER_STARTUP, STARTUP_DELAY_MS);
                break;
            case ES_EXIT:
                ES_Timer_StopTimer(TIMER_STARTUP);
                break;
            case ES_TIMEOUT:
                if (Param == TIMER_STARTUP) {
                    state_ready_to_adv = 1;
                    FindISZ_ReadyOrAuto();
                }
                break;
            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    /* ---------------------------------------------------------------------- */
    /*  SM_ALIGN: spin CW until beacon detected, back up, then advance. */
    case SM_ALIGN:
        switch (EventType) {
            case ES_ENTRY:
                Drivetrain_RotateRaw(BEACON_ALIGN_SPEED);
                LOG("ALIGN: searching for beacon CW\r\n");
                break;
            case ES_EXIT:
                Drive_Stop();
                break;
            case BEACON_EVENT:
                if ((int8_t)Param == BEACON_DETECTED && BeaconIsReal()) {
                    LIDAR_Update();
                    align_lidar_dist = LIDAR_GetDistance();
                    LOG("ALIGN: beacon found @ %u cm, backing up 2.5 in\r\n", align_lidar_dist);
                    Drivetrain_Advance(-ALIGN_BACKUP_TICKS);
                    Drivetrain_LeftMtrSpeed(-DRIVE_SPEED);
                    Drivetrain_RightMtrSpeed(-DRIVE_SPEED);
                }
                break;
            case ENCODER_EVENT:
                Drive_Stop();
                LOG("ALIGN: backed up, LiDAR=%u cm, ready\r\n", align_lidar_dist);
                state_ready_to_adv = 1;
                FindISZ_ReadyOrAuto();
                break;
            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    /* ---------------------------------------------------------------------- */
    case SM_DRIVE_TO_TAPE:
        switch (EventType) {
            case ES_ENTRY:
                /* always drive forward -- wait for off->on transition, not static on-tape check */
                Drivetrain_Advance(TICKS_FOR_ADVANCE_FAR);
                Drivetrain_LeftMtrSpeed(DRIVE_SPEED);
                Drivetrain_RightMtrSpeed(DRIVE_SPEED);
                break;
            case TAPE_ON:
                if (state_ready_to_adv) break;
                if (Param == TAPE_FRONT_LEFT || Param == TAPE_FRONT_RIGHT || Param == TAPE_FRONT_CENTER) {
                    StopEncoders();
                    Drivetrain_Brake();
                    Drive_Stop();
                    state_ready_to_adv = 1;
                    FindISZ_ReadyOrAuto();
                }
                break;
            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    /* ---------------------------------------------------------------------- */
    /*  SM_SQUARE_TO_TAPE
     *  Phase 0: drive forward until a front sensor trips.
     *  Phase 1: rotate CW, wait for FL ON  (FR hit first; FL was off)
     *  Phase 2: rotate CW, wait for FL OFF (normal exit; or special intermediate)
     *  Phase 3: rotate CW, wait for FL ON  (special final: after FL ON->OFF, need ON again) */
    case SM_SQUARE_TO_TAPE:
        switch (EventType) {
            case ES_ENTRY:
                sq_phase    = 0;
                sq_fr_first = 0;
                if (tape_state & (TAPE_FL | TAPE_FC)) {
                    sq_phase = 2;
                    Drivetrain_RotateRaw(ROTATE_SPEED);
                    LOG("SQ: FL/FC already on -- rotating CW\r\n");
                } else if (tape_state & TAPE_FR) {
                    sq_phase    = 1;
                    sq_fr_first = 1;
                    Drivetrain_RotateRaw(ROTATE_SPEED);
                    LOG("SQ: FR already on -- rotating CW, wait FL on\r\n");
                } else {
                    Drivetrain_Advance(TICKS_FOR_ADVANCE_FAR);
                    Drivetrain_LeftMtrSpeed(DRIVE_SPEED);
                    Drivetrain_RightMtrSpeed(DRIVE_SPEED);
                }
                break;

            case TAPE_ON:
                if (sq_phase == 0) {
                    if (Param != TAPE_FRONT_LEFT && Param != TAPE_FRONT_RIGHT &&
                        Param != TAPE_FRONT_CENTER) break;
                    Drive_Stop();
                    if (tape_state & (TAPE_FL | TAPE_FC)) {
                        sq_phase = 2;
                        Drivetrain_RotateRaw(ROTATE_SPEED);
                        LOG("SQ: FL/FC -- rotating CW, wait FL off\r\n");
                    } else {
                        sq_phase    = 1;
                        sq_fr_first = 1;
                        Drivetrain_RotateRaw(ROTATE_SPEED);
                        LOG("SQ: FR first -- rotating CW, wait FL on\r\n");
                    }
                } else if (sq_phase == 1 && Param == TAPE_FRONT_LEFT) {
                    sq_phase = 2;
                    LOG("SQ: FL on -- wait FL off\r\n");
                } else if (sq_phase == 3 && Param == TAPE_FRONT_LEFT) {
                    Drive_Stop();
                    LOG("SQ: squared (FR-first)\r\n");
                    state_ready_to_adv = 1;
                    FindISZ_ReadyOrAuto();
                }
                break;

            case TAPE_OFF:
                if (sq_phase == 2 && Param == TAPE_FRONT_LEFT) {
                    if (sq_fr_first) {
                        sq_phase = 3;
                        LOG("SQ: FL off -- wait FL on again\r\n");
                    } else {
                        Drive_Stop();
                        LOG("SQ: squared\r\n");
                        state_ready_to_adv = 1;
                        FindISZ_ReadyOrAuto();
                    }
                }
                break;

            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    /* ---------------------------------------------------------------------- */
    case SM_TURN_CORNER:
        switch (EventType) {
            case ES_ENTRY:
                InitEncoders(245, 1, -1);  /* 245 ticks CW; Drivetrain_Rotate(90) was 246 — reduced to compensate coast overshoot */
                Drivetrain_RotateRaw(ROTATE_SPEED);
                break;
            case ENCODER_EVENT:
                LOG("FindISZ: %s complete\r\n", StateName(CurrentState));
                state_ready_to_adv = 1;
                FindISZ_ReadyOrAuto();
                break;
            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    /* ---------------------------------------------------------------------- */
    /*  SM_FOLLOW_FRONT_TAPE
     *  Follows the front tape line using both FL (steer right) and FR (steer left).
     *  Corner detection via sustained FC trip.
     *  PROX_TRIGGERED is ignored here -- obstacle avoidance only on side tape.  */
    case SM_FOLLOW_FRONT_TAPE:
        switch (EventType) {
            case ES_ENTRY:
                corr_allowed        = 1;
                fc_correcting       = 0;
                front_tape_settled  = 0;
                ES_Timer_StopTimer(TIMER_CORNER);
                ES_Timer_InitTimer(TIMER_STARTUP, 500UL);
                if (tape_state & TAPE_FL)      { corr_allowed = 0; Drive_SteerRight(); }
                else if (tape_state & TAPE_FC) { Drive_SteerRight(); }
                else                           { Drive_SteerLeft(); }
                break;

            case ES_EXIT:
                fc_correcting = 0;
                ES_Timer_StopTimer(TIMER_CORNER);
                ES_Timer_StopTimer(TIMER_STARTUP);
                break;

            case TAPE_ON:
                if (state_ready_to_adv) break;
                if (Param == TAPE_FRONT_LEFT) {
                    if (fc_correcting == 1) {
                        fc_correcting = 2;   /* FL found during correction -- wait for FL OFF */
                        corr_allowed  = 0;   /* lock out any future FC correction */
                    } else {
                        corr_allowed = 0;
                        Drive_SteerRight();
                    }
                } else if (Param == TAPE_FRONT_RIGHT) {
                    if (!fc_correcting) Drive_SteerLeft();
                } else if (Param == TAPE_FRONT_CENTER) {
                    ES_Timer_InitTimer(TIMER_CORNER, CORNER_HOLD_MS);
                    if (corr_allowed && !fc_correcting && !(tape_state & TAPE_FL) && !(tape_state & TAPE_FR)) {
                        fc_correcting = 1;
                        Drive_SteerRight();
                    }
                }
                break;

            case TAPE_OFF:
                if (state_ready_to_adv) break;
                if (Param == TAPE_FRONT_LEFT) {
                    if (fc_correcting == 2) {
                        fc_correcting = 0;
                        Drive_SteerLeft();   /* FL cleared after FC correction -- back to snake */
                    } else if (!(tape_state & TAPE_FL) && !(tape_state & TAPE_FR)) {
                        Drive_SteerLeft();
                    }
                } else if (Param == TAPE_FRONT_RIGHT) {
                    if (!fc_correcting && !(tape_state & TAPE_FL) && !(tape_state & TAPE_FR))
                        Drive_SteerLeft();
                } else if (Param == TAPE_FRONT_CENTER) {
                    ES_Timer_StopTimer(TIMER_CORNER);
                    /* fc_correcting intentionally not cleared -- still need FL on/off */
                }
                break;

            case PROX_TRIGGERED:
                if (state_ready_to_adv) break;
                if (Param == PROX_BACK_RIGHT || Param == PROX_BACK_LEFT) break;
                Drive_Stop();
                obs_return_state = SM_FOLLOW_RIGHT_TAPE;
                LOG("OBS: obstacle at front tape by %s -- skipping to right tape\r\n", ProxName(Param));
                FindISZ_GotoState(SM_OBS_TURN);
                break;

            case ES_TIMEOUT:
                if (Param == TIMER_STARTUP) {
                    front_tape_settled = 1;
                } else if (Param == TIMER_CORNER && front_tape_settled) {
                    Drive_Stop();
                    LOG("FindISZ: corner detected\r\n");
                    state_ready_to_adv = 1;
                    FindISZ_ReadyOrAuto();
                }
                break;

            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    /* ---------------------------------------------------------------------- */
    /*  SM_FOLLOW_RIGHT_TAPE
     *  Follows right-side tape with FL as primary sensor (tape is on robot's left).
     *  PROX_TRIGGERED triggers obstacle avoidance.                             */
    case SM_FOLLOW_RIGHT_TAPE:
        switch (EventType) {
            case ES_ENTRY:
                ES_Timer_StopTimer(TIMER_CORNER);
                if      (tape_state & TAPE_FL) Drive_SteerRight();
                else                           Drive_SteerLeft();
                break;

            case ES_EXIT:
                ES_Timer_StopTimer(TIMER_CORNER);
                break;

            case TAPE_ON:
                if (state_ready_to_adv) break;
                if (Param == TAPE_FRONT_LEFT) {
                    Drive_SteerRight();
                } else if (Param == TAPE_FRONT_CENTER) {
                    ES_Timer_InitTimer(TIMER_CORNER, CORNER_HOLD_MS);
                }
                break;

            case TAPE_OFF:
                if (state_ready_to_adv) break;
                if (Param == TAPE_FRONT_LEFT) {
                    if (!(tape_state & TAPE_FL))
                        Drive_SteerLeft();
                } else if (Param == TAPE_FRONT_CENTER) {
                    ES_Timer_StopTimer(TIMER_CORNER);
                }
                break;

            case PROX_TRIGGERED:
                if (state_ready_to_adv) break;
                if (Param == PROX_BACK_RIGHT || Param == PROX_BACK_LEFT) break;
                Drive_Stop();
                obs_return_state   = CurrentState;
                obs_pending        = 1;
                state_ready_to_adv = 1;
                prev_ready_printed = 0;
                LOG("OBS: obstacle detected by %s -- type 'next' to avoid\r\n", ProxName(Param));
                FindISZ_ReadyOrAuto();
                break;

            case ES_TIMEOUT:
                if (Param == TIMER_CORNER) {
                    Drive_Stop();
                    came_from_right_wall = (CurrentState == SM_FOLLOW_RIGHT_TAPE);
                    LOG("FindISZ: corner detected (from %s wall)\r\n",
                        came_from_right_wall ? "right" : "left");
                    state_ready_to_adv = 1;
                    FindISZ_ReadyOrAuto();
                }
                break;

            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    /* ---------------------------------------------------------------------- */
    /*  SM_FOLLOW_LEFT_TAPE
     *  Follows left-side tape (after crossing field) with FR as primary sensor
     *  (tape is on robot's right). Symmetric to FOLLOW_RIGHT_TAPE.
     *  PROX_TRIGGERED triggers obstacle avoidance back across the field.       */
    case SM_FOLLOW_LEFT_TAPE:
        switch (EventType) {
            case ES_ENTRY:
                ES_Timer_StopTimer(TIMER_CORNER);
                if      (tape_state & TAPE_FR) Drive_SteerLeft();
                else                           Drive_SteerRight();
                break;

            case ES_EXIT:
                ES_Timer_StopTimer(TIMER_CORNER);
                break;

            case TAPE_ON:
                if (state_ready_to_adv) break;
                if (Param == TAPE_FRONT_RIGHT) {
                    Drive_SteerLeft();
                } else if (Param == TAPE_FRONT_CENTER) {
                    ES_Timer_InitTimer(TIMER_CORNER, CORNER_HOLD_MS);
                }
                break;

            case TAPE_OFF:
                if (state_ready_to_adv) break;
                if (Param == TAPE_FRONT_RIGHT) {
                    if (!(tape_state & TAPE_FR))
                        Drive_SteerRight();
                } else if (Param == TAPE_FRONT_CENTER) {
                    ES_Timer_StopTimer(TIMER_CORNER);
                }
                break;

            case PROX_TRIGGERED:
                if (state_ready_to_adv) break;
                if (Param == PROX_BACK_RIGHT || Param == PROX_BACK_LEFT) break;
                Drive_Stop();
                obs_return_state   = CurrentState;
                obs_pending        = 1;
                state_ready_to_adv = 1;
                prev_ready_printed = 0;
                LOG("OBS: obstacle detected by %s -- type 'next' to avoid\r\n", ProxName(Param));
                FindISZ_ReadyOrAuto();
                break;

            case ES_TIMEOUT:
                if (Param == TIMER_CORNER) {
                    Drive_Stop();
                    came_from_right_wall = (CurrentState == SM_FOLLOW_RIGHT_TAPE);
                    LOG("FindISZ: corner detected (from %s wall)\r\n",
                        came_from_right_wall ? "right" : "left");
                    state_ready_to_adv = 1;
                    FindISZ_ReadyOrAuto();
                }
                break;

            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    /* ---------------------------------------------------------------------- */
    /*  OBSTACLE AVOIDANCE
     *
     *  OBS_TURN:    phase 0: back up 2.5 in with tape-following in reverse (BL/BR steering)
     *               phase 1: rotate 80 deg via encoder
     *  OBS_DRIVE:   advance AVOID_DRIVE_DIST ticks at speed 100 via encoder
     *  OBS_CLEAR:   drive forward until any front tape sensor trips, then brake
     *  OBS_REALIGN: square to the new tape line (identical logic to SQUARE_TO_TAPE)
     *               exits to the opposite follow state (RIGHT<->LEFT)           */

    case SM_OBS_TURN:
        switch (EventType) {
            case ES_ENTRY:
                obs_corrected         = 0;
                obs_correct_remaining = 0;
                LOG("OBS: turning\r\n");
                if (obs_return_state == SM_FOLLOW_RIGHT_TAPE) {
                    Drivetrain_Rotate(OBS_TURN_DEG);
                    Drivetrain_RotateRaw(OBS_ROTATE_SPEED);
                } else {
                    Drivetrain_Rotate(-OBS_TURN_DEG);
                    Drivetrain_RotateRaw(-OBS_ROTATE_SPEED);
                }
                break;
            case ENCODER_EVENT:
                LOG("OBS: turn complete\r\n");
                obs_goto           = SM_OBS_DRIVE;
                state_ready_to_adv = 1;
                prev_ready_printed = 0;
                FindISZ_ReadyOrAuto();
                break;
            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    case SM_OBS_DRIVE:
        switch (EventType) {
            case ES_ENTRY: {
                uint16_t dist = (obs_correct_remaining > 0) ? obs_correct_remaining : AVOID_DRIVE_DIST;
                obs_correct_remaining = 0;
                Drivetrain_Advance(dist);
                Drivetrain_LeftMtrSpeed(AVOID_DRIVE_SPEED);
                Drivetrain_RightMtrSpeed(AVOID_DRIVE_SPEED);
                break;
            }
            case ENCODER_EVENT:
                Drivetrain_Brake();
                Drive_Stop();
                LOG("OBS: drive complete\r\n");
                obs_goto           = SM_OBS_CLEAR;
                state_ready_to_adv = 1;
                prev_ready_printed = 0;
                FindISZ_ReadyOrAuto();
                break;
            case TAPE_ON:
                if (Param != TAPE_FRONT_LEFT && Param != TAPE_FRONT_RIGHT) break;
                if (obs_corrected) break;
                obs_corrected         = 1;
                obs_correct_remaining = GetEncoderRemaining();
                Drive_Stop();
                LOG("OBS: front tape hit during drive -- correcting 15 deg (%u ticks left)\r\n",
                    obs_correct_remaining);
                FindISZ_GotoState(SM_OBS_CORRECT);
                break;
            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    /* 15-degree nudge away from centre tape, then resume OBS_DRIVE with remaining ticks. */
    case SM_OBS_CORRECT:
        switch (EventType) {
            case ES_ENTRY:
                if (obs_return_state == SM_FOLLOW_RIGHT_TAPE) {
                    Drivetrain_Rotate(-15);
                    Drivetrain_RotateRaw(-OBS_ROTATE_SPEED);
                } else {
                    Drivetrain_Rotate(15);
                    Drivetrain_RotateRaw(OBS_ROTATE_SPEED);
                }
                break;
            case ENCODER_EVENT:
                LOG("OBS: correction done -- resuming drive\r\n");
                FindISZ_GotoState(SM_OBS_DRIVE);
                break;
            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    /* Drive forward until any front sensor hits tape, then brake and go to OBS_REALIGN. */
    case SM_OBS_CLEAR:
        switch (EventType) {
            case ES_ENTRY:
                if (Sensors_ReadTape(TAPE_FRONT_LEFT)   == TAPE_ON_TAPE ||
                    Sensors_ReadTape(TAPE_FRONT_RIGHT)  == TAPE_ON_TAPE ||
                    Sensors_ReadTape(TAPE_FRONT_CENTER) == TAPE_ON_TAPE) {
                    StopEncoders();
                    Drivetrain_Brake();
                    Drive_Stop();
                    LOG("OBS: tape found -- realigning\r\n");
                    obs_goto           = SM_OBS_REALIGN;
                    state_ready_to_adv = 1;
                    prev_ready_printed = 0;
                    FindISZ_ReadyOrAuto();
                } else {
                    Drivetrain_Advance(TICKS_FOR_ADVANCE_FAR);
                    Drivetrain_LeftMtrSpeed(DRIVE_SPEED);
                    Drivetrain_RightMtrSpeed(DRIVE_SPEED);
                }
                break;
            case TAPE_ON:
                if (state_ready_to_adv) break;
                if (Param == TAPE_FRONT_LEFT || Param == TAPE_FRONT_RIGHT) {
                    StopEncoders();
                    Drivetrain_Brake();
                    Drive_Stop();
                    LOG("OBS: tape found -- realigning\r\n");
                    obs_goto           = SM_OBS_REALIGN;
                    state_ready_to_adv = 1;
                    prev_ready_printed = 0;
                    FindISZ_ReadyOrAuto();
                }
                break;
            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    /* Square to the new tape line on the opposite wall.
     * If coming from FOLLOW_RIGHT_TAPE (crossed to left wall): rotate CCW, use FR reference.
     * If coming from FOLLOW_LEFT_TAPE  (crossed to right wall): rotate CW,  use FL reference.
     * Exits to the opposite follow state so we're now tracking the other side. */
    case SM_OBS_REALIGN:
        switch (EventType) {
            case ES_ENTRY:
                sq_phase    = 0;
                sq_fr_first = 0;
                if (obs_return_state == SM_FOLLOW_LEFT_TAPE) {
                    /* crossed to right wall -- square CW using FL reference (same as SQUARE_TO_TAPE) */
                    if (tape_state & (TAPE_FL | TAPE_FC)) {
                        sq_phase = 2;
                        Drivetrain_RotateRaw(ROTATE_SPEED);
                        LOG("OBS_SQ: FL/FC already on -- rotating CW\r\n");
                    } else if (tape_state & TAPE_FR) {
                        sq_phase    = 1;
                        sq_fr_first = 1;
                        Drivetrain_RotateRaw(ROTATE_SPEED);
                        LOG("OBS_SQ: FR already on -- rotating CW, wait FL on\r\n");
                    } else {
                        Drivetrain_Advance(TICKS_FOR_ADVANCE_FAR);
                        Drivetrain_LeftMtrSpeed(DRIVE_SPEED);
                        Drivetrain_RightMtrSpeed(DRIVE_SPEED);
                    }
                } else {
                    /* crossed to left wall -- square CCW using FR reference */
                    if (tape_state & (TAPE_FR | TAPE_FC)) {
                        sq_phase = 2;
                        Drivetrain_RotateRaw(-ROTATE_SPEED);
                        LOG("OBS_SQ: FR/FC already on -- rotating CCW\r\n");
                    } else if (tape_state & TAPE_FL) {
                        sq_phase    = 1;
                        sq_fr_first = 1;
                        Drivetrain_RotateRaw(-ROTATE_SPEED);
                        LOG("OBS_SQ: FL already on -- rotating CCW, wait FR on\r\n");
                    } else {
                        Drivetrain_Advance(TICKS_FOR_ADVANCE_FAR);
                        Drivetrain_LeftMtrSpeed(DRIVE_SPEED);
                        Drivetrain_RightMtrSpeed(DRIVE_SPEED);
                    }
                }
                break;

            case TAPE_ON:
                if (obs_return_state == SM_FOLLOW_LEFT_TAPE) {
                    /* CW squaring, FL reference */
                    if (sq_phase == 0) {
                        if (Param != TAPE_FRONT_LEFT && Param != TAPE_FRONT_RIGHT &&
                            Param != TAPE_FRONT_CENTER) break;
                        ES_Timer_StopTimer(TIMER_STARTUP);
                        Drive_Stop();
                        if (tape_state & (TAPE_FL | TAPE_FC)) {
                            sq_phase = 2;
                            Drivetrain_RotateRaw(ROTATE_SPEED);
                            LOG("OBS_SQ: FL/FC -- rotating CW, wait FL off\r\n");
                        } else {
                            sq_phase    = 1;
                            sq_fr_first = 1;
                            Drivetrain_RotateRaw(ROTATE_SPEED);
                            LOG("OBS_SQ: FR first -- rotating CW, wait FL on\r\n");
                        }
                    } else if (sq_phase == 1 && Param == TAPE_FRONT_LEFT) {
                        sq_phase = 2;
                        LOG("OBS_SQ: FL on -- wait FL off\r\n");
                    } else if (sq_phase == 3 && Param == TAPE_FRONT_LEFT) {
                        Drive_Stop();
                        LOG("OBS_SQ: squared (FR-first, CW)\r\n");
                        obs_goto           = SM_FOLLOW_RIGHT_TAPE;
                        state_ready_to_adv = 1;
                        prev_ready_printed = 0;
                        FindISZ_ReadyOrAuto();
                    }
                } else {
                    /* CCW squaring, FR reference */
                    if (sq_phase == 0) {
                        if (Param != TAPE_FRONT_LEFT && Param != TAPE_FRONT_RIGHT &&
                            Param != TAPE_FRONT_CENTER) break;
                        ES_Timer_StopTimer(TIMER_STARTUP);
                        Drive_Stop();
                        if (tape_state & (TAPE_FR | TAPE_FC)) {
                            sq_phase = 2;
                            Drivetrain_RotateRaw(-ROTATE_SPEED);
                            LOG("OBS_SQ: FR/FC -- rotating CCW, wait FR off\r\n");
                        } else {
                            sq_phase    = 1;
                            sq_fr_first = 1;
                            Drivetrain_RotateRaw(-ROTATE_SPEED);
                            LOG("OBS_SQ: FL first -- rotating CCW, wait FR on\r\n");
                        }
                    } else if (sq_phase == 1 && Param == TAPE_FRONT_RIGHT) {
                        sq_phase = 2;
                        LOG("OBS_SQ: FR on -- wait FR off\r\n");
                    } else if (sq_phase == 3 && Param == TAPE_FRONT_RIGHT) {
                        Drive_Stop();
                        LOG("OBS_SQ: squared (FL-first, CCW)\r\n");
                        obs_goto           = SM_FOLLOW_LEFT_TAPE;
                        state_ready_to_adv = 1;
                        prev_ready_printed = 0;
                        FindISZ_ReadyOrAuto();
                    }
                }
                break;

            case TAPE_OFF:
                if (obs_return_state == SM_FOLLOW_LEFT_TAPE) {
                    /* CW squaring, FL reference */
                    if (sq_phase == 2 && Param == TAPE_FRONT_LEFT) {
                        if (sq_fr_first) {
                            sq_phase = 3;
                            LOG("OBS_SQ: FL off -- wait FL on again\r\n");
                        } else {
                            Drive_Stop();
                            LOG("OBS_SQ: squared (CW)\r\n");
                            obs_goto           = SM_FOLLOW_RIGHT_TAPE;
                            state_ready_to_adv = 1;
                            prev_ready_printed = 0;
                            FindISZ_ReadyOrAuto();
                        }
                    }
                } else {
                    /* CCW squaring, FR reference */
                    if (sq_phase == 2 && Param == TAPE_FRONT_RIGHT) {
                        if (sq_fr_first) {
                            sq_phase = 3;
                            LOG("OBS_SQ: FR off -- wait FR on again\r\n");
                        } else {
                            Drive_Stop();
                            LOG("OBS_SQ: squared (CCW)\r\n");
                            obs_goto           = SM_FOLLOW_LEFT_TAPE;
                            state_ready_to_adv = 1;
                            prev_ready_printed = 0;
                            FindISZ_ReadyOrAuto();
                        }
                    }
                }
                break;

            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    /* ---------------------------------------------------------------------- */
    case SM_TURN_CORRECTION:
        switch (EventType) {
            case ES_ENTRY:
                Drivetrain_RotateRaw(ROTATE_SPEED);
                ES_Timer_InitTimer(TIMER_STARTUP, TURN_MS);
                break;
            case ES_EXIT:
                ES_Timer_StopTimer(TIMER_STARTUP);
                break;
            case TAPE_ON:
                if (Param == TAPE_FRONT_LEFT) {
                    LOG("CORR: FL found -- resuming follow\r\n");
                    FindISZ_GotoState(SM_FOLLOW_FRONT_TAPE);
                }
                break;
            case ES_TIMEOUT:
                if (Param == TIMER_STARTUP) {
                    LOG("CORR: timeout -- resuming follow\r\n");
                    FindISZ_GotoState(SM_FOLLOW_FRONT_TAPE);
                }
                break;
            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    /* ---------------------------------------------------------------------- */
    case SM_BRAKING:
        switch (EventType) {
            case ES_ENTRY:
                Drive_Stop();
                Drivetrain_Brake();
                ES_Timer_InitTimer(TIMER_STARTUP, 200UL);
                break;
            case ES_EXIT:
                ES_Timer_StopTimer(TIMER_STARTUP);
                break;
            case ES_TIMEOUT:
                if (Param == TIMER_STARTUP)
                    FindISZ_DirectGoto(brake_next_state);
                break;
            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    /* ---------------------------------------------------------------------- */
    case SM_ARRIVED_ISZ:
        switch (EventType) {
            case ES_ENTRY:
                if (came_from_right_wall) {
                    Drivetrain_Rotate(-75);
                    Drivetrain_RotateRaw(-ROTATE_SPEED);
                } else {
                    Drivetrain_Rotate(75);
                    Drivetrain_RotateRaw(ROTATE_SPEED);
                }
                LOG("=== ARRIVED_ISZ -- turning 75 deg %s ===\r\n",
                    came_from_right_wall ? "CCW" : "CW");
                break;
            case ENCODER_EVENT:
                Drive_Stop();
                LOG("=== ARRIVED_ISZ -- lidar=%u cm, wall=%s, signaling RobotHSM ===\r\n",
                    align_lidar_dist, came_from_right_wall ? "right" : "left");
                PostRobotHSM((ES_Event){ADVANCE_FINISHED,
                    align_lidar_dist | ((uint16_t)came_from_right_wall << 15)});
                break;
            default: break;
        }
        ThisEvent.EventType = ES_NO_EVENT;
        break;

    default: break;
    }

    /* Execute any deferred auto transition after the switch fully returns,
     * avoiding re-entrant GotoState calls from within entry/exit handlers. */
    if (pending_transition != NO_PENDING_TRANSITION &&
        EventType != ES_ENTRY && EventType != ES_EXIT) {
        FindISZState_t t = pending_transition;
        pending_transition = NO_PENDING_TRANSITION;
        FindISZ_GotoState(t);
    }

    return ThisEvent;
}
