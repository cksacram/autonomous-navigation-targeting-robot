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

#ifndef SHOOTER_H    /* Guard against multiple inclusion */
#define SHOOTER_H


#include <BOARD.h>

/*******************************************************************************
 * PUBLIC FUNCTION PROTOTYPES                                                  *
 ******************************************************************************/
#define MOTOR_MAX_VOLTAGE 100    // (100% duty cycle)
#define MOTOR_MIN_VOLTAGE 0     // 0V   (0% duty cycle)

/**
 * @Function Shooter_Init(void)
 * @param None.
 * @return None.*/
void Shooter_Init(void);


/**
 * @Function Shooter_SetAgitatorSpeed(char voltage);
 * @param voltage from 0 to 50 (0: 0V, 50: 5V).
 * @return SUCCESS or ERROR.*/
char Shooter_SetAgitatorSpeed(char voltage);

/**
 * @Function Shooter_SetFlywheelSpeed(char voltage)
 * @param voltage from 0 to 50 (0: 0V, 50: 5V).
 * @return SUCCESS or ERROR.*/
char Shooter_SetFlywheelSpeed(char voltage); 



    /* Provide C++ Compatibility */
#ifdef __cplusplus

#endif

#endif /* SHOOTER_H */

/* *****************************************************************************
 End of File
 */
