/*
 * File:   BNO055.h
 *
 * BNO055 IMU driver for PIC32MX (UNO32).
 * Uses bit-bang I2C on SDA = RD9 / PORT Y pin 8, SCL = RD10 / PORT Y pin 6.
 * Bit-bang required because the UNO32 I/O protection board blocks ACK from
 * the slave when hardware I2C1 holds TRIS in output mode. Bit-bang explicitly
 * toggles TRIS so the BNO055 ACK passes through the protection board.
 * Operates in IMU mode (accel + gyro fusion only — no magnetometer).
 *
 * Heading is relative to the orientation at power-on / mode-set.
 * Gyro drift: ~1-2 deg/min, acceptable for a <2-minute match.
 *
 * Connection:
 *   BNO055 VDD -> 3.3V
 *   BNO055 GND -> GND
 *   BNO055 SDA -> PORT Y pin 8
 *   BNO055 SCL -> PORT Y pin 6
 *   BNO055 PS1, PS0, ADR -> GND
 *   BNO055 BOOT, RST, INT -> leave unconnected
 *   (If using raw IC, add 4.7 kOhm pull-ups on SDA and SCL to 3.3V)
 */

#ifndef BNO055_H
#define BNO055_H

#include <stdint.h>
#include "BOARD.h"

/*******************************************************************************
 * I2C ADDRESS
 ******************************************************************************/
/* ADR pin tied to GND -> address 0x28.  Tie to VDD for 0x29. */
#define BNO055_I2C_ADDR     0x28

/*******************************************************************************
 * REGISTER MAP (subset)
 ******************************************************************************/
#define BNO055_REG_CHIP_ID      0x00   /* should always read 0xA0            */
#define BNO055_REG_OPR_MODE     0x3D   /* operating mode                     */
#define BNO055_REG_UNIT_SEL     0x3B   /* unit selection (default = degrees) */
#define BNO055_REG_SYS_TRIGGER  0x3F   /* bit 5 = RST_SYS                    */
#define BNO055_REG_CALIB_STAT   0x35   /* calibration status                 */
#define BNO055_REG_EUL_H_LSB    0x1A   /* Euler heading, LSB                 */
#define BNO055_REG_EUL_H_MSB    0x1B   /* Euler heading, MSB                 */
#define BNO055_REG_GYR_Z_LSB    0x18   /* Gyro Z (yaw rate) LSB              */
#define BNO055_REG_GYR_Z_MSB    0x19   /* Gyro Z (yaw rate) MSB              */

/*******************************************************************************
 * OPERATING MODES (OPR_MODE register)
 ******************************************************************************/
#define BNO055_MODE_CONFIG  0x00   /* required for mode switches              */
#define BNO055_MODE_IMU     0x08   /* accel + gyro fusion, no magnetometer    */

/*******************************************************************************
 * PUBLIC FUNCTIONS
 ******************************************************************************/

/**
 * @brief  Configure bit-bang I2C pins only. No BNO055 setup.
 *         SCL (Y6) set to output-high; SDA (Y8) set to input (released).
 *         Call before BNO055_I2C_Ping() for bus-level diagnostics.
 */
void BNO055_I2C_Init(void);

/**
 * @brief  Ping a 7-bit I2C address. Sends START + address, checks ACK.
 * @return SUCCESS if device ACKed, ERROR if NACK or bus stuck.
 */
int8_t BNO055_I2C_Ping(uint8_t addr);

/**
 * @brief  Verbose ping: sends START + address byte, then during the ACK
 *         window samples SDA 64 times rapidly and reports the lowest value
 *         seen. Useful for catching a brief ACK pulse we'd otherwise miss.
 * @param  addr        7-bit I2C address to ping
 * @param  min_seen    Set to the minimum SDA value observed during ACK window
 *                     (0 = device did pull SDA low at some point)
 * @return SUCCESS if ACK detected in any sample, ERROR if all samples were 1
 */
int8_t BNO055_I2C_PingVerbose(uint8_t addr, uint8_t *min_seen);

/**
 * @brief  Basic GPIO sanity check — call after BNO055_I2C_Init().
 *         Reads SDA at idle (should be 1 if pull-up is working).
 *         Drives SCL low, reads SDA again (should still be 1).
 *         Drives SDA low manually, reads it back (should be 0).
 *         Leaves both pins in idle-high state when done.
 * @param  results  Array of at least 4 bytes:
 *                    [0] SDA at idle         (expect 1)
 *                    [1] SDA with SCL low    (expect 1)
 *                    [2] SDA when driven low (expect 0)
 *                    [3] SCL as input        (expect 1 = BNO055 pull-up connected)
 */
void BNO055_GPIO_Test(uint8_t results[4]);

/**
 * @brief  Initialize I2C1 and the BNO055 in IMU mode.
 *         Verifies chip ID (retries up to 8x to allow for BNO055 boot time),
 *         then switches to IMU mode (no magnetometer).
 * @return SUCCESS if BNO055 responds and enters IMU mode, ERROR otherwise.
 */
int8_t BNO055_Init(void);

/**
 * @brief  Write one byte to a BNO055 register.
 * @return SUCCESS or ERROR (bus timeout / NACK).
 */
int8_t BNO055_WriteReg(uint8_t reg, uint8_t val);

/**
 * @brief  Read one byte from a BNO055 register.
 * @return SUCCESS or ERROR.
 */
int8_t BNO055_ReadReg(uint8_t reg, uint8_t *data);

/**
 * @brief  Read `len` consecutive bytes starting at `reg`.
 * @return SUCCESS or ERROR.
 */
int8_t BNO055_ReadBytes(uint8_t reg, uint8_t *buf, uint8_t len);

/**
 * @brief  Read the Euler heading in raw 1/16-degree units.
 *         Divide by 16 to get floating-point degrees.
 *         Range: 0 - 5759  (0.0 - 359.9375 deg).
 * @return Raw heading (>= 0) on success, -1 on I2C error.
 */
int16_t BNO055_GetHeadingRaw(void);

/**
 * @brief  Read the gyro Z (yaw rate) in raw units.
 *         Default unit: 1 LSB = 1/16 deg/s (degrees-per-second mode).
 *         Positive = clockwise when viewed from above.
 * @return Signed raw yaw rate on success, 0x7FFF (INT16_MAX) on error.
 */
int16_t BNO055_GetGyroZRaw(void);

#endif /* BNO055_H */
