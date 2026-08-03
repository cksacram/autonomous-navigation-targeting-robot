/*
 * File:   BNO055.c
 *
 * BNO055 IMU driver — bit-bang I2C on PORT Y pins.
 *
 * WHY BIT-BANG INSTEAD OF HARDWARE I2C1:
 *   The UNO32 I/O protection board has directional buffers controlled by the
 *   TRIS register. Hardware I2C1 holds the SDA pin in output mode internally,
 *   so the protection board's buffer points PIC32→BNO055 the whole time. When
 *   the BNO055 tries to pull SDA low to send ACK, the buffer blocks it and the
 *   PIC32 always sees NACK.
 *
 *   Bit-bang explicitly toggles TRIS for SDA:
 *     TRIS=0, LAT=0  →  drive SDA low (output path active)
 *     TRIS=1         →  release SDA  (input path active; slave can pull low)
 *   This lets the BNO055 ACK reach the PIC32 through the protection board.
 *
 * SCL = PORT Y, pin 6  (RD10 / PORTY06)  — always output
 * SDA = PORT Y, pin 8  (RD9  / PORTY08)  — open-drain via TRIS toggle
 */

#include "BNO055.h"
#include "IO_Ports.h"
#include <xc.h>
#include <stdint.h>
#include "BOARD.h"

/*******************************************************************************
 * TIMING
 * Half-clock period for ~100 kHz I2C at 80 MHz:
 *   5 µs * 80 MHz / ~5 cycles-per-iter ≈ 80 iters
 * Being generous (slower is fine, BNO055 supports 10 kHz–400 kHz).
 ******************************************************************************/
#define BB_HALF_PERIOD  2000UL   /* ~4 kHz I2C — slow enough to be conservative */

#define spin_delay(n)  do { volatile uint32_t _d = (n); while (_d--) asm("nop"); } while(0)
#define bb_delay()     spin_delay(BB_HALF_PERIOD)

#define DELAY_1MS    16000UL
#define DELAY_19MS   304000UL
#define DELAY_100MS  1600000UL

/*******************************************************************************
 * PIN MACROS
 * PORTY06 / PORTY08 are defined in IO_Ports.h as SFR bit-field aliases.
 ******************************************************************************/

/* SCL: always output — simply drive high or low */
#define SCL_HIGH()    do { PORTY06_LAT  = 1; } while(0)
#define SCL_LOW()     do { PORTY06_LAT  = 0; } while(0)

/* SDA: open-drain via TRIS.
 *   SDA_LOW()    — output mode, drive 0V; protection board output path active
 *   SDA_RELEASE()— input mode, pull-up drives 3.3V; protection board input
 *                  path active, so slave can pull SDA low for ACK            */
#define SDA_LOW()     do { PORTY08_LAT = 0; PORTY08_TRIS = 0; } while(0)
#define SDA_RELEASE() do { PORTY08_TRIS = 1; } while(0)
#define SDA_READ()    (PORTY08_BIT)

/*******************************************************************************
 * BIT-BANG I2C PRIMITIVES
 ******************************************************************************/

static void bb_start(void)
{
    SDA_RELEASE(); SCL_HIGH(); bb_delay();   /* ensure both high              */
    SDA_LOW();                 bb_delay();   /* SDA falls while SCL high      */
    SCL_LOW();                 bb_delay();   /* hold                          */
}

static void bb_stop(void)
{
    SDA_LOW();     bb_delay();               /* ensure SDA low before SCL     */
    SCL_HIGH();    bb_delay();               /* SCL rises                     */
    SDA_RELEASE(); bb_delay();               /* SDA rises while SCL high      */
}

/*
 * Write one byte MSB-first.
 * Returns SUCCESS if slave ACKed (SDA pulled low on 9th clock), ERROR if NACK.
 */
static int8_t bb_write_byte(uint8_t byte)
{
    uint8_t i;
    for (i = 0; i < 8; i++) {
        if (byte & 0x80) SDA_RELEASE();
        else             SDA_LOW();
        byte <<= 1;
        bb_delay();
        SCL_HIGH(); bb_delay();
        SCL_LOW();  bb_delay();
    }

    /* ACK bit: release SDA (TRIS=1 → input path open), clock one cycle, read */
    SDA_RELEASE(); bb_delay();
    SCL_HIGH();    bb_delay();
    uint8_t nack = SDA_READ();   /* 0 = ACK pulled by slave, 1 = NACK        */
    SCL_LOW();     bb_delay();
    return nack ? ERROR : SUCCESS;
}

/*
 * Read one byte MSB-first.
 * send_ack = 1 → master ACKs  (more bytes coming)
 * send_ack = 0 → master NACKs (last byte)
 */
static uint8_t bb_read_byte(uint8_t send_ack)
{
    uint8_t byte = 0;
    uint8_t i;
    SDA_RELEASE();               /* release so slave can drive              */
    for (i = 0; i < 8; i++) {
        byte <<= 1;
        bb_delay();
        SCL_HIGH(); bb_delay();
        if (SDA_READ()) byte |= 1;
        SCL_LOW();  bb_delay();
    }
    /* master ACK or NACK */
    if (send_ack) SDA_LOW();
    else          SDA_RELEASE();
    bb_delay();
    SCL_HIGH(); bb_delay();
    SCL_LOW();  bb_delay();
    SDA_RELEASE();
    return byte;
}

/*******************************************************************************
 * PUBLIC I2C INIT, GPIO TEST, AND PING
 ******************************************************************************/

void BNO055_I2C_Init(void)
{
    PORTY06_TRIS = 0;  /* SCL: output                                        */
    PORTY06_LAT  = 1;  /* SCL: idle high                                     */
    PORTY08_TRIS = 1;  /* SDA: input (released); pull-up drives high         */
    spin_delay(DELAY_1MS);
}

void BNO055_GPIO_Test(uint8_t results[4])
{
    /* [0] SDA at idle: pull-up should hold it high */
    SDA_RELEASE();
    SCL_HIGH();
    spin_delay(DELAY_1MS);
    results[0] = SDA_READ();

    /* [1] SDA with SCL driven low: SDA should be independent */
    SCL_LOW();
    spin_delay(DELAY_1MS);
    results[1] = SDA_READ();
    SCL_HIGH();
    spin_delay(DELAY_1MS);

    /* [2] Drive SDA low manually: should read back 0 */
    SDA_LOW();
    spin_delay(DELAY_1MS);
    results[2] = SDA_READ();
    SDA_RELEASE();
    spin_delay(DELAY_1MS);

    /* [3] SCL readback: switch SCL to input, read it.
     * If the BNO055 pull-up is connected, SCL will be driven to 3.3V
     * by the BNO055 breakout and we read 1.
     * If the SCL wire is broken or BNO055 is unpowered, we read 0.
     * (SDA proved the BNO055 side has 3.3V; this proves SCL wire continuity.) */
    PORTY06_TRIS = 1;           /* SCL: switch to input */
    spin_delay(DELAY_1MS);
    results[3] = PORTY06_BIT;   /* read actual pin voltage */
    PORTY06_TRIS = 0;           /* SCL: back to output */
    PORTY06_LAT  = 1;           /* SCL: idle high */
    spin_delay(DELAY_1MS);
}

int8_t BNO055_I2C_Ping(uint8_t addr)
{
    bb_start();
    int8_t ack = bb_write_byte((uint8_t)(addr << 1));
    bb_stop();
    return ack;
}

int8_t BNO055_I2C_PingVerbose(uint8_t addr, uint8_t *min_seen)
{
    uint8_t byte = (uint8_t)(addr << 1);
    uint8_t i;

    bb_start();

    /* Clock out 8 address bits exactly like bb_write_byte */
    for (i = 0; i < 8; i++) {
        if (byte & 0x80) SDA_RELEASE();
        else             SDA_LOW();
        byte <<= 1;
        bb_delay();
        SCL_HIGH(); bb_delay();
        SCL_LOW();  bb_delay();
    }

    /* ACK window: release SDA, raise SCL, then sample SDA 64 times rapidly.
     * If the BNO055 is alive it will pull SDA low somewhere in this window. */
    SDA_RELEASE(); bb_delay();
    SCL_HIGH();

    uint8_t mn = 1;
    for (i = 0; i < 64; i++) {
        uint8_t s = SDA_READ();
        if (s == 0) mn = 0;
    }
    *min_seen = mn;

    SCL_LOW(); bb_delay();
    bb_stop();
    return (mn == 0) ? SUCCESS : ERROR;
}

/*******************************************************************************
 * REGISTER ACCESS
 ******************************************************************************/

int8_t BNO055_WriteReg(uint8_t reg, uint8_t val)
{
    bb_start();
    if (bb_write_byte((uint8_t)(BNO055_I2C_ADDR << 1)) != SUCCESS) { bb_stop(); return ERROR; }
    if (bb_write_byte(reg)                              != SUCCESS) { bb_stop(); return ERROR; }
    if (bb_write_byte(val)                              != SUCCESS) { bb_stop(); return ERROR; }
    bb_stop();
    return SUCCESS;
}

int8_t BNO055_ReadBytes(uint8_t reg, uint8_t *buf, uint8_t len)
{
    if (len == 0) return SUCCESS;

    /* Write phase: send register pointer */
    bb_start();
    if (bb_write_byte((uint8_t)(BNO055_I2C_ADDR << 1))       != SUCCESS) { bb_stop(); return ERROR; }
    if (bb_write_byte(reg)                                    != SUCCESS) { bb_stop(); return ERROR; }

    /* Repeated start + read phase */
    bb_start();
    if (bb_write_byte((uint8_t)((BNO055_I2C_ADDR << 1) | 1)) != SUCCESS) { bb_stop(); return ERROR; }

    uint8_t i;
    for (i = 0; i < len; i++) {
        buf[i] = bb_read_byte(i < len - 1);  /* ACK all except last          */
    }
    bb_stop();
    return SUCCESS;
}

int8_t BNO055_ReadReg(uint8_t reg, uint8_t *data)
{
    return BNO055_ReadBytes(reg, data, 1);
}

/*******************************************************************************
 * BNO055 INITIALIZATION
 ******************************************************************************/

int8_t BNO055_Init(void)
{
    BNO055_I2C_Init();

    /* Verify chip ID — retry up to 8x for BNO055 boot (~650 ms after POR) */
    uint8_t chip_id = 0;
    uint8_t retry;
    for (retry = 0; retry < 8; retry++) {
        if (BNO055_ReadReg(BNO055_REG_CHIP_ID, &chip_id) == SUCCESS
                && chip_id == 0xA0) break;
        spin_delay(DELAY_100MS);
    }
    if (chip_id != 0xA0) return ERROR;

    /* Must be in CONFIG mode before switching operating mode */
    if (BNO055_WriteReg(BNO055_REG_OPR_MODE, BNO055_MODE_CONFIG) != SUCCESS) return ERROR;
    spin_delay(DELAY_19MS);

    /* IMU mode: accel + gyro fusion, no magnetometer */
    if (BNO055_WriteReg(BNO055_REG_OPR_MODE, BNO055_MODE_IMU) != SUCCESS) return ERROR;
    spin_delay(DELAY_19MS);

    return SUCCESS;
}

/*******************************************************************************
 * DATA READS
 ******************************************************************************/

int16_t BNO055_GetHeadingRaw(void)
{
    uint8_t buf[2];
    if (BNO055_ReadBytes(BNO055_REG_EUL_H_LSB, buf, 2) != SUCCESS) return -1;
    return (int16_t)((uint16_t)buf[1] << 8 | (uint16_t)buf[0]);
}

int16_t BNO055_GetGyroZRaw(void)
{
    uint8_t buf[2];
    if (BNO055_ReadBytes(BNO055_REG_GYR_Z_LSB, buf, 2) != SUCCESS)
        return (int16_t)0x7FFF;
    return (int16_t)((uint16_t)buf[1] << 8 | (uint16_t)buf[0]);
}
