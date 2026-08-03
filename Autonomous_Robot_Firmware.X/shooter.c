/* ************************************************************************** */
/** Descriptive File Name

  @Company
    Company Name

  @File Name
    filename.c

  @Summary
    Brief description of the file.

  @Description
    Describe the purpose of this file.
 */
/* ************************************************************************** */

//#define TEST
//#define TEST2

#include "shooter.h"
#include <BOARD.h>
#include <xc.h>
#include <stdio.h>

#include "serial.h"
#include "AD.h"
#include "IO_Ports.h"
#include "pwm.h"
#include "LED.h"

/*******************************************************************************
 * PRIVATE #DEFINES                                                            *
 ******************************************************************************/

//#define SHOOTER_TEST


/*******************************************************************************
 * PUBLIC FUNCTIONS                                                           *
 ******************************************************************************/

/**
 * @Function Shooter_Init(void)
 * @param None.
 * @return None.*/
void Shooter_Init(void) {
    // agitator pins
    IO_PortsSetPortOutputs(PORTZ, PIN9);    // in1, in2 is gnd
    PWM_AddPins(PWM_PORTY04);               // EN1
    IO_PortsSetPortBits(PORTZ, PIN9);       // set in1 high
    PWM_SetDutyCycle(PWM_PORTY04, 0);       // init speed to 0

    // flywheel pins
    IO_PortsSetPortOutputs(PORTZ, PIN11);   // in3, in4 is gnd
    PWM_AddPins(PWM_PORTZ06);               // EN2
    IO_PortsSetPortBits(PORTZ, PIN11);      // set in3 high
    PWM_SetDutyCycle(PWM_PORTZ06, 0);       // init speed to 0
}

/**
 * @Function Shooter_SetAgitatorSpeed(char voltage);
 * @param voltage from 0 to max voltage (0: 0V, 50: 5V).
 * @return SUCCESS or ERROR.*/
char Shooter_SetAgitatorSpeed(char voltage) {
    // check boundaries (0 to 50)
    if ((voltage < MOTOR_MIN_VOLTAGE) || (voltage > MOTOR_MAX_VOLTAGE)) {
        return (ERROR);
    }
    
    // if speed is 0, brake agitator
    if (voltage == 0) {
        IO_PortsClearPortBits(PORTZ, PIN9);
        PWM_SetDutyCycle(PWM_PORTY04, MAX_PWM);
        
    // set pwm signal for en1
    } else {
        IO_PortsSetPortBits(PORTZ, PIN9);
        if (PWM_SetDutyCycle(PWM_PORTY04, voltage * (MAX_PWM / (MOTOR_MAX_VOLTAGE))) == ERROR) return (ERROR);
    }
    
    return (SUCCESS);
}

/**
 * @Function Shooter_SetFlywheelSpeed(char voltage)
 * @param voltage from 0 to 50 (0: 0V, 50: 5V).
 * @return SUCCESS or ERROR.*/
char Shooter_SetFlywheelSpeed(char voltage) {
    // check boundaries (0 to 50)
    if ((voltage < MOTOR_MIN_VOLTAGE) || (voltage > MOTOR_MAX_VOLTAGE)) {
        return (ERROR);
    }

    // set pwm signal for en1
    if (PWM_SetDutyCycle(PWM_PORTZ06, ((voltage*MAX_PWM) / MOTOR_MAX_VOLTAGE)) == ERROR) {
        return (ERROR);
    }
    
    return (SUCCESS);
}

#ifdef SHOOTER_TEST

static void nop_s(void) {
    volatile unsigned int i, j;
    for (i = 0; i < 500; i++) {
        for (j = 0; j < 1000; j++) {
            asm("nop");
        }
    }
}

int main(void) {
    
    BOARD_Init();
    PWM_Init();
    PWM_SetFrequency(PWM_1KHZ);
    SERIAL_Init();
    Shooter_Init();
    char input;
    
    while (1) {
        if (!IsReceiveEmpty()) {
            input = GetChar();
            PutChar(input);

            switch (input) {
                case 'f':
                    Shooter_SetFlywheelSpeed(50);
                    break;
                case 's':
                    Shooter_SetFlywheelSpeed(0);
                    break;
                case 'a':
                    Shooter_SetAgitatorSpeed(15);
                    nop_s();
                    Shooter_SetAgitatorSpeed(0);
                    break;
            }
        }
    }
        
    return 0;
}

#endif