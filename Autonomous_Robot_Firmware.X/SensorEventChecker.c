/*
 * File:   SensorEventChecker.c
 *
 * Polls tape and proximity sensors each ES framework tick and posts events
 * whenever a sensor transitions state. Each event carries the sensor ID
 * as EventParam so the HSM knows which sensor changed.
 *
 * Post target: ES_PostAll — update to your HSM's post function once it exists.
 */

#include "SensorEventChecker.h"
#include "ES_Configure.h"
#include "ES_Events.h"
#include "ES_Framework.h"
#include "sensors.h"
#include "lidar.h"
#include "serial.h"
#include <stdio.h>
#include "drivetrain.h"
#include <stdlib.h>

//#define EVENT_CHECKER_TEST

/*******************************************************************************
 * PRIVATE MODULE VARIABLES                                                    *
 ******************************************************************************/

/* Previous state for all tape sensors, one entry per TapeSensor_t */
static int8_t lastTapeState[NUM_TAPE_SENSORS] = {
    TAPE_OFF_TAPE,  /* TAPE_FRONT_CENTER */
    TAPE_OFF_TAPE,  /* TAPE_FRONT_RIGHT  */
    TAPE_OFF_TAPE,  /* TAPE_FRONT_LEFT   */
    TAPE_OFF_TAPE,  /* TAPE_BACK_RIGHT   */
    TAPE_OFF_TAPE,  /* TAPE_BACK_LEFT    */
};

/* Previous state for all proximity sensors, one entry per ProxSensor_t */
static int8_t lastProxState[NUM_PROX_SENSORS] = {
    PROX_NOT_TRIPPED,  /* PROX_FRONT_CENTER */
    PROX_NOT_TRIPPED,  /* PROX_FRONT_RIGHT  */
    PROX_NOT_TRIPPED,  /* PROX_FRONT_LEFT   */
    PROX_NOT_TRIPPED,  /* PROX_BACK_RIGHT   */
    PROX_NOT_TRIPPED,  /* PROX_BACK_LEFT    */
};

// lidar
#define NOT_TRIGGERED 0
#define TRIGGERED 1
uint8_t maxLidarThreshold = 0; // max event trigger distance
uint8_t minLidarThreshold = 0; // max event trigger distance
static int8_t lastLidarState = NOT_TRIGGERED;

// IR beacon
static int8_t lastBeaconState = BEACON_NOT_DETECTED;
static uint8_t beaconDebounce = 0;
#define BEACON_DEBOUNCE_TICKS 3

#define AT_THRESHOLD 1
#define NOT_AT_THRESHOLD 0
#define ACTIVE 1
#define NOT_ACTIVE 0
#define BASE_SPEED        50   // normal running speed
#define MIN_SPEED         50   // floor: leading motor will not be throttled below this
#define MAX_SPEED         80   // ceiling: lagging motor will not be boosted above this
#define SYNC_GAIN_DIVISOR  1   // proportional gain = encoderThreshold / this; lower = stronger correction

uint16_t encoderThreshold = 0;
char encoderActive        = NOT_ACTIVE;
signed char leftMtrDir;
signed char rightMtrDir;

/*******************************************************************************
 * PUBLIC FUNCTIONS                                                            *
 ******************************************************************************/

/**
 * @Function CheckTapeSensors(void)
 */
uint8_t CheckTapeSensors(void) {
    uint8_t returnVal = FALSE;
    int8_t curState;
    ES_Event thisEvent;
    TapeSensor_t i;

    for (i = 0; i < NUM_TAPE_SENSORS; i++) {
        curState = Sensors_ReadTape(i);
        if (curState != lastTapeState[i]) {
            thisEvent.EventType = (curState == TAPE_ON_TAPE) ? TAPE_ON : TAPE_OFF;
            thisEvent.EventParam = (uint16_t) i;
            lastTapeState[i] = curState;
            returnVal = TRUE;
            ES_PostAll(thisEvent);
        }
    }
    return returnVal;
}

/**
 * @Function CheckProxSensors(void)
 */
uint8_t CheckProxSensors(void) {
    uint8_t returnVal = FALSE;
    int8_t curState;
    ES_Event thisEvent;
    ProxSensor_t i;

    for (i = 0; i < NUM_PROX_SENSORS; i++) {
        curState = Sensors_ReadProx(i);
        if (curState != lastProxState[i]) {
            thisEvent.EventType = (curState == PROX_TRIPPED) ? PROX_TRIGGERED : PROX_CLEARED;
            thisEvent.EventParam = (uint16_t) i;
            lastProxState[i] = curState;
            returnVal = TRUE;
            ES_PostAll(thisEvent);
        }
    }
    return returnVal;
}



void UpdateMaxLidarThreshold(uint8_t dist) {
    maxLidarThreshold = dist; // in cm
    lastLidarState = NOT_TRIGGERED;
    return;
}

void UpdateMinLidarThreshold(uint8_t dist) { 
    minLidarThreshold = dist; // in cm
    lastLidarState = NOT_TRIGGERED;
    return;
}

uint8_t CheckLidar(void) {
    uint8_t returnVal = FALSE;
    ES_Event thisEvent;
    
    LIDAR_Update();
    uint16_t curDistance = LIDAR_GetDistance();
    uint16_t strength = LIDAR_GetStrength();
    
    if (lastLidarState == NOT_TRIGGERED && strength > LIDAR_MIN_STRENGTH &&
                curDistance > minLidarThreshold && curDistance < maxLidarThreshold) {
        thisEvent.EventType = LIDAR_THRESHOLD;
        thisEvent.EventParam = curDistance;
        lastLidarState = TRIGGERED;
        returnVal = TRUE;
        ES_PostAll(thisEvent);
#ifdef EVENT_CHECKER_TEST
        printf("LIDAR_EVENT: %u \n", thisEvent.EventParam);
#endif
    }
    
    return returnVal;
}


uint8_t CheckBeaconDetector(void) {
    uint8_t returnVal = FALSE;
    ES_Event thisEvent;

    int8_t curState = Sensors_ReadBeaconDetector();

    /* Weak-signal distance gate: if the signal is above the detect threshold
     * but not railing, it may be 1.5/2.5V noise. Only accept it if the lidar
     * confirms we are far enough away for a real beacon to read that weakly. */
    
//    if (curState == BEACON_DETECTED &&  lastBeaconState == BEACON_NOT_DETECTED) {
//        uint16_t AD_Reading = Sensors_ReadBeaconADValue();
//        if (AD_Reading < BEACON_RAIL_THRESHOLD)
//        uint16_t dist = LIDAR_GetDistance();
//        if (dist < BEACON_WEAK_MIN_DIST_CM) {
//            curState = BEACON_NOT_DETECTED;
//        } else {
//            curState = lastBeaconState == BEACON_NOT_DETECTED ? BEACON_DETECTED : lastBeaconState;
//        }
//        lastBeaconState = curState;
//    } else {
//        curState = Sensors_ReadBeaconDetector(lastBeaconState);
//    }

    if (curState != lastBeaconState) {
        if (beaconDebounce < BEACON_DEBOUNCE_TICKS) {
            beaconDebounce++;
        } else {
            /* debounce satisfied fire on both rising and falling edge */
            lastBeaconState      = curState;
            beaconDebounce       = 0;
            thisEvent.EventType  = BEACON_EVENT;
            thisEvent.EventParam = (uint16_t) curState;
            returnVal = TRUE;
            ES_PostAll(thisEvent);
        }
    } else {
        beaconDebounce = 0;
    }
    
    return returnVal;
}

uint8_t CheckKeyboard(void) {
    char c = GetChar();
    if (c == 0) return FALSE;
    ES_Event e;
    e.EventType  = ES_KEYINPUT;
    e.EventParam = (uint16_t)(uint8_t)c;
    ES_PostAll(e);
    return TRUE;
}


void InitEncoders(uint16_t ticks, char leftDir, char rightDir) {
    if (ticks == 0) return; // zero ticks is a no-op: leave encoders and motors inactive
    Sensors_EncoderReset();
    encoderThreshold = ticks;
    rightMtrDir  = rightDir;
    leftMtrDir   = leftDir;
    encoderActive = ACTIVE;
}

void StopEncoders(void) {
    Sensors_EncoderReset();
    encoderActive = NOT_ACTIVE;
}

uint16_t GetEncoderRemaining(void) {
    int32_t leftTicks  = abs(Sensors_LeftEncoderGet());
    int32_t rightTicks = abs(Sensors_RightEncoderGet());
    int32_t used       = (leftTicks > rightTicks) ? leftTicks : rightTicks;
    int32_t remaining  = (int32_t)encoderThreshold - used;
    return (remaining > 0) ? (uint16_t)remaining : 0;
}

uint8_t CheckEncoders(void) {
    uint8_t returnVal = FALSE;
    ES_Event thisEvent;

    Sensors_EncoderUpdate();

    if (encoderActive == NOT_ACTIVE) return returnVal;
    int32_t leftTicks  = abs(Sensors_LeftEncoderGet());
    int32_t rightTicks = abs(Sensors_RightEncoderGet());

    /* --- Stop condition -------------------------------------------------- */
    if (leftTicks >= encoderThreshold || rightTicks >= encoderThreshold) {
        encoderActive = NOT_ACTIVE;
        Drivetrain_LeftMtrSpeed(0);
        Drivetrain_RightMtrSpeed(0);
        Drivetrain_Brake();
        thisEvent.EventType = ENCODER_EVENT;
        returnVal = TRUE;
        ES_PostAll(thisEvent);
        return returnVal;
    }

    /*
     * Leading motor is throttled toward MIN_SPEED,                          *
     * lagging motor is boosted toward MAX_SPEED.                            */
    int32_t tickDiff = (int32_t)leftTicks - (int32_t)rightTicks; // + = left ahead

    signed char leftMag  = BASE_SPEED;
    signed char rightMag = BASE_SPEED;

    int32_t gainDenom = (int32_t)encoderThreshold / SYNC_GAIN_DIVISOR;
    if (gainDenom < 1) gainDenom = 1;

    if (tickDiff > 0) {
        
        int32_t correction   = (tickDiff * (MAX_SPEED - BASE_SPEED)) / gainDenom;
        if (correction > (MAX_SPEED - BASE_SPEED)) correction = (MAX_SPEED - BASE_SPEED);
        int32_t leadThrottle = correction * (BASE_SPEED - MIN_SPEED) / (MAX_SPEED - BASE_SPEED);
        leftMag  = (signed char)(BASE_SPEED - leadThrottle);
        rightMag = (signed char)(BASE_SPEED + correction);
        if (leftMag  < MIN_SPEED) leftMag  = MIN_SPEED;
        if (rightMag > MAX_SPEED) rightMag = MAX_SPEED;
    } else if (tickDiff < 0) {
        
        int32_t correction   = ((-tickDiff) * (MAX_SPEED - BASE_SPEED)) / gainDenom;
        if (correction > (MAX_SPEED - BASE_SPEED)) correction = (MAX_SPEED - BASE_SPEED);
        int32_t leadThrottle = correction * (BASE_SPEED - MIN_SPEED) / (MAX_SPEED - BASE_SPEED);
        leftMag  = (signed char)(BASE_SPEED + correction);
        rightMag = (signed char)(BASE_SPEED - leadThrottle);
        if (leftMag  > MAX_SPEED) leftMag  = MAX_SPEED;
        if (rightMag < MIN_SPEED) rightMag = MIN_SPEED;
    }

    Drivetrain_LeftMtrSpeed(leftMtrDir  * leftMag);
    Drivetrain_RightMtrSpeed(rightMtrDir * rightMag);

    return returnVal;
}
/* *****************************************************************************
 End of File
 */
