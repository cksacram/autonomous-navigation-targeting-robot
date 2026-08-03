/*
 * File:   lidar.h
 *
 * Driver for the Benewake TF-Luna LiDAR in UART mode.
 *
 * The TF-Luna continuously streams 9-byte frames at 100Hz (default):
 *   [0x59][0x59][Dist_L][Dist_H][Str_L][Str_H][Temp_L][Temp_H][Checksum]
 *
 * Distance is in centimeters (0-800 cm range).
 * Signal strength below LIDAR_MIN_STRENGTH indicates an unreliable reading.
 *
 * Usage:
 *   1. Call LIDAR_Init() once during hardware initialization in main.
 *   2. Call LIDAR_Update() frequently (e.g. from an event checker or service)
 *      to drain the UART buffer and parse incoming frames.
 *   3. Call LIDAR_GetDistance() to retrieve the latest valid reading.
 *
 * *** PIN NOTE ***
 * This module uses UART2 on the PIC32MX320F128H.
 * UART2 TX = X3 (RF5), UART2 RX = X6 (RF4).
 * X3 conflicts with the planned back-left proximity sensor — resolve in pinout
 * before wiring. If UART2 pins are unavailable, reassign to another port.
 */

#ifndef LIDAR_H
#define LIDAR_H

#include <BOARD.h>
#include <stdint.h>

/*******************************************************************************
 * PUBLIC #DEFINES                                                             *
 ******************************************************************************/

/* Minimum signal strength for a reading to be considered valid.
 * Readings below this are unreliable (target too far, too dark, or missing). */
#define LIDAR_MIN_STRENGTH  100

/* Maximum valid distance in cm (TF-Luna rated range). */
#define LIDAR_MAX_DISTANCE  800

/* Return codes */
#define LIDAR_OK            0
#define LIDAR_NO_DATA       1   /* LIDAR_Update() hasn't received a full frame yet */
#define LIDAR_WEAK_SIGNAL   2   /* Frame received but signal strength too low     */
#define LIDAR_BAD_CHECKSUM  3   /* Frame received but checksum failed              */

/*******************************************************************************
 * PUBLIC FUNCTION PROTOTYPES                                                  *
 ******************************************************************************/

/**
 * @Function LIDAR_Init(void)
 * @return SUCCESS or ERROR
 * @brief Initializes UART2 at 115200 baud to receive TF-Luna frames.
 *        Must be called before LIDAR_Update() or LIDAR_GetDistance().
 */
char LIDAR_Init(void);

/**
 * @Function LIDAR_Update(void)
 * @return LIDAR_OK, LIDAR_NO_DATA, LIDAR_WEAK_SIGNAL, or LIDAR_BAD_CHECKSUM
 * @brief Drains the UART2 RX buffer and parses incoming bytes one at a time
 *        using a state machine. When a complete valid frame is assembled, the
 *        internal distance cache is updated.
 *        Call this as often as possible — from an event checker or service tick.
 */
int8_t LIDAR_Update(void);

/**
 * @Function LIDAR_GetDistance(void)
 * @return Distance in cm (0-800), or 0 if no valid frame received yet.
 * @brief Returns the most recently parsed valid distance reading.
 *        Call LIDAR_Update() before this to ensure data is fresh.
 */
uint16_t LIDAR_GetDistance(void);

/**
 * @Function LIDAR_GetStrength(void)
 * @return Signal strength of the most recent valid frame.
 * @brief Low values (< LIDAR_MIN_STRENGTH) indicate an unreliable reading.
 */
uint16_t LIDAR_GetStrength(void);

/**
 * @Function LIDAR_IsDataReady(void)
 * @return TRUE if at least one valid frame has been received, FALSE otherwise.
 * @brief Use this to guard LIDAR_GetDistance() calls on startup.
 */
uint8_t LIDAR_IsDataReady(void);

#endif /* LIDAR_H */

/* *****************************************************************************
 End of File
 */
