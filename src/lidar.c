/*
 * File:   lidar.c
 *
 * TF-Luna LiDAR driver using UART2 in continuous output mode.
 *
 * The TF-Luna streams 9-byte frames at 100Hz by default:
 *   Byte 0:   0x59  (frame header 1)
 *   Byte 1:   0x59  (frame header 2)
 *   Byte 2:   Distance low byte   \
 *   Byte 3:   Distance high byte  /  dist_cm = byte2 | (byte3 << 8)
 *   Byte 4:   Strength low byte   \
 *   Byte 5:   Strength high byte  /  strength = byte4 | (byte5 << 8)
 *   Byte 6:   Temperature low byte   \
 *   Byte 7:   Temperature high byte  /  temp_raw = byte6 | (byte7 << 8)
 *   Byte 8:   Checksum = lower 8 bits of (byte0+byte1+...+byte7)
 *
 * UART2 config: 115200 baud, 8N1.
 * Fpb assumed = 40 MHz (80 MHz Fosc / 2).
 * BRG = Fpb / (4 * baud) - 1 = 86  (BRGH=1 for better accuracy)
 */

#include "lidar.h"
#include <xc.h>
#include <BOARD.h>

/*******************************************************************************
 * PRIVATE #DEFINES                                                            *
 ******************************************************************************/

#define TFLUNA_HEADER       0x59
#define TFLUNA_FRAME_LEN    9
#define TFLUNA_BAUD         115200

/* BRG for 115200 at Fpb=40MHz with BRGH=1:
 * BRG = 40000000 / (4 * 115200) - 1 = 86.8 -> 86
 * Actual baud: 40000000 / (4 * 87) = 114942  (~0.2% error, well within spec) */
#define UART2_BRG_VALUE     86

/* Frame parser states */
#define STATE_HEADER1   0
#define STATE_HEADER2   1
#define STATE_DATA      2

/*******************************************************************************
 * PRIVATE VARIABLES                                                           *
 ******************************************************************************/

static uint16_t cachedDistance = 0;
static uint16_t cachedStrength = 0;
static uint8_t  dataReady = FALSE;

/* Frame assembly buffer and parser state */
static uint8_t  frameBuffer[TFLUNA_FRAME_LEN];
static uint8_t  parserState = STATE_HEADER1;
static uint8_t  byteIndex = 0;

/*******************************************************************************
 * PRIVATE FUNCTIONS                                                           *
 ******************************************************************************/

/**
 * @brief Validates the checksum of a completed frame buffer.
 * @return TRUE if checksum passes, FALSE otherwise.
 */
static uint8_t ValidateChecksum(void) {
    uint16_t sum = 0;
    uint8_t i;
    for (i = 0; i < (TFLUNA_FRAME_LEN - 1); i++) {
        sum += frameBuffer[i];
    }
    return ((sum & 0xFF) == frameBuffer[TFLUNA_FRAME_LEN - 1]);
}

/**
 * @brief Parses a completed, checksum-validated frame and updates the cache.
 */
static void ParseFrame(void) {
    cachedDistance = (uint16_t) frameBuffer[2] | ((uint16_t) frameBuffer[3] << 8);
    cachedStrength = (uint16_t) frameBuffer[4] | ((uint16_t) frameBuffer[5] << 8);
    dataReady = TRUE;
}

/**
 * @brief Processes a single byte through the frame parser state machine.
 * @return LIDAR_OK on complete valid frame, LIDAR_BAD_CHECKSUM on checksum
 *         failure, LIDAR_WEAK_SIGNAL on low strength, LIDAR_NO_DATA otherwise.
 */
static int8_t ProcessByte(uint8_t byte) {
    switch (parserState) {

        case STATE_HEADER1:
            if (byte == TFLUNA_HEADER) {
                frameBuffer[0] = byte;
                parserState = STATE_HEADER2;
            }
            break;

        case STATE_HEADER2:
            if (byte == TFLUNA_HEADER) {
                frameBuffer[1] = byte;
                byteIndex = 2;
                parserState = STATE_DATA;
            } else {
                /* False start — reset and check if this byte is a new header */
                parserState = STATE_HEADER1;
                if (byte == TFLUNA_HEADER) {
                    frameBuffer[0] = byte;
                    parserState = STATE_HEADER2;
                }
            }
            break;

        case STATE_DATA:
            frameBuffer[byteIndex++] = byte;
            if (byteIndex == TFLUNA_FRAME_LEN) {
                parserState = STATE_HEADER1;
                byteIndex = 0;
                if (!ValidateChecksum()) {
                    return LIDAR_BAD_CHECKSUM;
                }
                ParseFrame();
                if (cachedStrength < LIDAR_MIN_STRENGTH) {
                    return LIDAR_WEAK_SIGNAL;
                }
                return LIDAR_OK;
            }
            break;
    }
    return LIDAR_NO_DATA;
}

/*******************************************************************************
 * PUBLIC FUNCTIONS                                                            *
 ******************************************************************************/

/**
 * @Function LIDAR_Init(void)
 */
char LIDAR_Init(void) {
    /* Disable UART2 before configuring */
    U2MODEbits.UARTEN = 0;

    /* Set baud rate (BRGH=1 for high-speed mode) */
    U2MODEbits.BRGH = 1;
    U2BRG = UART2_BRG_VALUE;

    /* 8-bit data, no parity, 1 stop bit (reset value, set explicitly) */
    U2MODEbits.PDSEL = 0; /* 8-bit data, no parity */
    U2MODEbits.STSEL = 0; /* 1 stop bit            */

    /* Enable UART2 and receiver */
    U2MODEbits.UARTEN = 1;
    U2STAbits.UTXEN = 1;   /* TX enable (required even if only receiving) */
    U2STAbits.URXEN = 1;   /* RX enable — must be set explicitly or receiver stays off */

    /* Clear any overflow error from a cold start */
    U2STAbits.OERR = 0;

    /* Reset parser state */
    parserState = STATE_HEADER1;
    byteIndex = 0;
    dataReady = FALSE;
    cachedDistance = 0;
    cachedStrength = 0;

    return SUCCESS;
}

/**
 * @Function LIDAR_Update(void)
 */
int8_t LIDAR_Update(void) {
    int8_t result = LIDAR_NO_DATA;

    /* Clear overflow error if it occurred (discards corrupted bytes) */
    if (U2STAbits.OERR) {
        U2STAbits.OERR = 0;
    }

    /* Process all bytes currently in the RX buffer */
    while (U2STAbits.URXDA) {
        uint8_t byte = (uint8_t) U2RXREG;
        int8_t r = ProcessByte(byte);
        /* Promote result: OK > WEAK_SIGNAL > BAD_CHECKSUM > NO_DATA */
        if (r == LIDAR_OK || result == LIDAR_NO_DATA) {
            result = r;
        }
    }

    return result;
}

/**
 * @Function LIDAR_GetDistance(void)
 */
uint16_t LIDAR_GetDistance(void) {
    return cachedDistance;
}

/**
 * @Function LIDAR_GetStrength(void)
 */
uint16_t LIDAR_GetStrength(void) {
    return cachedStrength;
}

/**
 * @Function LIDAR_IsDataReady(void)
 */
uint8_t LIDAR_IsDataReady(void) {
    return dataReady;
}

/*******************************************************************************
 * TEST HARNESS                                                                *
 * To use: define LIDAR_TEST at the project level (or uncomment below).       *
 * Compile with: lidar.c, BOARD.c, serial.c only.                             *
 * Connect a terminal at 115200 baud on the debug UART (Z10/Z12).             *
 ******************************************************************************/

//#define LIDAR_TEST
#ifdef LIDAR_TEST

#include <stdio.h>

/* At 80MHz, ~800000 iterations is roughly 1 second */
#define HEARTBEAT_INTERVAL 800000

int main(void) {
    int i;
    int noDataCount = 0;

    BOARD_Init();   /* handles serial init internally */
    printf("\r\n[1] BOARD_Init complete");

    LIDAR_Init();
    printf("\r\n[2] LIDAR_Init complete");

    printf("\r\n=== TF-Luna LiDAR Test Harness ===");
    printf("\r\nWaiting for frames...\r\n");

    while (1) {
        int8_t status = LIDAR_Update();

        switch (status) {
            case LIDAR_OK:
                noDataCount = 0;
                printf("\r\nDistance: %u cm  |  Strength: %u",
                        LIDAR_GetDistance(), LIDAR_GetStrength());
                break;

            case LIDAR_WEAK_SIGNAL:
                noDataCount = 0;
                printf("\r\nDistance: %u cm  |  Strength: %u  [WEAK - reading unreliable]",
                        LIDAR_GetDistance(), LIDAR_GetStrength());
                break;

            case LIDAR_BAD_CHECKSUM:
                printf("\r\n[BAD CHECKSUM - frame dropped]");
                break;

            case LIDAR_NO_DATA:
            default:
                noDataCount++;
                if (noDataCount >= HEARTBEAT_INTERVAL) {
                    printf("\r\n[waiting for LIDAR data...]");
                    noDataCount = 0;
                }
                break;
        }
    }

    return 0;
}

#endif /* LIDAR_TEST */

/* *****************************************************************************
 End of File
 */
