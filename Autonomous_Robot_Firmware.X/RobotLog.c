/*
 * File: RobotLog.c
 *
 * RAM circular log buffer for autonomous robot runs.
 * See RobotLog.h for usage.
 *
 * Memory: LOG_ENTRIES * (LOG_MSG_LEN + 1 seq byte overhead)
 *         = 64 * 41 = ~2.6 KB  (well within PIC32 RAM budget)
 */

#include "RobotLog.h"
#include "serial.h"
#include <stdio.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>

/*******************************************************************************
 * PRIVATE TYPES
 ******************************************************************************/

typedef struct {
    uint16_t seq;             /* monotonic sequence number, 0 = empty slot   */
    char     msg[LOG_MSG_LEN];
} LogEntry_t;

/*******************************************************************************
 * PRIVATE STATE
 ******************************************************************************/

static LogEntry_t log_buf[LOG_ENTRIES];
static uint8_t    log_head  = 0;   /* next slot to write                     */
static uint16_t   log_seq   = 1;   /* next sequence number (1-based)         */
static uint8_t    log_full  = 0;   /* 1 once the buffer has wrapped at least once */

/*******************************************************************************
 * PUBLIC FUNCTIONS
 ******************************************************************************/

void RobotLog_Init(void) {
    memset(log_buf, 0, sizeof(log_buf));
    log_head = 0;
    log_seq  = 1;
    log_full = 0;
}

void RobotLog_Write(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    vsnprintf(log_buf[log_head].msg, LOG_MSG_LEN, fmt, args);
    va_end(args);

    log_buf[log_head].seq = log_seq++;

    log_head = (log_head + 1) % LOG_ENTRIES;
    if (log_head == 0) {
        log_full = 1;   /* wrapped */
    }
}

void RobotLog_Dump(void) {
    uint8_t start;
    uint8_t count;
    uint8_t i;

    if (log_full) {
        /* Buffer wrapped: oldest entry is at log_head */
        start = log_head;
        count = LOG_ENTRIES;
    } else {
        /* Buffer not yet full: oldest entry is at slot 0 */
        start = 0;
        count = log_head;
    }

    if (count == 0) {
        printf("=== RobotLog: empty ===\r\n");
        return;
    }

    printf("=== RobotLog: %u entries ===\r\n", (unsigned)count);
    for (i = 0; i < count; i++) {
        uint8_t idx = (start + i) % LOG_ENTRIES;
        printf("[%3u] %s\r\n", (unsigned)log_buf[idx].seq, log_buf[idx].msg);
    }
    printf("=== end log ===\r\n");
}

void RobotLog_Clear(void) {
    memset(log_buf, 0, sizeof(log_buf));
    log_head = 0;
    log_seq  = 1;
    log_full = 0;
    printf("RobotLog: cleared\r\n");
}

uint8_t RobotLog_Count(void) {
    return log_full ? LOG_ENTRIES : log_head;
}
