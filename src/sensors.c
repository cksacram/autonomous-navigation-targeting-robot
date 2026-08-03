/*
 * File:   sensors.c
 *
 * Implementation of tape and proximity sensor reads for the TQC robot.
 *
 * Tape sensors (digital, active low, X/Y port):
 *   TAPE_FRONT_CENTER - X11  (PORTX11_BIT)
 *   TAPE_FRONT_RIGHT  - X4   (PORTX04_BIT)
 *   TAPE_FRONT_LEFT   - X5   (PORTX05_BIT)
 *   TAPE_BACK_RIGHT   - Z3   (PORTZ03_BIT)  [moved from Y6 to free SCL1/RD10]
 *   TAPE_BACK_LEFT    - X8   (PORTX08_BIT)
 *
 * Proximity sensors (digital, active low, X/Y port):
 *   PROX_FRONT_CENTER - X10  (PORTX10_BIT)
 *   PROX_FRONT_RIGHT  - X12  (PORTX12_BIT)
 *   PROX_FRONT_LEFT   - Y3   (PORTY03_BIT)
 *   PROX_BACK_RIGHT   - Y5   (PORTY05_BIT)
 *   PROX_BACK_LEFT    - Y5   (PORTY05_BIT) -- pinout doc has one back sensor
 */

#include "sensors.h"
#include "IO_Ports.h"
#include <BOARD.h>
#include <xc.h>
#include <stdio.h>
#include "ad.h"
#include "lidar.h"
#include "serial.h"

/* In-place rotation calibration & correction constants.
 * Shared by the public Drivetrain_TurnDegrees and the IR_SENSOR_TEST bench.
 *
 * TODO: turn accuracy still needs further tuning on the actual robot.
 * Symptoms to watch for and what to change:
 *   - Consistent overshoot/undershoot on all turns -> tweak ROTATE_TICKS_NUM
 *     (current 286 = 90 deg, scale linearly).
 *   - Large 'corr' values in the test bench -> raise CORRECTION_SPEED so the
 *     correction itself doesn't coast far; or lower it if the correction
 *     oscillates.
 *   - Different behavior under load (carrying balls, batteries low) vs.
 *     test bench -> re-run `rot test` under realistic conditions.            */
#define ROTATE_TICKS_NUM          286U     /* calibrated: 286 ticks per 90 deg */
#define ROTATE_TICKS_DEN           90U
#define ROTATE_TIMEOUT       6000000UL     /* safety cap on rotation polling iters */
#define CORRECTION_TOLERANCE        5      /* skip correction below this error (~1.5 deg) */
#define CORRECTION_SPEED           35      /* slow speed for correction (less coast) */
#define CORRECTION_SETTLE_ITERS  5000UL    /* settle pause before measuring error */
#define CORRECTION_TIMEOUT     500000UL    /* safety cap on correction loop */
/*******************************************************************************
 * PUBLIC FUNCTIONS                                                            *
 ******************************************************************************/

/**
 * @Function Sensors_Init(void)
 */
char Sensors_Init(void) {
    // tape & proximity sensors
    IO_PortsSetPortInputs(PORTX, (PIN4 | PIN5 | PIN8 | PIN10 | PIN11 | PIN12));
    IO_PortsSetPortInputs(PORTY, (PIN3 | PIN5));
    IO_PortsSetPortInputs(PORTZ, PIN3);  /* TAPE_BACK_RIGHT moved to Z3 */
    
    // set up LIDAR
    LIDAR_Init();
    
    // beacon detector
    AD_AddPins(AD_PORTW5);
    
    // encoder input pins: Left A=V4, Left B=V3, Right A=V8, Right B=V7
    IO_PortsSetPortInputs(PORTV, (PIN3 | PIN4 | PIN7 | PIN8));
            
    return SUCCESS;
}

/**
 * @Function Sensors_ReadTape(TapeSensor_t sensor)
 */
int8_t Sensors_ReadTape(TapeSensor_t sensor) {
    switch (sensor) {
        case TAPE_FRONT_CENTER: return (PORTX11_BIT) ? TAPE_ON_TAPE : TAPE_OFF_TAPE;
        case TAPE_FRONT_RIGHT:  return (PORTX04_BIT) ? TAPE_ON_TAPE : TAPE_OFF_TAPE;
        case TAPE_FRONT_LEFT:   return (PORTX05_BIT) ? TAPE_ON_TAPE : TAPE_OFF_TAPE;
        case TAPE_BACK_RIGHT:   return (PORTZ03_BIT) ? TAPE_ON_TAPE : TAPE_OFF_TAPE;
        case TAPE_BACK_LEFT:    return (PORTX08_BIT) ? TAPE_ON_TAPE : TAPE_OFF_TAPE;
        default:                return ERROR;
    }
}

/**
 * @Function Sensors_ReadTapeRaw(TapeSensor_t sensor)
 */
int16_t Sensors_ReadTapeRaw(TapeSensor_t sensor) {
    return (int16_t) Sensors_ReadTape(sensor);
}

/**
 * @Function Sensors_ReadProx(ProxSensor_t sensor)
 */
int8_t Sensors_ReadProx(ProxSensor_t sensor) {
    switch (sensor) {
        case PROX_FRONT_CENTER: return (!PORTX10_BIT) ? PROX_TRIPPED : PROX_NOT_TRIPPED;
        case PROX_FRONT_RIGHT:  return (!PORTX12_BIT) ? PROX_TRIPPED : PROX_NOT_TRIPPED;
        case PROX_FRONT_LEFT:   return (!PORTY03_BIT) ? PROX_TRIPPED : PROX_NOT_TRIPPED;
        case PROX_BACK_RIGHT:   return (!PORTY05_BIT) ? PROX_TRIPPED : PROX_NOT_TRIPPED;
        case PROX_BACK_LEFT:    return (!PORTY05_BIT) ? PROX_TRIPPED : PROX_NOT_TRIPPED;
        default:                return ERROR;
    }
}


#define RESET_SAMPLES           200
static uint16_t  sampleCount    = 0;
static uint16_t heldReading    = 0;
static uint8_t  beaconLastState = BEACON_NOT_DETECTED;
static uint16_t lastHeldReading = 0; // for raw reading edge case

/**
 * @Function Sensors_ReadBeaconDetector(void)
 * @return BEACON_DETECTED or BEACON_NOT_DETECTED
 * Peak-detector: tracks the max ADC reading over a window of RESET_SAMPLES
 * calls, then evaluates the peak against thresholds at the end of each window.
 */
int8_t Sensors_ReadBeaconDetector(void) {
    uint16_t AD_Reading = AD_ReadADPin(AD_PORTW5);
    uint16_t currentState = beaconLastState;

    /* track peak over the window */
    if (AD_Reading > heldReading) heldReading = AD_Reading;

    sampleCount++;
    if (sampleCount >= RESET_SAMPLES) {
        //printf("%u\n", AD_Reading);
        /* end of window evaluate peak, then reset for next window */
        if (heldReading >= BEACON_DETECT_THRESHOLD && beaconLastState == BEACON_NOT_DETECTED) {
            currentState = BEACON_DETECTED;
            printf("\nBEACON_DETECTED: %u\n\n", heldReading);
        } else if (heldReading < BEACON_CLEAR_THRESHOLD && beaconLastState == BEACON_DETECTED) {
            currentState = BEACON_NOT_DETECTED;
            printf("\nBEACON_NOT_DETECTED: %u\n\n", heldReading);
        }
        lastHeldReading = heldReading;
        heldReading  = 0;
        sampleCount  = 0;
    }

    beaconLastState = currentState;
    return currentState;
}

uint16_t Sensors_ReadBeaconADValue(void) {
    if (heldReading == 0) return lastHeldReading;
    return heldReading;
}

//#define BEACON_DETECT_THRESHOLD 625
//#define BEACON_CLEAR_THRESHOLD  575
////#define WINDOW_SIZE 100UL
//////static uint16_t AD_Readings[WINDOW_SIZE];
//////static uint8_t i;
//static uint8_t beaconLastState = BEACON_NOT_DETECTED;
//
//// * @Function Sensors_ReadBeaconDetector(void)
//// * @return BEACON_DETECTED or BEACON_NOT_DETECTED
//// */
//int8_t Sensors_ReadBeaconDetector(void) {
//    
//    uint16_t AD_Reading = AD_ReadADPin(AD_PORTW5);
//    printf("%u\n", AD_Reading);
//    
//    if (AD_Reading >= BEACON_DETECT_THRESHOLD && beaconLastState == BEACON_NOT_DETECTED) {
//        beaconLastState = BEACON_DETECTED;
//        printf("\nBEACON_DETECTED: %u\n\n", AD_Reading);
//    }
//
//    if (AD_Reading < BEACON_CLEAR_THRESHOLD && beaconLastState == BEACON_DETECTED) {
//        beaconLastState = BEACON_NOT_DETECTED;
//        printf("\nBEACON_NOT_DETECTED %u\n\n", AD_Reading);
//    }
    
//    i++;
//    AD_Readings[i] = AD_ReadADPin(AD_PORTW3);
//    uint16_t average;
//    for (uint8_t j = 0; j < WINDOW_SIZE; j++) {
//        average += AD_Readings[j];
//    }
//    average = average/WINDOW_SIZE;
//    printf("\nAverage - %u\n", average);
//       
//    if (average >= BEACON_DETECT_THRESHOLD && beaconLastState == BEACON_NOT_DETECTED) {
//        beaconLastState = BEACON_DETECTED;
//        printf("\nBEACON_DETECTED: %u\n\n", average);
//    }
//
//    if (average < BEACON_CLEAR_THRESHOLD && beaconLastState == BEACON_DETECTED) {
//        beaconLastState = BEACON_NOT_DETECTED;
//        printf("\nBEACON_NOT_DETECTED %u\n\n", average);
//    }

//    return beaconLastState;
//}

/*******************************************************************************
 * NON-BLOCKING ENCODER API
 *
 * Counts rising edges on encoder A channels (Left = V4/RB3, Right = V8/RB9).
 * Direction-agnostic — counts up regardless of which way the motor is turning.
 *
 * Usage:
 *   Call Drivetrain_EncoderReset() when a maneuver begins.
 *   Call Drivetrain_EncoderUpdate() once per main-loop iteration.
 *   Read counts with Drivetrain_LeftEncoderGet() / Drivetrain_RightEncoderGet().
 ******************************************************************************/

static unsigned int  enc_left_count  = 0;
static unsigned int  enc_right_count = 0;
static unsigned char enc_left_prev   = 0;
static unsigned char enc_right_prev  = 0;

void Sensors_EncoderReset(void) {
    enc_left_count  = 0;
    enc_right_count = 0;
    enc_left_prev   = PORTV04_BIT;
    enc_right_prev  = PORTV08_BIT;
}

void Sensors_EncoderUpdate(void) {
    unsigned char la = PORTV04_BIT;
    unsigned char ra = PORTV08_BIT;
    if (la && !enc_left_prev)  enc_left_count++;
    if (ra && !enc_right_prev) enc_right_count++;
    enc_left_prev  = la;
    enc_right_prev = ra;
}

unsigned int Sensors_LeftEncoderGet(void)  { return enc_left_count; }
unsigned int Sensors_RightEncoderGet(void) { return enc_right_count; }
//
///**
// * @Function Drivetrain_TurnDegrees(int deg, signed char speed)
// * @brief    BLOCKING in-place rotation by `deg` degrees at `speed` magnitude (0-100).
// *           Positive deg = CW, negative = CCW. Uses per-wheel encoder exit so the
// *           fast wheel stops at target instead of overshooting while waiting for
// *           the slow wheel, then a slow corrective rotation cleans up residual
// *           over/undershoot from motor coast.
// * @return   SUCCESS, or ERROR if the safety timeout fires.
// *
// * TODO: turn accuracy still needs further tuning on the actual robot under
// * realistic mission load. See the comment block near ROTATE_TICKS_NUM at the
// * top of this file for which knobs to turn.
// */
//char Sensors_TurnDegrees(int deg, signed char speed) {
//    unsigned int target = (unsigned int)((unsigned long)(deg < 0 ? -deg : deg)
//                                          * ROTATE_TICKS_NUM / ROTATE_TICKS_DEN);
//    signed char rot_spd = (deg >= 0) ? speed : (signed char)-speed;
//    signed char sgn     = (deg >= 0) ? +1 : -1;
//
//    int lt_net = 0, rt_net = 0;
//    unsigned char left_done = 0, right_done = 0;
//    unsigned char pla = PORTV04_BIT, pra = PORTV08_BIT;
//    unsigned long iters = 0;
//
//    /* Main rotation with per-wheel exit */
//    Drivetrain_Rotate(rot_spd);
//    while (!(left_done && right_done) && iters < ROTATE_TIMEOUT) {
//        unsigned char la = PORTV04_BIT, ra = PORTV08_BIT;
//        if (la && !pla) lt_net++;
//        if (ra && !pra) rt_net++;
//        pla = la;
//        pra = ra;
//        iters++;
//
//        if (!left_done  && lt_net >= (int)target) {
//            Drivetrain_LeftMtrSpeed(0);
//            left_done = 1;
//        }
//        if (!right_done && rt_net >= (int)target) {
//            Drivetrain_RightMtrSpeed(0);
//            right_done = 1;
//        }
//    }
//    Drivetrain_LeftMtrSpeed(0);
//    Drivetrain_RightMtrSpeed(0);
//
//    if (iters >= ROTATE_TIMEOUT) return ERROR;
//
//    /* Post-rotation correction: settle, then fix any over/undershoot */
//    unsigned long s;
//    for (s = 0; s < CORRECTION_SETTLE_ITERS; s++) { /* let coast finish */ }
//
//    int avg   = (lt_net + rt_net) / 2;
//    int error = avg - (int)target;
//    if (error > CORRECTION_TOLERANCE || error < -CORRECTION_TOLERANCE) {
//        signed char corr_spd = (error > 0)
//            ? (signed char)(-sgn * CORRECTION_SPEED)
//            : (signed char)( sgn * CORRECTION_SPEED);
//        unsigned int needed = (error > 0) ? (unsigned int)error : (unsigned int)(-error);
//        unsigned int corr_lt = 0, corr_rt = 0;
//        unsigned long c_iters = 0;
//        pla = PORTV04_BIT;
//        pra = PORTV08_BIT;
//        Drivetrain_Rotate(corr_spd);
//        while (((corr_lt + corr_rt) >> 1) < needed && c_iters < CORRECTION_TIMEOUT) {
//            unsigned char la = PORTV04_BIT, ra = PORTV08_BIT;
//            if (la && !pla) corr_lt++;
//            if (ra && !pra) corr_rt++;
//            pla = la;
//            pra = ra;
//            c_iters++;
//        }
//        Drivetrain_LeftMtrSpeed(0);
//        Drivetrain_RightMtrSpeed(0);
//    }
//
//    return SUCCESS;
//}


/* *****************************************************************************
 End of File
 */
