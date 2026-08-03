/* ************************************************************************** */
/** Descriptive File Name

  @Company
    Company Name

  @File Name
    filename.h

  @Summary
    Brief description of the file.

  @Description
    Describe the purpose of this file.
 */
/* ************************************************************************** */

#ifndef DRIVETRAIN_H    /* Guard against multiple inclusion */
#define DRIVETRAIN_H


#include <BOARD.h>

/*******************************************************************************
 * PUBLIC FUNCTION PROTOTYPES                                                  *
 ******************************************************************************/
#define DRIVETRAIN_MAXSPEED 100

#define SENSOR_TRIPPED 1
#define SENSOR_NOT_TRIPPED 0

#define TICKS_FOR_90DEG 246
#define TICKS_FOR_180DEG 500
#define TICKS_FOR_NEXT_ROW 600          // advance from one obstacle row to the next
#define TICKS_FOR_CENTER_LANE 500       // from edge to center lane
#define TICKS_FOR_CENTER_TO_EDGE 300     // should stop before reaching the edge, tape sensor to finish the job
#define TICKS_FOR_CROSSING_FIELD 1200    // should stop before reaching the edge, tape sensor to finish the job
#define TICKS_FOR_ADVANCE_FAR 2000      // not meant to reach this value


typedef enum {
    FRONT_CENTER_T,
    FRONT_LEFT_T,
    FRONT_RIGHT_T,
    BACK_LEFT_T,
    BACK_RIGHT_T
} TapeSensor;

typedef enum {
    FRONT_CENTER_P,
    FRONT_LEFT_P,
    FRONT_RIGHT_P,
    BACK_P
} ProxSensor;

/**
 * @Function Drivetrain_Init(void)
 * @param None.
 * @return None.
 * @brief  Performs all the initialization necessary for the drivetrain. this includes initializing
 * the PWM module, the A/D converter, the data directions on some pins, and
 * setting the initial motor directions.*/
void Drivetrain_Init(void);

/**
 * @Function Drivetrain_LeftMtrSpeed(char newSpeed)
 * @param newSpeed - A value between -100 and 100 which is the new speed
 * @param of the motor. 0 stops the motor. A negative value is reverse.
 * @return SUCCESS or ERROR
 * @brief  This function is used to set the speed and direction of the left motor.*/
char Drivetrain_LeftMtrSpeed(char newSpeed);

/**
 * @Function Drivetrain_RightMtrSpeed(char newSpeed)
 * @param newSpeed - A value between -100 and 100 which is the new speed
 * @param of the motor. 0 stops the motor. A negative value is reverse.
 * @return SUCCESS or ERROR
 * @brief  This function is used to set the speed and direction of the right motor.*/
char Drivetrain_RightMtrSpeed(char newSpeed);

/**
 * @Function Drivetrain_Rotate(char speed)
 * @param speed - A value between -100 and 100. Positive rotates right (clockwise),
 *               negative rotates left (counter-clockwise). 0 stops.
 * @return SUCCESS or ERROR
 * @brief  Rotates the robot in place by driving the motors in opposite directions.
 *         Left motor drives forward, right motor drives backward for a right rotation,
 *         and vice versa for a left rotation.*/
char Drivetrain_Rotate(signed int degrees);

/**
 * @Function Drivetrain_ReadTapeSensor(char speed)
 * @param sensor - Tape sensor type enum.
 * @return SENSOR_TRIPPED (black tape detected) or SENSOR_NOT_TRIPPED (nothing detected)*/
char Drivetrain_ReadTapeSensor(TapeSensor sensor);

/**
 * @Function Drivetrain_ReadTapeSensor(char speed)
 * @param sensor - prox sensor type enum.
 * @return SENSOR_TRIPPED (object detected) or SENSOR_NOT_TRIPPED (nothing detected)*/
char Drivetrain_ReadProxSensor(ProxSensor sensor);

char Drivetrain_RotateRaw(char newSpeed);

// positive is forwards, negative backwards
char Drivetrain_Advance(int16_t distanceTicks);

// set both all in pins equal to each other to brake the motors
char Drivetrain_Brake(void);

    /* Provide C++ Compatibility */
#ifdef __cplusplus
}
#endif

#endif /* DRIVETRAIN_H */

/* *****************************************************************************
 End of File
 */
