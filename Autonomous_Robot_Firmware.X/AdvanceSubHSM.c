/*
 * File: TemplateSubHSM.c
 * Author: J. Edward Carryer
 * Modified: Gabriel H Elkaim
 *
 * Template file to set up a Heirarchical State Machine to work with the Events and
 * Services Framework (ES_Framework) on the Uno32 for the CMPE-118/L class. Note that
 * this file will need to be modified to fit your exact needs, and most of the names
 * will have to be changed to match your code.
 *
 * There is for a substate machine. Make sure it has a unique name
 *
 * This is provided as an example and a good place to start.
 *
 * History
 * When           Who     What/Why
 * -------------- ---     --------
 * 09/13/13 15:17 ghe      added tattletail functionality and recursive calls
 * 01/15/12 11:12 jec      revisions for Gen2 framework
 * 11/07/11 11:26 jec      made the queue static
 * 10/30/11 17:59 jec      fixed references to CurrentEvent in RunTemplateSM()
 * 10/23/11 18:20 jec      began conversion from SMTemplate.c (02/20/07 rev)
 */


/*******************************************************************************
 * MODULE #INCLUDE                                                             *
 ******************************************************************************/

#include "ES_Configure.h"
#include "ES_Framework.h"
#include "BOARD.h"
#include "RobotHSM.h"
#include "AdvanceSubHSM.h"
#include "drivetrain.h"
#include "SensorEventChecker.h"
#include "sensors.h"
#include <stdbool.h>
#include <stdio.h>

/*******************************************************************************
 * DEBUG OUTPUT                                                                *
 ******************************************************************************/

#define OUTPUT_EVENTS   // comment out to disable debug printing
#define USER_INPUT // comment out to disable user input state transitioning [unimplemented]

#ifdef OUTPUT_EVENTS
#define DEBUG_PRINT(...) printf(__VA_ARGS__)
#else
#define DEBUG_PRINT(...)
#endif

/*******************************************************************************
 * MODULE #DEFINES                                                             *
 ******************************************************************************/
typedef enum {
    InitPSubState,
    SCAN_OBJ1,
    GO_OBJ1_HIDE_LANE,
    GO_OBJ1,
    EMERGE,
    ADVANCE,
    SCAN,
    HIDE,
    BRAKE,
} AdvanceSubHSMState_t;

static const char *StateNames[] = {
    "InitPSubState",
    "SCAN_OBJ1",
    "GO_OBJ1_HIDE_LANE",
    "GO_OBJ1",
    "EMERGE",
    "ADVANCE",
    "SCAN",
    "HIDE",
    "BRAKE",
};



/*******************************************************************************
 * PRIVATE FUNCTION PROTOTYPES                                                 *
 ******************************************************************************/
/* Prototypes for private functions for this machine. They should be functions
   relevant to the behavior of this state machine */

/*******************************************************************************
 * PRIVATE MODULE VARIABLES                                                            *
 ******************************************************************************/
/* You will need MyPriority and the state variable; you may need others as well.
 * The type of state variable should match that of enum in header file. */

#define BRAKE_TIMER 0
#define HIDE_TIMER 1
#define INACTIVE_TAPE_TIMER 2
#define BRAKE_MS 250
#define HIDE_MS 1000
#define CROSSING_FIELD_INACTIVE_TAPE_MS 3000 // need to verify
#define CENTER_TO_EDGE_INACTIVE_TAPE_MS 1000 // need to verify

#define MIN_LIDAR_DIST         0    // cm; need to verify
#define OBJ1_MAX_LIDAR_DIST    70   // cm; need to verify
#define GENERAL_MAX_LIDAR_DIST 40   // cm; need to verify

#define NUM_OBSTACLES 3

#define OBJ1_ANGLE_FOR_HIDE_CENTER 5    // need to verify
#define OBJ1_ANGLE_FOR_HIDE_FAR 45       // need to verify
#define OBJ1_ANGLE_FOR_ADVANCE_CUR 30    // need to verify

#define ANGLE_FOR_HIDE_CENTER 5    // need to verify
#define ANGLE_FOR_HIDE_FAR 45       // need to verify
#define ANGLE_FOR_ADVANCE_CUR 45    // need to verify

static AdvanceSubHSMState_t CurrentState = InitPSubState; // <- change name to match ENUM
static uint8_t MyPriority;
static AdvanceSubHSMState_t revertState = InitPSubState; // this is for braking

// state entry action flag
static bool Entry_Flag = FALSE;

typedef enum {LEFT, CENTER, RIGHT} Lane;
static Lane  advanceLane;       // which outer lane to advance on
static Lane  hideLane;       // which of the 3 lanes to hide behind
static uint16_t ticksToHideLane;
static uint16_t ticksToAdvanceLane;
static uint8_t  obstaclesPassed = 0;
static uint8_t objAngle = 0;            // angle from robot to next object
static bool waitingForIRSensor = 0; // use for travelling to RIGHT or LEFT lanes
static signed char faceObjectDir; // use just for obj 1 states
static signed char faceAdvanceLaneDir; // use just for obj 1 states
static signed char advLaneRelativeDir;
static signed char emergeTurnDir; // 1: robot turn right after emerge, -1: opposite
static char encEventCount = 0;
static char brakeTimeoutCount = 0;
static uint16_t inactiveTapeMS_HL;
static uint16_t inactiveTapeMS_AL;

/*******************************************************************************
 * PRIVATE HELPER FUNCTIONS                                                            *
 ******************************************************************************/

// macro for transitioning states
#define STATE_TRANSITION(newState) Entry_Flag = TRUE; nextState = newState; makeTransition = TRUE; ThisEvent.EventType = ES_NO_EVENT

#ifdef OUTPUT_EVENTS
static const char* LaneToStr(Lane l) {
    switch (l) {
        case LEFT:   return "LEFT";
        case CENTER: return "CENTER";
        case RIGHT:  return "RIGHT";
        default:     return "?";
    }
}
#endif

// scan for next obstacle depending on lane currently in
void Scan(void) {
    // current lane is advance lane since advanceLane updates only after scanning
    if (advanceLane == RIGHT) {
        Drivetrain_Rotate(-90); // pan left when scanning from right side
        emergeTurnDir = 1;      // turn right to re-face forward after emerging
    } else {
        Drivetrain_Rotate(90);  // pan right when scanning from left side
        emergeTurnDir = -1;     // turn left to re-face forward after emerging
    }
    DEBUG_PRINT("[Scan] advanceLane=%s  rotating=%s  emergeTurnDir=%d\r\n",
                LaneToStr(advanceLane),
                (advanceLane == RIGHT) ? "-90 (pan left)" : "+90 (pan right)",
                (int)emergeTurnDir);
    return;
}

void CalculateLanes(uint16_t lidarDist) {
    // get value of encoder and calculate heading angle (90 degrees * % of turn completed)
    unsigned int encoderVal = (Sensors_LeftEncoderGet() + Sensors_RightEncoderGet())/2; // avg of two encoders
    objAngle = (encoderVal*90)/TICKS_FOR_90DEG;

    // lane variables relative to robot current position
    Lane currentLane;
    Lane farLane;
    if (advanceLane == RIGHT) { // still current lane since unchanged yet
        currentLane = RIGHT;
        farLane = LEFT;
    } else {
        currentLane = LEFT;
        farLane = RIGHT;
    }

    // angle threshold depending on which obstacle calculating for
    uint8_t hideCenter = ANGLE_FOR_HIDE_CENTER;
    uint8_t hideFar = ANGLE_FOR_HIDE_FAR;
    if (obstaclesPassed == 0) {
        hideCenter = OBJ1_ANGLE_FOR_HIDE_CENTER;
        hideFar = OBJ1_ANGLE_FOR_HIDE_FAR;
    }

    // calculate hide lane
    if (objAngle <= hideCenter) {
        hideLane = currentLane;
        ticksToHideLane = 0;
    } else if (objAngle <= hideFar) {
        hideLane = CENTER;
        ticksToHideLane = TICKS_FOR_CENTER_LANE;
    } else {
        hideLane = farLane;
        ticksToHideLane = TICKS_FOR_ADVANCE_FAR;
    }

    // calculate advance lane
    if (objAngle <= ANGLE_FOR_ADVANCE_CUR) {
        advanceLane = farLane;
    } else {
        advanceLane = currentLane;
    }
    // calculate ticks to from hide lane to advance lane
    if (hideLane == CENTER) {
        ticksToAdvanceLane = TICKS_FOR_CENTER_TO_EDGE;
        inactiveTapeMS_AL = CENTER_TO_EDGE_INACTIVE_TAPE_MS;
    } else {
        ticksToAdvanceLane = TICKS_FOR_CROSSING_FIELD;
        inactiveTapeMS_AL = CROSSING_FIELD_INACTIVE_TAPE_MS;
    }
    // calculate relative direction for the robot to drive to advance lane
    if (currentLane == advanceLane) {
        advLaneRelativeDir = -1;
    } else {
        advLaneRelativeDir = 1;
    }

    DEBUG_PRINT("[CalculateLanes] obstaclesPassed=%u  lidarDist=%u cm  encoderAvg=%u  objAngle=%u deg\r\n",
                (unsigned)obstaclesPassed, (unsigned)lidarDist, encoderVal, (unsigned)objAngle);
    DEBUG_PRINT("  hideCenter=%u  hideFar=%u\r\n", (unsigned)hideCenter, (unsigned)hideFar);
    DEBUG_PRINT("  hideLane=%s  ticksToHideLane=%u\r\n",
                LaneToStr(hideLane), (unsigned)ticksToHideLane);
    DEBUG_PRINT("  advanceLane=%s  ticksToAdvanceLane=%u  advLaneRelativeDir=%d  waitingForIR=%d\r\n",
                LaneToStr(advanceLane), (unsigned)ticksToAdvanceLane,
                (int)advLaneRelativeDir, (int)waitingForIRSensor);

    return;
}


/*******************************************************************************
 * PUBLIC FUNCTIONS                                                            *
 ******************************************************************************/

/*******************************************************************************
 ***************************** INIT SUB HSM ************************************                                                            *
 ******************************************************************************/
uint8_t InitAdvanceSubHSM(void)
{
    ES_Event returnEvent;

    CurrentState         = InitPSubState;
    revertState          = InitPSubState;
    advanceLane          = RIGHT;
    hideLane             = RIGHT;
    obstaclesPassed      = 0;
    objAngle             = 0;
    ticksToHideLane      = 0;
    ticksToAdvanceLane   = 0;
    waitingForIRSensor   = FALSE;
    faceObjectDir        = 0;
    faceAdvanceLaneDir   = 0;
    advLaneRelativeDir   = 0;
    emergeTurnDir        = 0;
    encEventCount        = 0;
    brakeTimeoutCount    = 0;
    inactiveTapeMS_HL    = CROSSING_FIELD_INACTIVE_TAPE_MS; // will always be crossing field
    inactiveTapeMS_AL    = 0;
    Entry_Flag           = FALSE;

    returnEvent = RunAdvanceSubHSM(INIT_EVENT);
    if (returnEvent.EventType == ES_NO_EVENT) {
        return TRUE;
    }
    return FALSE;
}

/*******************************************************************************
 ****************************** RUN SUB HSM ************************************                                                            *
 ******************************************************************************/
ES_Event RunAdvanceSubHSM(ES_Event ThisEvent)
{
    uint8_t makeTransition = FALSE; // use to flag transition
    AdvanceSubHSMState_t nextState; // <- change type to correct enum

    ES_Tattle(); // trace call stack

    switch (CurrentState) {
    case InitPSubState: // If current state is initial Psedudo State
        if (ThisEvent.EventType == ES_INIT)// only respond to ES_Init
        {
            // this is where you would put any actions associated with the
            // transition from the initial pseudo-state into the actual
            // initial state

            // update to put robot in correct lane depending on side traveled during prev subHSM
            if (Sensors_ReadTape(2) == TAPE_ON_TAPE) {
                advanceLane = LEFT; // current lane is left
            } else {
                advanceLane = RIGHT; // current lane is right
            }
            obstaclesPassed = 0;

            // now put the machine into the actual initial state
            STATE_TRANSITION(SCAN_OBJ1);
        }
        break;

/********************    STATE: SCAN_OBJ1    ***********************/
        
    case SCAN_OBJ1:

        // entry: pan slowly while scanning for first obstacle
        if (Entry_Flag) {
            Entry_Flag = FALSE;
            UpdateMinLidarThreshold(MIN_LIDAR_DIST);
            UpdateMaxLidarThreshold(OBJ1_MAX_LIDAR_DIST);
            Scan(); // assuming the robot is facing forwards already
            // define direction to face the object just for object 1
            if (advanceLane == RIGHT) {
                faceObjectDir = 1;
            } else {
                faceObjectDir = -1;
            }
            DEBUG_PRINT("\n\n[AdvSub:SCAN_OBJ1] entry  advanceLane=%s  faceObjectDir=%d\r\n",
                        LaneToStr(advanceLane), (int)faceObjectDir);
        }
        
        switch (ThisEvent.EventType) {
            
            // calculate necessary lanes and parameters after detecting object
            case LIDAR_THRESHOLD:
                DEBUG_PRINT("[AdvSub:SCAN_OBJ1] LIDAR_THRESHOLD  dist=%u cm\r\n",
                            (unsigned)ThisEvent.EventParam);
                CalculateLanes(ThisEvent.EventParam);
                // define direction to face advance lane after travelling to obj 1
                // only for obj 1
                if (advanceLane == RIGHT) {
                    faceAdvanceLaneDir = 1;
                } else {
                    faceAdvanceLaneDir = -1;
                }
                DEBUG_PRINT("  faceAdvanceLaneDir=%d\r\n", (int)faceAdvanceLaneDir);
                break;

            // scan turn finished
            case ENCODER_EVENT:
                DEBUG_PRINT("\n\n[AdvSub:SCAN_OBJ1] ENCODER_EVENT -> BRAKE (revert=GO_OBJ1_HIDE_LANE)  ticksToHideLane=%u\r\n",
                            (unsigned)ticksToHideLane);
                
                STATE_TRANSITION(BRAKE); // go to next state
                revertState = GO_OBJ1_HIDE_LANE;
                // exit: start brake timer to allow robot to fully stop before next movement
                Drivetrain_Brake();
                ES_Timer_InitTimer(BRAKE_TIMER, BRAKE_MS);
                break;

            case ES_NO_EVENT:
            default: // all unhandled events pass the event back up to the next level
                break;
            }
        break;

/********************    STATE: GO_OBJ1_HIDE_LANE    ***********************/

    case GO_OBJ1_HIDE_LANE:

        // entry: start advancing forward to hide lane
        if (Entry_Flag) {
            Entry_Flag = FALSE;
            DEBUG_PRINT("\n\n[AdvSub:GO_OBJ1_HIDE_LANE] entry  ticksToHideLane=%u\r\n",
                        (unsigned)ticksToHideLane);
            // if traveling to an edge, start inactive tape timer
            if (ticksToHideLane == TICKS_FOR_ADVANCE_FAR) {
                ES_Timer_InitTimer(INACTIVE_TAPE_TIMER, inactiveTapeMS_HL);
            }
            Drivetrain_Advance(ticksToHideLane);
            encEventCount = 0;
        }

        switch (ThisEvent.EventType) {

            case ES_TIMEOUT:
                // finished braking after horizontally traveling to hide lane
                if (ThisEvent.EventParam == BRAKE_TIMER) {
                    DEBUG_PRINT("[AdvSub:GO_OBJ1_HIDE_LANE] BRAKE_TIMER -> rotating to face object  faceObjectDir=%d\r\n",
                                (int)faceObjectDir);
                    // rotate 90 to face object
                    Drivetrain_Rotate(90*faceObjectDir);

                // start registering tape sensor events
                } else if (ThisEvent.EventParam == INACTIVE_TAPE_TIMER) {
                    DEBUG_PRINT("[AdvSub:GO_OBJ1_HIDE_LANE] INACTIVE_TAPE_TIMER  tape sensor active\r\n");
                    waitingForIRSensor = TRUE;
                }
                break;
            
            // traveled to far hide lane, stop on tape sensor
            case TAPE_ON:
                if (waitingForIRSensor == FALSE) break;
                // only run when it's FL or FR tape sensor
                if (ThisEvent.EventParam != 1 && ThisEvent.EventParam != 2) break;
                DEBUG_PRINT("[AdvSub:GO_OBJ1_HIDE_LANE] TAPE_ON sensor=%u  braking\r\n",
                            (unsigned)ThisEvent.EventParam);
                StopEncoders();
                waitingForIRSensor = FALSE;
                Drivetrain_Brake();
                ES_Timer_InitTimer(BRAKE_TIMER, BRAKE_MS);
                break;

            case ENCODER_EVENT:
                // traveled horizontally to a center hide lane
                if (encEventCount == 0) {
                    DEBUG_PRINT("[AdvSub:GO_OBJ1_HIDE_LANE] ENCODER_EVENT (center lane reached)  braking, then rotating\r\n");
                    // brake
                    Drivetrain_Brake();
                    ES_Timer_InitTimer(BRAKE_TIMER, BRAKE_MS);
                    encEventCount++;

                // finished turning to face object
                } else {
                    encEventCount = 0;
                    DEBUG_PRINT("\n\n[AdvSub:GO_OBJ1_HIDE_LANE] ENCODER_EVENT (facing object) -> BRAKE (revert=GO_OBJ1)\r\n");
                    // brake and transition to next state
                    Drivetrain_Brake();
                    STATE_TRANSITION(BRAKE);
                    revertState = GO_OBJ1;
                    ES_Timer_InitTimer(BRAKE_TIMER, BRAKE_MS);
                }
                break;

            case ES_NO_EVENT:
            default:
                break;
            }
        break;

   /********************    STATE: GO_OBJ1    ***********************/
        
    case GO_OBJ1:

        // entry: drive forwards towards obstacle
        if (Entry_Flag) {
            Entry_Flag = FALSE;
            DEBUG_PRINT("\n\n[AdvSub:GO_OBJ1] entry  advancing toward obstacle\r\n");
            Drivetrain_Advance(TICKS_FOR_ADVANCE_FAR);
        }
        
        switch (ThisEvent.EventType) {
            
            // obstacle 1 detected ahead
            case PROX_TRIGGERED:
                DEBUG_PRINT("[AdvSub:GO_OBJ1] PROX_TRIGGERED sensor=%u  braking\r\n",
                            (unsigned)ThisEvent.EventParam);
                // deactivate encoders and brake
                StopEncoders();
                Drivetrain_Brake();
                ES_Timer_InitTimer(BRAKE_TIMER, BRAKE_MS);
                break;
                
            // finished braking in front of obstacle 1
            case ES_TIMEOUT:
                DEBUG_PRINT("[AdvSub:GO_OBJ1] BRAKE_TIMER -> rotating to face advance lane  faceAdvanceLaneDir=%d\r\n",
                            (int)faceAdvanceLaneDir);
                // rotate to face advance lane
                // ensures robot will always be facing direction of advance lane after first obstacle
                Drivetrain_Rotate(90*faceAdvanceLaneDir);
                advLaneRelativeDir = 1;
                if (advanceLane == RIGHT) {
                    emergeTurnDir = -1;
                } else {
                    emergeTurnDir = 1;
                }
                break;

            // finished rotating to face advance lane
            case ENCODER_EVENT:
                DEBUG_PRINT("\n\n[AdvSub:GO_OBJ1] ENCODER_EVENT (facing advance lane) -> BRAKE (revert=EMERGE)\r\n");
                // brake and transition to EMERGE
                Drivetrain_Brake();
                STATE_TRANSITION(BRAKE);
                revertState = EMERGE;
                ES_Timer_InitTimer(BRAKE_TIMER, BRAKE_MS);
                break;

            case ES_NO_EVENT:
            default: // all unhandled events pass the event back up to the next level
                break;
            }
        break;
        
/********************    STATE: EMERGE    ***********************/

    case EMERGE:

        // entry: advance emerge direction and start tape_ignore timer
        if (Entry_Flag) {
            Entry_Flag = FALSE;
            DEBUG_PRINT("\n\n[AdvSub:EMERGE] entry  advLaneRelativeDir=%d  ticksToAdvanceLane=%u\r\n",
                        (int)advLaneRelativeDir, (unsigned)ticksToAdvanceLane);
            Drivetrain_Advance(advLaneRelativeDir*ticksToAdvanceLane);
            ES_Timer_InitTimer(INACTIVE_TAPE_TIMER, inactiveTapeMS_AL);
        }
        
        switch (ThisEvent.EventType) {

            case ES_TIMEOUT:
                // reactivate tape sensor events
                if (ThisEvent.EventParam == INACTIVE_TAPE_TIMER) {
                    DEBUG_PRINT("[AdvSub:EMERGE] INACTIVE_TAPE_TIMER  tape sensor active\r\n");
                    waitingForIRSensor = TRUE;
                }

                // braking finished
                if (ThisEvent.EventParam == BRAKE_TIMER) {
                    DEBUG_PRINT("[AdvSub:EMERGE] BRAKE_TIMER -> rotating to face forward  emergeTurnDir=%d\r\n",
                                (int)emergeTurnDir);
                    // rotate robot to face forwards
                    Drivetrain_Rotate(90*emergeTurnDir);
                }
                break;
            
            // reached left/right boundary tape
            case TAPE_ON:
                DEBUG_PRINT("[AdvSub:EMERGE] TAPE_ON sensor=%u  braking\r\n",
                            (unsigned)ThisEvent.EventParam);
                StopEncoders(); // deactivate encoders
                waitingForIRSensor = FALSE;
                // brake
                Drivetrain_Brake();
                ES_Timer_InitTimer(BRAKE_TIMER, BRAKE_MS);
                break;
                
            // robot finished turning to face forward
            case ENCODER_EVENT:
                DEBUG_PRINT("\n\n[AdvSub:EMERGE] ENCODER_EVENT (facing forward) -> BRAKE (revert=ADVANCE)\r\n");
                // brake & transition to next state
                Drivetrain_Brake();
                STATE_TRANSITION(BRAKE);
                revertState = ADVANCE;
                ES_Timer_InitTimer(BRAKE_TIMER, BRAKE_MS);
                break;

            case ES_NO_EVENT:
            default: // all unhandled events pass the event back up to the next level
                break;
            }
        break;
        
/********************    STATE: ADVANCE    ***********************/

    case ADVANCE:

        // entry: drive forwards
        if (Entry_Flag) {
            Entry_Flag = FALSE;
            DEBUG_PRINT("\n\n[AdvSub:ADVANCE] entry  advancing %u ticks to next row\r\n",
                        (unsigned)TICKS_FOR_NEXT_ROW);
            Drivetrain_Advance(TICKS_FOR_NEXT_ROW);
        }
        
        switch (ThisEvent.EventType) {

            // reached next row
            case ENCODER_EVENT:
                obstaclesPassed++;
                DEBUG_PRINT("\n\n[AdvSub:ADVANCE] ENCODER_EVENT (row reached)  obstaclesPassed=%u -> BRAKE (revert=SCAN)\r\n",
                            (unsigned)obstaclesPassed);
                // brake and transition to SCAN
                Drivetrain_Brake();
                STATE_TRANSITION(BRAKE);
                revertState = SCAN;
                ES_Timer_InitTimer(BRAKE_TIMER, BRAKE_MS);
                
                // exit the state machine after 3 obstacles passed
                if (obstaclesPassed >= 3) {
                    DEBUG_PRINT("[AdvSub:ADVANCE] All 3 obstacles passed  posting ADVANCE_FINISHED\r\n");
                    ES_Event doneEvent = {ADVANCE_FINISHED, 0};
                    ES_PostAll(doneEvent); // advance subHSM completed after 3 obstacles
                }
                break;

            // prox triggered before encoders finished 
//            case PROX_TRIGGERED:
//                obstaclesPassed++;
//                DEBUG_PRINT("[AdvSub:ADVANCE] PROX_TRIGGERED sensor=%u  early stop  obstaclesPassed=%u -> SCAN\r\n",
//                            (unsigned)ThisEvent.EventParam, (unsigned)obstaclesPassed);
//                // brake and transition to SCAN
//                Drivetrain_Brake();
//                STATE_TRANSITION(BRAKE);
//                revertState = SCAN;
//                ES_Timer_InitTimer(BRAKE_TIMER, BRAKE_MS);
//                break;

            case ES_NO_EVENT:
            default: // all unhandled events pass the event back up to the next level
                break;
            }
        break;

/********************    STATE: SCAN    ***********************/
        
    case SCAN:

        // entry: scan
        if (Entry_Flag) {
            Entry_Flag = FALSE;
            DEBUG_PRINT("\n\n[AdvSub:SCAN] entry  obstaclesPassed=%u\r\n",
                        (unsigned)obstaclesPassed);
            UpdateMinLidarThreshold(MIN_LIDAR_DIST);
            UpdateMaxLidarThreshold(OBJ1_MAX_LIDAR_DIST);
            Scan();
        }
        
        switch (ThisEvent.EventType) {

            // calculate necessary lanes and parameters after detecting object
            case LIDAR_THRESHOLD:
                DEBUG_PRINT("[AdvSub:SCAN] LIDAR_THRESHOLD  dist=%u cm\r\n",
                            (unsigned)ThisEvent.EventParam);
                CalculateLanes(ThisEvent.EventParam);
                break;

            // scan turn finished
            case ENCODER_EVENT:
                DEBUG_PRINT("\n\n[AdvSub:SCAN] ENCODER_EVENT -> BRAKE (revert=HIDE)  ticksToHideLane=%u\r\n",
                            (unsigned)ticksToHideLane);
                // brake transition to HIDE
                Drivetrain_Brake();
                STATE_TRANSITION(BRAKE);
                revertState = HIDE;
                ES_Timer_InitTimer(BRAKE_TIMER, BRAKE_MS);
                break;

            case ES_NO_EVENT:
            default: // all unhandled events pass the event back up to the next level
                break;
            }
        break;

/********************    STATE: HIDE    ***********************/
        
    case HIDE:

        // entry: drive forwards to hide lane
        if (Entry_Flag) {
            Entry_Flag = FALSE;
            DEBUG_PRINT("\n\n[AdvSub:HIDE] entry  hideLane=%s  ticksToHideLane=%u\r\n",
                        LaneToStr(hideLane), (unsigned)ticksToHideLane);
            // if traveling to an edge, start inactive tape timer
            if (ticksToHideLane == TICKS_FOR_ADVANCE_FAR) {
                ES_Timer_InitTimer(INACTIVE_TAPE_TIMER, inactiveTapeMS_HL);
            }
            Drivetrain_Advance(ticksToHideLane);
        }
        
        switch (ThisEvent.EventType) {
            
            case ES_TIMEOUT:
                // reactivate tape events
                if (ThisEvent.EventParam == INACTIVE_TAPE_TIMER) {
                    DEBUG_PRINT("[AdvSub:HIDE] INACTIVE_TAPE_TIMER  tape sensor active\r\n");
                    waitingForIRSensor = TRUE;

                // braking finished
                } else if (ThisEvent.EventParam == BRAKE_TIMER) {
                    DEBUG_PRINT("[AdvSub:HIDE] BRAKE_TIMER  starting hide timer %u ms\r\n", (unsigned)HIDE_MS);
                    // start hide timer
                    ES_Timer_InitTimer(HIDE_TIMER, HIDE_MS);

                // hide timer finished
                } else if (ThisEvent.EventParam == HIDE_TIMER) {
                    DEBUG_PRINT("\n\n[AdvSub:HIDE] HIDE_TIMER -> EMERGE\r\n");
                    // transition to emerge
                    STATE_TRANSITION(EMERGE);
                }
                break;

            // reached middle lane
            // robot is now hiding behind the obstacle
            case ENCODER_EVENT:
                DEBUG_PRINT("[AdvSub:HIDE] ENCODER_EVENT (center lane reached)  braking\r\n");
                // brake
                Drivetrain_Brake();
                ES_Timer_InitTimer(BRAKE_TIMER, BRAKE_MS);
                break;

            // reached boundary line and desired outer lane
            // robot is now hiding behind the obstacle
            case TAPE_ON:
                if (waitingForIRSensor == FALSE) break;
                // only run when it's FL or FR tape sensor
                if (ThisEvent.EventParam != 1 && ThisEvent.EventParam != 2) break;
                DEBUG_PRINT("[AdvSub:HIDE] TAPE_ON sensor=%u  braking\r\n",
                            (unsigned)ThisEvent.EventParam);
                StopEncoders();
                waitingForIRSensor = FALSE;
                // brake
                Drivetrain_Brake();
                ES_Timer_InitTimer(BRAKE_TIMER, BRAKE_MS);
                break;

            

            case ES_NO_EVENT:
            default: // all unhandled events pass the event back up to the next level
                break;
            }
        break;

/********************    STATE: BRAKE    ***********************/
        
    case BRAKE:
            
        switch (ThisEvent.EventType) {

            case ES_TIMEOUT:
                //if (ThisEvent.EventParam != BRAKE_TIMER) break;
                DEBUG_PRINT("\n\n[AdvSub:BRAKE] ES_TIMEOUT -> %s\r\n", StateNames[revertState]);
                STATE_TRANSITION(revertState);
                break;

            case ES_NO_EVENT:
            default: // all unhandled events pass the event back up to the next level
                break;
            }
        break;

    default: // all unhandled states fall into here
        break;
    } // end switch on Current State

    if (makeTransition == TRUE) { // making a state transition, send EXIT and ENTRY
        // recursively call the current state with an exit event
        RunAdvanceSubHSM(EXIT_EVENT); // <- rename to your own Run function
        CurrentState = nextState;
        RunAdvanceSubHSM(ENTRY_EVENT); // <- rename to your own Run function
    }

    ES_Tail(); // trace call stack end
    return ThisEvent;
}
