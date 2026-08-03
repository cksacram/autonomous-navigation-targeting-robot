/*
 * File:   SensorEventChecker.h
 *
 * Event checkers for tape and proximity sensors. These are polled by the
 * ES Framework and post events when a sensor changes state.
 *
 * Events posted:
 *   TAPE_ON        - a tape sensor transitioned off->on tape  (param = TapeSensor_t)
 *   TAPE_OFF       - a tape sensor transitioned on->off tape  (param = TapeSensor_t)
 *   PROX_TRIGGERED - a proximity sensor became tripped        (param = ProxSensor_t)
 *   PROX_CLEARED   - a proximity sensor became untripped      (param = ProxSensor_t)
 */

#ifndef SENSOR_EVENT_CHECKER_H
#define SENSOR_EVENT_CHECKER_H

#include <stdint.h>

/**
 * @Function CheckTapeSensors(void)
 * @return TRUE if any tape sensor changed state, FALSE otherwise
 * @brief Polls all five tape sensors. Posts TAPE_ON or TAPE_OFF for each
 *        sensor that changed since the last call. EventParam holds the
 *        TapeSensor_t ID of the sensor that changed.
 */
uint8_t CheckTapeSensors(void);

/**
 * @Function CheckProxSensors(void)
 * @return TRUE if any proximity sensor changed state, FALSE otherwise
 * @brief Polls all five proximity sensors. Posts PROX_TRIGGERED or
 *        PROX_CLEARED for each sensor that changed since the last call.
 *        EventParam holds the ProxSensor_t ID of the sensor that changed.
 */
uint8_t CheckProxSensors(void);

void UpdateMaxLidarThreshold(uint8_t dist);

void UpdateMinLidarThreshold(uint8_t dist);

uint8_t CheckLidar(void);

uint8_t CheckBeaconDetector(void);

uint8_t CheckKeyboard(void);

void InitEncoders(uint16_t ticks, char leftDir, char rightDir);

void StopEncoders(void);

uint16_t GetEncoderRemaining(void);

uint8_t CheckEncoders(void);

#endif /* SENSOR_EVENT_CHECKER_H */

/* *****************************************************************************
 End of File
 */
