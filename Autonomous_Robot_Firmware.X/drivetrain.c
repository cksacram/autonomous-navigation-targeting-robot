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

//#define MOTOR_TEST
//#define IR_SENSOR_TEST

#include "drivetrain.h"
#include <BOARD.h>
#include <xc.h>
#include <stdio.h>

#include "serial.h"
#include <string.h>
#include <stdlib.h>
#include "AD.h"
#include "IO_Ports.h"
#include "pwm.h"
#include "LED.h"
#include "lidar.h"
#include "shooter.h"
#include "timers.h"
#include "sensors.h"
#include "SensorEventChecker.h"

/*******************************************************************************
 * PRIVATE #DEFINES                                                            *
 ******************************************************************************/

#define RIGHT_FWD_DRIVE (IO_PortsClearPortBits(PORTZ, PIN4), IO_PortsSetPortBits(PORTY, PIN7))  // in1=Y7, in2=Z4
#define RIGHT_BCK_DRIVE (IO_PortsClearPortBits(PORTY, PIN7), IO_PortsSetPortBits(PORTZ, PIN4))
#define LEFT_FWD_DRIVE  (IO_PortsClearPortBits(PORTY, PIN11), IO_PortsSetPortBits(PORTY, PIN9)) // in3=Y9, in4=Y11
#define LEFT_BCK_DRIVE  (IO_PortsClearPortBits(PORTY, PIN9), IO_PortsSetPortBits(PORTY, PIN11))

/*******************************************************************************
 * PUBLIC FUNCTIONS                                                           *
 ******************************************************************************/


/**
 * @Function Drivetrain_Init(void)
 * @param None.
 * @return None.
 * @brief  Performs all the initialization necessary for the drivetrain.*/
void Drivetrain_Init(void) {
    
    // drivetrain motor pins — direction on PORTY, PWM enable on Y10/Y12
    IO_PortsSetPortOutputs(PORTY, (PIN7 | PIN9 | PIN11));        // in1, in3, in4
    IO_PortsSetPortOutputs(PORTZ, PIN4);                         // in2 moved to Z4
    PWM_AddPins(PWM_PORTY10 | PWM_PORTY12); // EN1 (Y10) | EN2 (Y12)
    
}

/**
 * @Function Drivetrain_LeftMtrSpeed(char newSpeed)
 * @param newSpeed - A value between -100 and 100 which is the new speed
 * @param of the motor. 0 stops the motor. A negative value is reverse.
 * @return SUCCESS or ERROR
 * @brief  This function is used to set the speed and direction of the left motor.*/
char Drivetrain_LeftMtrSpeed(char newSpeed) {
    // check boundaries (-100 to 100)
    if ((newSpeed < -DRIVETRAIN_MAXSPEED) || (newSpeed > DRIVETRAIN_MAXSPEED)) {
        return (ERROR);
    }
    
    // set out3 & out4 pins to correct values depending on direction
    if (newSpeed < 0) {
        LEFT_BCK_DRIVE;
        newSpeed = newSpeed * (-1); // set speed to a positive value
    } else {
        LEFT_FWD_DRIVE;
    }

    // set pwm signal for en2
    if (PWM_SetDutyCycle(PWM_PORTY12, newSpeed * (MAX_PWM / DRIVETRAIN_MAXSPEED)) == ERROR) {
        return (ERROR);
    }
    
    return (SUCCESS);
}

/**
 * @Function Drivetrain_RightMtrSpeed(char newSpeed)
 * @param newSpeed - A value between -100 and 100 which is the new speed
 * @param of the motor. 0 stops the motor. A negative value is reverse.
 * @return SUCCESS or ERROR
 * @brief  This function is used to set the speed and direction of the right motor.*/
char Drivetrain_RightMtrSpeed(char newSpeed) {
    // check boundaries (-100 to 100)
    if ((newSpeed < -DRIVETRAIN_MAXSPEED) || (newSpeed > DRIVETRAIN_MAXSPEED)) {
        return (ERROR);
    }
    
    // set out1 & out2 pins to correct values depending on direction
    if (newSpeed < 0) {
        RIGHT_BCK_DRIVE;
        newSpeed = newSpeed * (-1); // set speed to a positive value
    } else {
        RIGHT_FWD_DRIVE;
    }

    // set pwm signal for en1
    if (PWM_SetDutyCycle(PWM_PORTY10, newSpeed * (MAX_PWM / DRIVETRAIN_MAXSPEED)) == ERROR) {
        return (ERROR);
    }
    
    return (SUCCESS);
}

char Drivetrain_RotateRaw(char newSpeed) {
    // check boundaries (-100 to 100)
    if ((newSpeed < -DRIVETRAIN_MAXSPEED) || (newSpeed > DRIVETRAIN_MAXSPEED)) {
        return (ERROR);
    }


    /* positive = CW  (left fwd, right back)
     * negative = CCW (right fwd, left back) */
    Drivetrain_LeftMtrSpeed(newSpeed);
    Drivetrain_RightMtrSpeed(-newSpeed);


    return (SUCCESS);
}

// positive is CW (turn right), negative is CCW (turn left)
char Drivetrain_Rotate(signed int degrees) {
    if (degrees == 0) return ERROR;
    signed int dir   = (degrees > 0) ? 1 : -1;
    uint16_t   ticks = (uint16_t)((abs(degrees) * (uint32_t)TICKS_FOR_90DEG) / 90);
    InitEncoders(ticks, dir, -dir); 
    
    return SUCCESS;
}

// positive is forwards, negative backwards
char Drivetrain_Advance(int16_t distanceTicks) {
    if (distanceTicks == 0) return ERROR;

    signed char dir = 1;
    if (distanceTicks < 0) {
        dir = -1;
        distanceTicks *= -1;
    }

    InitEncoders(distanceTicks, dir, dir);

    return SUCCESS;
}

char Drivetrain_Brake(void) {
    IO_PortsSetPortBits(PORTY, (PIN7 | PIN9 | PIN11));
    IO_PortsSetPortBits(PORTZ, PIN4);
    PWM_SetDutyCycle(PWM_PORTY10, DRIVETRAIN_MAXSPEED * (MAX_PWM / DRIVETRAIN_MAXSPEED));
    PWM_SetDutyCycle(PWM_PORTY12, DRIVETRAIN_MAXSPEED * (MAX_PWM / DRIVETRAIN_MAXSPEED));
    return SUCCESS;
}

#ifdef MOTOR_TEST

int main(void) {
    
    BOARD_Init();
    PWM_Init();
    PWM_SetFrequency(PWM_1KHZ);
    SERIAL_Init();
    Drivetrain_Init();

    char input;
    signed char direction = 1;
    Drivetrain_LeftMtrSpeed(0);
    Drivetrain_RightMtrSpeed(0);

    while(1) {

        // motor controller
        if (!IsReceiveEmpty()) {
            input = GetChar();
            PutChar(input);

            switch (input) {
                case 'd':
                    direction *= -1;
                    break;
                case 'r':
                    Drivetrain_LeftMtrSpeed(50);
                    Drivetrain_RightMtrSpeed(-50);
                    break;
                case 'l':
                    Drivetrain_LeftMtrSpeed(-50);
                    Drivetrain_RightMtrSpeed(50);
                    break;
                case '0':
                    Drivetrain_LeftMtrSpeed(0);
                    Drivetrain_RightMtrSpeed(0);
                    break;
                case '1':
                    Drivetrain_LeftMtrSpeed(20*direction);
                    Drivetrain_RightMtrSpeed(20*direction);
                    break;
                case '2':
                    Drivetrain_LeftMtrSpeed(40*direction);
                    Drivetrain_RightMtrSpeed(40*direction);
                    break;
                case '3':
                    Drivetrain_LeftMtrSpeed(60*direction);
                    Drivetrain_RightMtrSpeed(60*direction);
                    break;
                case '4':
                    Drivetrain_LeftMtrSpeed(80*direction);
                    Drivetrain_RightMtrSpeed(80*direction);
                    break;
                case '5':
                    Drivetrain_LeftMtrSpeed(100*direction);
                    Drivetrain_RightMtrSpeed(100*direction);
                    break;
            }
        }
    }
        
    return 0;
    
}

#endif

#ifdef IR_SENSOR_TEST

#define DELAY_OUTER     40
#define DELAY_INNER     20000
#define DEBOUNCE_COUNT  3   /* consecutive matching reads required to register a change */
#define AGITATOR_TIMER  0

/* Test-bench-only constants (ROTATE_TICKS_*, ROTATE_TIMEOUT, CORRECTION_* live
 * at the top of the file so they're shared with Drivetrain_TurnDegrees). */
#define ROTATE_SPEED       50

/* Stuck-wheel detection and reverse-kick recovery constants */
#define STALL_SILENCE_ITERS   80000UL /* silent-wheel trigger: ~160ms of no edges */
#define KICK_SPEED            35      /* gentler kick than full ROTATE_SPEED for smoothness */
#define KICK_MIN_TICKS        3U      /* min reverse ticks per kick */
#define KICK_MAX_ITERS        150000UL/* safety cap on kick duration */
#define KICK_SETTLE_ITERS     5000UL  /* brief stop between kick and resume */
#define KICK_GRACE_ITERS      80000UL /* pause stall detection this long after a kick */
#define MAX_KICKS             3       /* retry cap */

static void nop_delay(void) {
    volatile unsigned int i, j;
    for (i = 0; i < DELAY_OUTER; i++) {
        for (j = 0; j < DELAY_INNER; j++) {
            asm("nop");
        }
    }
}

/* Sample encoder A channels for a fixed count.
 * acc_l/acc_r: signed running totals updated by dir (+1 fwd, -1 rev).
 * Prints per-step ticks, RPM, mm/s, and accumulated net displacement. */
static void sample_encoders(long *acc_l, long *acc_r, signed char dir) {
    unsigned int lt = 0, rt = 0;
    unsigned char pla = PORTV04_BIT, pra = PORTV08_BIT;
    volatile unsigned long k;
    for (k = 0; k < 2000000UL; k++) {
        unsigned char la = PORTV04_BIT, ra = PORTV08_BIT;
        if (la && !pla) lt++;
        if (ra && !pra) rt++;
        pla = la;
        pra = ra;
    }

    *acc_l += (long)lt * dir;
    *acc_r += (long)rt * dir;

    /* RPM  = ticks * 60 / (495 PPR * 5.94s window) = ticks * 60 / 2940 */
    /* mm/s = RPM * 235.6mm_circumference / 60       = ticks * 2356 / 29400 */
    unsigned int rpm_l  = (unsigned long)lt * 60UL   / 2940UL;
    unsigned int rpm_r  = (unsigned long)rt * 60UL   / 2940UL;
    unsigned int mps_l  = (unsigned long)lt * 2356UL / 29400UL;
    unsigned int mps_r  = (unsigned long)rt * 2356UL / 29400UL;

    /* net displacement in mm: acc * 235.6 / 495 = acc * 2356 / 4950 */
    long net_mm_l = *acc_l * 2356L / 4950L;
    long net_mm_r = *acc_r * 2356L / 4950L;

    printf("  ticks L:%4u R:%4u | RPM L:%3u R:%3u | mm/s L:%3u R:%3u\r\n",
           lt, rt, rpm_l, rpm_r, mps_l, mps_r);
    printf("  accum L:%+6ld R:%+6ld ticks  net L:%+6ld R:%+6ld mm\r\n",
           *acc_l, *acc_r, net_mm_l, net_mm_r);
}

/* Rough iteration->ms conversion for the tight encoder polling loop.
 * Derived from sample_encoders (2M iters = 5940ms with 2-port-read loop);
 * this loop has 1 port read so it's ~1.5x faster. Tune for better accuracy. */
#define ITERS_PER_MS  500UL

/* Any keypress on serial = abort. Drains the input, stops all motors, returns 1. */
static int test_check_abort(void) {
    if (!IsReceiveEmpty()) {
        while (!IsReceiveEmpty()) GetChar();
        Drivetrain_LeftMtrSpeed(0);
        Drivetrain_RightMtrSpeed(0);
        Shooter_SetFlywheelSpeed(0);
        Shooter_SetAgitatorSpeed(0);
        printf("\r\n** ABORT — motors stopped **\r\n");
        return 1;
    }
    return 0;
}

/* Stoppable delay: runs `count` nop_delays (~40ms each) with abort checks between.
 * Returns 1 if aborted, 0 if completed. */
static int stoppable_nop_delays(unsigned int count) {
    unsigned int i;
    for (i = 0; i < count; i++) {
        nop_delay();
        if (test_check_abort()) return 1;
    }
    return 0;
}

/* Rotate exactly `deg` degrees at `speed` with stuck-wheel detection and reverse-kick recovery.
 * Uses signed net tick tracking: both wheels must hit target (min, not average).
 * On stall detection, executes reverse kicks to recover.
 * Returns 1 if aborted by serial keypress, 0 on success. */
static int test_rotation(int deg, signed char speed) {
    unsigned int target = (unsigned int)((unsigned long)(deg < 0 ? -deg : deg)
                                          * ROTATE_TICKS_NUM / ROTATE_TICKS_DEN);
    signed char rot_spd = (deg >= 0) ? speed : (signed char)-speed;

    /* Signed net tick counters */
    int lt_net = 0, rt_net = 0;
    signed char cmd_dir = +1;  /* +1 = forward (toward target), -1 = reverse (kick) */

    /* Stall detection state (silence-only) */
    unsigned long lt_last_tick_iters = 0, rt_last_tick_iters = 0;
    unsigned long grace_until_iters  = 0;

    /* Kick recovery state */
    unsigned char kick_count = 0;
    signed char rot_kick = (deg >= 0) ? (signed char)-KICK_SPEED : (signed char)KICK_SPEED;

    /* Per-wheel exit flags */
    unsigned char left_done = 0, right_done = 0;

    /* Sign helper: +1 for CW rotation, -1 for CCW (which side is forward) */
    signed char sgn = (deg >= 0) ? +1 : -1;

    unsigned char pla = PORTV04_BIT, pra = PORTV08_BIT;
    unsigned long iters = 0;
    unsigned char done = 0;
    unsigned char failed = 0;

    Drivetrain_Rotate(rot_spd);

    while (!done && iters < ROTATE_TIMEOUT) {
        unsigned char la = PORTV04_BIT, ra = PORTV08_BIT;
        unsigned char lt_edge = (la && !pla);
        unsigned char rt_edge = (ra && !pra);

        if (lt_edge) { lt_net += cmd_dir; lt_last_tick_iters = 0; }
        if (rt_edge) { rt_net += cmd_dir; rt_last_tick_iters = 0; }

        pla = la;
        pra = ra;
        iters++;

        /* Per-wheel exit: stop each wheel the instant IT hits target.
         * Eliminates "fast-wheel overshoots while waiting for slow wheel". */
        if (cmd_dir == +1) {
            if (!left_done  && lt_net >= (int)target) {
                Drivetrain_LeftMtrSpeed(0);
                left_done = 1;
            }
            if (!right_done && rt_net >= (int)target) {
                Drivetrain_RightMtrSpeed(0);
                right_done = 1;
            }
            if (left_done && right_done) { done = 1; break; }
        }

        /* Silence-only stall detection (after grace period, both still active) */
        if (cmd_dir == +1 && !left_done && !right_done && iters > grace_until_iters) {
            lt_last_tick_iters++;
            rt_last_tick_iters++;
            unsigned char stalled =
                (lt_last_tick_iters > STALL_SILENCE_ITERS && rt_net > 0) ||
                (rt_last_tick_iters > STALL_SILENCE_ITERS && lt_net > 0);
            if (stalled) {
                kick_count++;
                if (kick_count > MAX_KICKS) { failed = 1; done = 1; break; }

                Drivetrain_Rotate(rot_kick);
                cmd_dir = -1;
                unsigned int kick_lt = 0, kick_rt = 0;
                unsigned long kick_iters = 0;
                while ((kick_lt < KICK_MIN_TICKS || kick_rt < KICK_MIN_TICKS) &&
                       kick_iters < KICK_MAX_ITERS) {
                    la = PORTV04_BIT;
                    ra = PORTV08_BIT;
                    if (la && !pla) { kick_lt++; lt_net += cmd_dir; }
                    if (ra && !pra) { kick_rt++; rt_net += cmd_dir; }
                    pla = la;
                    pra = ra;
                    kick_iters++;
                    if ((kick_iters & 0xFFFUL) == 0 && test_check_abort()) return 1;
                }
                Drivetrain_LeftMtrSpeed(0);
                Drivetrain_RightMtrSpeed(0);
                unsigned long settle;
                for (settle = 0; settle < KICK_SETTLE_ITERS; settle++) { /* spin */ }
                Drivetrain_Rotate(rot_spd);
                cmd_dir = +1;
                lt_last_tick_iters = 0;
                rt_last_tick_iters = 0;
                grace_until_iters  = iters + KICK_GRACE_ITERS;
            }
        }

        if ((iters & 0xFFFUL) == 0 && test_check_abort()) return 1;
    }

    Drivetrain_LeftMtrSpeed(0);
    Drivetrain_RightMtrSpeed(0);

    /* Post-rotation correction: if average final position drifted past target
     * by more than CORRECTION_TOLERANCE ticks, do a slow corrective rotation. */
    int corr_ticks = 0;  /* signed: + = overshoot (rotated back); - = undershoot */
    if (!failed && iters < ROTATE_TIMEOUT) {
        unsigned long s;
        for (s = 0; s < CORRECTION_SETTLE_ITERS; s++) { /* let coast finish */ }

        int avg   = (lt_net + rt_net) / 2;
        int error = avg - (int)target;  /* + = overshot, - = undershot */

        if (error > CORRECTION_TOLERANCE || error < -CORRECTION_TOLERANCE) {
            signed char corr_spd = (error > 0)
                ? (signed char)(-sgn * CORRECTION_SPEED)   /* overshoot -> reverse */
                : (signed char)( sgn * CORRECTION_SPEED);  /* undershoot -> forward */
            unsigned int needed = (error > 0) ? (unsigned int)error : (unsigned int)(-error);
            unsigned int corr_lt = 0, corr_rt = 0;
            unsigned long c_iters = 0;
            pla = PORTV04_BIT;
            pra = PORTV08_BIT;
            Drivetrain_Rotate(corr_spd);
            while (((corr_lt + corr_rt) >> 1) < needed && c_iters < CORRECTION_TIMEOUT) {
                unsigned char la = PORTV04_BIT, ra = PORTV08_BIT;
                if (la && !pla) corr_lt++;
                if (ra && !pra) corr_rt++;
                pla = la;
                pra = ra;
                c_iters++;
                if ((c_iters & 0xFFFUL) == 0 && test_check_abort()) return 1;
            }
            Drivetrain_LeftMtrSpeed(0);
            Drivetrain_RightMtrSpeed(0);

            signed char corr_sign = (error > 0) ? -1 : +1;
            lt_net += (int)corr_lt * corr_sign;
            rt_net += (int)corr_rt * corr_sign;
            corr_ticks = (int)((corr_lt + corr_rt) / 2) * corr_sign;
        }
    }

    unsigned int est_ms = (unsigned int)(iters / ITERS_PER_MS);
    printf("  %4d deg @ %3d%%: L=%+d R=%+d target=%u est %u ms kicks=%u corr=%+d %s\r\n",
           deg, (int)speed, lt_net, rt_net, target, est_ms, kick_count, corr_ticks,
           (iters >= ROTATE_TIMEOUT) ? "[TIMEOUT]" : (failed ? "[FAIL]" : "[OK]"));
    return 0;
}

/* Rotate in place at a given speed for the same 5.94s window as sample_encoders.
 * Reports ticks on each wheel and the estimated time (ms) to reach TURN_90_TICKS. */
static void sample_rotation(signed char speed) {
    unsigned int lt = 0, rt = 0;
    unsigned char pla = PORTV04_BIT, pra = PORTV08_BIT;
    volatile unsigned long k;
    Drivetrain_Rotate(speed);
    for (k = 0; k < 2000000UL; k++) {
        unsigned char la = PORTV04_BIT, ra = PORTV08_BIT;
        if (la && !pla) lt++;
        if (ra && !pra) rt++;
        pla = la;
        pra = ra;
    }
    Drivetrain_LeftMtrSpeed(0);
    Drivetrain_RightMtrSpeed(0);

    unsigned int avg   = (lt + rt) / 2;
    /* t90_ms = TURN_90_TICKS / (avg_ticks / 5940ms) = 286 * 5940 / avg */
    unsigned int t90ms = (avg > 0) ? (unsigned int)(286UL * 5940UL / avg) : 9999U;
    printf("  ticks L:%4u R:%4u | avg:%4u | est 90deg: %4u ms\r\n",
           lt, rt, avg, t90ms);
}

int main(void) {
    
    BOARD_Init();
    TIMERS_Init();
    PWM_Init();
    PWM_SetFrequency(PWM_1KHZ);
    SERIAL_Init();
    Drivetrain_Init();
    Shooter_Init();
    LIDAR_Init();

    // small delay so the serial terminal is ready before the first print
    nop_delay();

    printf("\r\n=== IR Sensor + LiDAR Testbench ===\r\n");
    printf("Format:  TAPE [FC FL FR BL BR]   PROX [FC FL FR BK]\r\n");
    printf("1 = tripped, 0 = idle\r\n");
    printf("Commands (type + Enter): lidar  motor test  flywheel  voltage  agitator  rotate <deg>  rot timer  rot test\r\n\r\n");

    // confirmed (debounced) states
    static unsigned char last_t_fc = SENSOR_NOT_TRIPPED, last_t_fl = SENSOR_NOT_TRIPPED;
    static unsigned char last_t_fr = SENSOR_NOT_TRIPPED, last_t_bl = SENSOR_NOT_TRIPPED;
    static unsigned char last_t_br = SENSOR_NOT_TRIPPED;
    static unsigned char last_p_fc = SENSOR_NOT_TRIPPED, last_p_fl = SENSOR_NOT_TRIPPED;
    static unsigned char last_p_fr = SENSOR_NOT_TRIPPED, last_p_bk = SENSOR_NOT_TRIPPED;

    // consecutive-sample counters (positive = counting toward TRIPPED, negative = counting toward NOT_TRIPPED)
    static signed char db_t_fc = 0, db_t_fl = 0, db_t_fr = 0, db_t_bl = 0, db_t_br = 0;
    static signed char db_p_fc = 0, db_p_fl = 0, db_p_fr = 0, db_p_bk = 0;

// helper macro: increment counter toward new reading; fire & reset when it hits DEBOUNCE_COUNT
#define DEBOUNCE(raw, last, counter, label, on_str, off_str)        \
    do {                                                             \
        if ((raw) != (last)) {                                       \
            (counter) += ((raw) == SENSOR_TRIPPED) ? 1 : -1;        \
            if ((counter) >= DEBOUNCE_COUNT) {                       \
                (last) = SENSOR_TRIPPED;                             \
                (counter) = 0;                                       \
                printf(label ": %s\r\n", on_str);                   \
            } else if ((counter) <= -DEBOUNCE_COUNT) {               \
                (last) = SENSOR_NOT_TRIPPED;                         \
                (counter) = 0;                                       \
                printf(label ": %s\r\n", off_str);                  \
            }                                                        \
        } else {                                                     \
            (counter) = 0; /* reading matches confirmed state, reset counter */ \
        }                                                            \
    } while (0)

    while (1) {
        // tape sensors
        unsigned char t_fc = Drivetrain_ReadTapeSensor(FRONT_CENTER_T);
        unsigned char t_fl = Drivetrain_ReadTapeSensor(FRONT_LEFT_T);
        unsigned char t_fr = Drivetrain_ReadTapeSensor(FRONT_RIGHT_T);
        unsigned char t_bl = Drivetrain_ReadTapeSensor(BACK_LEFT_T);
        unsigned char t_br = Drivetrain_ReadTapeSensor(BACK_RIGHT_T);

        // proximity sensors
        unsigned char p_fc = Drivetrain_ReadProxSensor(FRONT_CENTER_P);
        unsigned char p_fl = Drivetrain_ReadProxSensor(FRONT_LEFT_P);
        unsigned char p_fr = Drivetrain_ReadProxSensor(FRONT_RIGHT_P);
        unsigned char p_bk = Drivetrain_ReadProxSensor(BACK_P);

        // \r at end overwrites the same line — easier to watch live.
        // switch to \r\n if you'd rather scroll through history.
        /*
        printf("TAPE [%d %d %d %d %d]   PROX [%d %d %d %d]   \r",
               t_fc, t_fl, t_fr, t_bl, t_br,
               p_fc, p_fl, p_fr, p_bk);
        nop_delay();
         */

        // keep lidar frame parser fed every loop iteration
        LIDAR_Update();

        // command input — accumulate until \r, then dispatch
        #define CMD_BUF_LEN 32
        #define LIDAR_SAMPLES 5
        static char cmd_buf[CMD_BUF_LEN];
        static unsigned char cmd_len = 0;

        if (!IsReceiveEmpty()) {
            char c = GetChar();
            if (c == '\n') {
                cmd_buf[cmd_len] = '\0';
                printf("\r\n");

                if (strcmp(cmd_buf, "motor test") == 0) {
                    const signed char speeds[] = {20, 40, 60, 80, 100};
                    const unsigned char num_speeds = 5;
                    unsigned char si;
                    long acc_l = 0, acc_r = 0;
                    printf("=== Motor Test ===\r\n");
                    printf("-- Forward --\r\n");
                    for (si = 0; si < num_speeds; si++) {
                        printf("  %3d%%:\r\n", speeds[si]);
                        Drivetrain_LeftMtrSpeed(speeds[si]);
                        Drivetrain_RightMtrSpeed(speeds[si]);
                        sample_encoders(&acc_l, &acc_r, +1);
                    }
                    printf("-- Reverse --\r\n");
                    for (si = 0; si < num_speeds; si++) {
                        printf("  -%3d%%:\r\n", speeds[si]);
                        Drivetrain_LeftMtrSpeed(-speeds[si]);
                        Drivetrain_RightMtrSpeed(-speeds[si]);
                        sample_encoders(&acc_l, &acc_r, -1);
                    }
                    Drivetrain_LeftMtrSpeed(0);
                    Drivetrain_RightMtrSpeed(0);
                    printf("-- Done, motors stopped --\r\n");

                } else if (strcmp(cmd_buf, "flywheel") == 0) {
                    printf("=== Flywheel Test ===\r\n");
                    printf("Flywheel spinning up...\r\n");
                    { // ramp up gradually to avoid inrush voltage sag
                        char spd;
                        for (spd = 5; spd <= 40; spd += 8) {
                            Shooter_SetFlywheelSpeed(spd);
                            { volatile unsigned int d; for (d = 0; d < 3; d++) nop_delay(); } // ~120ms per step
                        }
                        Shooter_SetFlywheelSpeed(40); // 4.0V
                    }
                    { volatile unsigned int d; for (d = 0; d < 25; d++) nop_delay(); } // ~1s at speed
                    printf("Adding agitator...\r\n");
                    Shooter_SetAgitatorSpeed(20); // 2V
                    { volatile unsigned int d; for (d = 0; d < 25; d++) nop_delay(); } // ~1s
                    printf("Stopping...\r\n");
                    Shooter_SetFlywheelSpeed(0);
                    Shooter_SetAgitatorSpeed(0);
                    printf("-- Done --\r\n");

                } else if (strcmp(cmd_buf, "agitator") == 0) {
                    Shooter_SetAgitatorSpeed(20); // 2V
                    printf("Agitator running for 15 seconds...\r\n");
                    TIMERS_InitTimer(AGITATOR_TIMER, 15000);
                    while (TIMERS_IsTimerExpired(AGITATOR_TIMER) != TIMER_EXPIRED) {
                        LIDAR_Update();
                    }
                    TIMERS_ClearTimerExpired(AGITATOR_TIMER);
                    Shooter_SetAgitatorSpeed(0);
                    printf("Agitator stopped\r\n");

                } else if (strcmp(cmd_buf, "lidar") == 0) {
                    uint32_t sum = 0;
                    uint16_t samples[LIDAR_SAMPLES];
                    uint8_t valid = 0;
                    unsigned int s;
                    for (s = 0; s < LIDAR_SAMPLES; s++) {
                        nop_delay();
                        LIDAR_Update();
                        if (LIDAR_IsDataReady()) {
                            samples[s] = LIDAR_GetDistance();
                            sum += samples[s];
                            valid++;
                        } else {
                            samples[s] = 0;
                        }
                    }
                    printf("LIDAR samples: [%u %u %u %u %u] cm  ",
                           samples[0], samples[1], samples[2], samples[3], samples[4]);
                    if (valid > 0) {
                        printf("avg: %u cm  strength: %u\r\n",
                               (unsigned)(sum / valid), LIDAR_GetStrength());
                    } else {
                        printf("no valid data\r\n");
                    }

                } else if (strcmp(cmd_buf, "voltage") == 0 || strcmp(cmd_buf, "adc") == 0) {
                    unsigned int adc = AD_ReadADPin(BAT_VOLTAGE);
                    unsigned int volts_x10 = (adc * 363U) / 1023U;
                    printf("Battery ADC: %u (~%u.%u V)\r\n",
                           adc, volts_x10 / 10U, volts_x10 % 10U);

                } else if (strcmp(cmd_buf, "rot test") == 0) {
                    const int angles[] = {45, 90, 180};
                    const signed char speed = 50;
                    unsigned char ai;
                    unsigned char aborted = 0;
                    printf("=== Rotation Accuracy Test ===\r\n");
                    printf("  Testing 45/90/180 deg at 50%% (CW then CCW)\r\n");
                    printf("  Press any key to abort\r\n");
                    for (ai = 0; ai < 3 && !aborted; ai++) {
                        if (test_rotation( angles[ai], speed)) { aborted = 1; break; }
                        if (stoppable_nop_delays(5))           { aborted = 1; break; }
                        if (test_rotation(-angles[ai], speed)) { aborted = 1; break; }
                        if (stoppable_nop_delays(15))          { aborted = 1; break; }
                    }
                    if (!aborted) printf("-- Done --\r\n");

                } else if (strcmp(cmd_buf, "rot timer") == 0) {
                    const signed char speeds[] = {30, 40, 50, 60, 70};
                    const unsigned char num_speeds = 5;
                    unsigned char si;
                    printf("=== Rotation Timer ===\r\n");
                    printf("  (5.94s window per speed; est 90deg uses 286-tick target)\r\n");
                    for (si = 0; si < num_speeds; si++) {
                        printf("  %3d%%:\r\n", (int)speeds[si]);
                        sample_rotation(speeds[si]);
                        { volatile unsigned int d; for (d = 0; d < 3; d++) nop_delay(); } // ~120ms settle
                    }
                    printf("-- Done --\r\n");

                } else if (strncmp(cmd_buf, "rotate ", 7) == 0) {
                    int deg = atoi(cmd_buf + 7);
                    if (deg == 0) {
                        printf("Usage: rotate <degrees>  e.g. rotate 90\r\n");
                    } else {
                        unsigned int target = (unsigned int)((unsigned long)(deg < 0 ? -deg : deg) * ROTATE_TICKS_NUM / ROTATE_TICKS_DEN);
                        signed char rot_spd = (deg > 0) ? ROTATE_SPEED : -ROTATE_SPEED;
                        printf("=== Rotate %+d deg  (target %u ticks) ===\r\n", deg, target);
                        Drivetrain_Rotate(rot_spd);
                        unsigned int ticks = 0;
                        unsigned char prev = PORTV04_BIT;
                        unsigned long tmout = 0;
                        while (ticks < target && tmout < ROTATE_TIMEOUT) {
                            unsigned char cur = PORTV04_BIT;
                            if (cur && !prev) ticks++;
                            prev = cur;
                            tmout++;
                        }
                        Drivetrain_LeftMtrSpeed(0);
                        Drivetrain_RightMtrSpeed(0);
                        printf("Stopped: %u/%u ticks  %s\r\n",
                               ticks, target, (tmout >= ROTATE_TIMEOUT) ? "[TIMEOUT]" : "[OK]");
                    }

                } else if (cmd_len > 0) {
                    printf("Unknown command: '%s'\r\n", cmd_buf);
                }

                cmd_len = 0;
                while (!IsReceiveEmpty()) GetChar(); // flush anything buffered during execution

            } else if (cmd_len < CMD_BUF_LEN - 1) {
                PutChar(c); // echo
                cmd_buf[cmd_len++] = c;
            }
        }

        // debounced change detection — prints only after DEBOUNCE_COUNT stable reads
        DEBOUNCE(t_fc, last_t_fc, db_t_fc, "TAPE FRONT_CENTER", "ON TAPE",  "OFF TAPE");
        DEBOUNCE(t_fl, last_t_fl, db_t_fl, "TAPE FRONT_LEFT  ", "ON TAPE",  "OFF TAPE");
        DEBOUNCE(t_fr, last_t_fr, db_t_fr, "TAPE FRONT_RIGHT ", "ON TAPE",  "OFF TAPE");
        DEBOUNCE(t_bl, last_t_bl, db_t_bl, "TAPE BACK_LEFT   ", "ON TAPE",  "OFF TAPE");
        DEBOUNCE(t_br, last_t_br, db_t_br, "TAPE BACK_RIGHT  ", "ON TAPE",  "OFF TAPE");
        DEBOUNCE(p_fc, last_p_fc, db_p_fc, "PROX FRONT_CENTER", "TRIPPED",  "CLEARED");
        DEBOUNCE(p_fl, last_p_fl, db_p_fl, "PROX FRONT_LEFT  ", "TRIPPED",  "CLEARED");
        DEBOUNCE(p_fr, last_p_fr, db_p_fr, "PROX FRONT_RIGHT ", "TRIPPED",  "CLEARED");
        DEBOUNCE(p_bk, last_p_bk, db_p_bk, "PROX BACK        ", "TRIPPED",  "CLEARED");
    }
        
    return 0;
    
}

#endif
