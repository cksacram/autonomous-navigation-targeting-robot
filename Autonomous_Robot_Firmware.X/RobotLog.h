/*
 * File: RobotLog.h
 *
 * RAM circular log buffer — captures printf-style messages during autonomous
 * runs (no USB needed). When USB is connected after the run, type "log" in
 * the serial console to dump everything that was recorded.
 *
 * Usage:
 *   LOG("state: %s", StateName(CurrentState));
 *   LOG("beacon span=%u", beacon_span);
 *
 * Buffer: LOG_ENTRIES slots of LOG_MSG_LEN chars each.
 * When full, oldest entries are overwritten (circular).
 *
 * Dump:
 *   RobotLog_Dump()  — prints all entries oldest-first over serial.
 *   RobotLog_Clear() — resets the buffer.
 */

#ifndef ROBOT_LOG_H
#define ROBOT_LOG_H

#include <stdint.h>

/*******************************************************************************
 * CONFIGURATION
 ******************************************************************************/
#define LOG_ENTRIES   64    /* number of slots in the ring buffer             */
#define LOG_MSG_LEN   40    /* max chars per message (including null)         */

/*******************************************************************************
 * PUBLIC API
 ******************************************************************************/

/** Initialize (zero) the log buffer. Call once at startup. */
void RobotLog_Init(void);

/** Write a formatted message into the next buffer slot. */
void RobotLog_Write(const char *fmt, ...);

/** Dump all buffered entries oldest-first over the UART. */
void RobotLog_Dump(void);

/** Clear the buffer (resets head/tail, sequence counter). */
void RobotLog_Clear(void);

/** Returns the number of entries currently stored. */
uint8_t RobotLog_Count(void);

/*******************************************************************************
 * CONVENIENCE MACRO
 * Identical call syntax to printf — just swap printf → LOG in state machines.
 ******************************************************************************/
#define LOG(fmt, ...)  RobotLog_Write(fmt, ##__VA_ARGS__)

#endif /* ROBOT_LOG_H */
