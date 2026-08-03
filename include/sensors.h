/*
 * File:   sensors.h
 *
 * Interface for reading tape and proximity sensors on the TQC robot.
 *
 * Tape sensors (digital, active low):
 *   Front Center - X11
 *   Front Right  - X4
 *   Front Left   - X5
 *   Back Right   - Z3  (moved from Y6 to free I2C1 SCL)
 *   Back Left    - X8
 *
 * Proximity sensors (digital, active low):
 *   Front Center - X10
 *   Front Right  - X12
 *   Front Left   - Y3
 *   Back         - Y5
 */

#ifndef SENSORS_H
#define SENSORS_H

#include <BOARD.h>

/*******************************************************************************
 * PUBLIC #DEFINES                                                             *
 ******************************************************************************/

/* Tape sensor return values */
#define TAPE_ON_TAPE        1
#define TAPE_OFF_TAPE       0

/* Proximity sensor return values */
#define PROX_TRIPPED        1
#define PROX_NOT_TRIPPED    0

#define BEACON_DETECTED     1
#define BEACON_NOT_DETECTED 0

/* hysteresis thresholds for beacon detector ADC (0-1023). */
#define BEACON_DETECT_THRESHOLD 722
#define BEACON_CLEAR_THRESHOLD  710
#define BEACON_RAIL_THRESHOLD 825

/*******************************************************************************
 * PUBLIC TYPES                                                                *
 ******************************************************************************/

typedef enum {
    TAPE_FRONT_CENTER = 0,
    TAPE_FRONT_RIGHT,
    TAPE_FRONT_LEFT,
    TAPE_BACK_RIGHT,
    TAPE_BACK_LEFT,
    NUM_TAPE_SENSORS,
} TapeSensor_t;

typedef enum {
    PROX_FRONT_CENTER = 0,
    PROX_FRONT_RIGHT,
    PROX_FRONT_LEFT,
    PROX_BACK_RIGHT,
    PROX_BACK_LEFT,
    NUM_PROX_SENSORS,
} ProxSensor_t;

/*******************************************************************************
 * PUBLIC FUNCTION PROTOTYPES                                                  *
 ******************************************************************************/

char         Sensors_Init(void);
int8_t       Sensors_ReadTape(TapeSensor_t sensor);
int16_t      Sensors_ReadTapeRaw(TapeSensor_t sensor);
int8_t       Sensors_ReadProx(ProxSensor_t sensor);
int8_t       Sensors_ReadBeaconDetector(void);
uint16_t     Sensors_ReadBeaconADValue(void);
void         Sensors_EncoderReset(void);
void         Sensors_EncoderUpdate(void);
unsigned int Sensors_LeftEncoderGet(void);
unsigned int Sensors_RightEncoderGet(void);

#endif /* SENSORS_H */
