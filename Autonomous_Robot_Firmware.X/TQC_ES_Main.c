#include <BOARD.h>
#include <xc.h>
#include <stdio.h>
#include "ES_Configure.h"
#include "ES_Framework.h"
#include "sensors.h"
#include "pwm.h"
#include "AD.h"
#include "serial.h"
#include "drivetrain.h"
#include "shooter.h"
#include "lidar.h"

void main(void)
{
    ES_Return_t ErrorType;

    BOARD_Init();
    SERIAL_Init();
    setvbuf(stdout, NULL, _IONBF, 0);

    printf("Starting ES Framework Robot\r\n");
    printf("using the 2nd Generation Events & Services Framework\r\n");

    // Hardware initialization
    AD_Init();
    PWM_Init();
    PWM_SetFrequency(PWM_1KHZ);
    Drivetrain_Init();
    Shooter_Init();
    Sensors_Init();
    LIDAR_Init();

    // now initialize the Events and Services Framework and start it running
    ErrorType = ES_Initialize();
    if (ErrorType == Success) {
        ErrorType = ES_Run();

    }
    //if we got to here, there was an error
    switch (ErrorType) {
    case FailedPointer:
        printf("Failed on NULL pointer");
        break;
    case FailedInit:
        printf("Failed Initialization");
        break;
    default:
        printf("Other Failure: %d", ErrorType);
        break;
    }
    for (;;)
        ;

};

/*------------------------------- Footnotes -------------------------------*/
/*------------------------------ End of file ------------------------------*/
