/* ************************************************************************** */
/**
 * @File tests.c
 *
 * @Brief ES-framework test harness for drivetrain, tape/prox sensors,
 *        flywheel, and agitator. Runs as an ES service with serial command
 *        interface.
 *
 * Commands (type + Enter):
 *   drive fwd/rev/stop   — motors at 60%
 *   steer l/r            — pivot steer
 *   rotate <n>           — non-blocking turn (90/180/-90/-180 deg)
 *   advance <n>          — non-blocking drive (positive=fwd, negative=rev ticks)
 *   enc read/reset       — read or zero encoders
 *   motor test           — speed sweep, no encoders
 *   motor load test      — fwd+rev, CW+CCW at each speed w/ encoders
 *   feedback test        — same sweep but closed-loop (CheckEncoders)
 *   tape / tape watch    — tape sensor snapshot / live poll
 *   prox                 — proximity sensor snapshot
 *   lidar                — 5-sample LiDAR average
 *   beacon scan          — spin CW, stop on beacon
 *   flywheel             — flywheel-only test
 *   agitator             — agitator-only test
 *   shooter              — flywheel + agitator combined test
 *   events on/off        — TAPE/PROX event posting
 *   help                 — print command list
 */
/* ************************************************************************** */

#include <BOARD.h>
#include <xc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

#include "ES_Configure.h"
#include "ES_Framework.h"
#include "serial.h"
#include "drivetrain.h"
#include "lidar.h"
#include "shooter.h"
#include "timers.h"
#include "sensors.h"
#include "IO_Ports.h"
#include "pwm.h"
#include "SensorEventChecker.h"
#include "BNO055.h"

#ifndef TEST_FRAMEWORK
#define TEST_FRAMEWORK
#endif

#ifdef TEST_FRAMEWORK

/*******************************************************************************
 * PRIVATE #DEFINES
 *******************************************************************************/

#define CMD_BUF_LEN        32
#define LIDAR_SAMPLES       5
#define TAPE_LIVE_PERIOD_MS 100
#define ROTATE_SPEED        50

/* Timer IDs — must be wired to PostTestService in ES_Configure.h (TEST_MODE) */
#define SETTLE_TIMER_ID      3   /* 1-second dead stop between segments     */
#define FB_TIMEOUT_TIMER_ID  4   /* max time allowed for one feedback segment */

/* Durations */
#define SETTLE_MS     1000
#define FB_TIMEOUT_MS 8000

/* Motor load test: polling iterations per segment (~0.5 s at 48 MHz) */
#define LOAD_TEST_ITERS   500000UL
/* Brief coast settle after stopping inside load_run_segment */
#define LOAD_TEST_SETTLE   10000UL
/* Blocking brake duration inside load_run_segment (~80 ms at 48 MHz) */
#define BRAKE_ITERS      1280000UL
/* Stall detection: no new ticks for this many iters triggers stall */
#define LOAD_STALL_ITERS  100000UL

/* Feedback test tick targets */
#define FB_TARGET_TICKS  400U          /* straight segment              */
#define FB_TURN_TICKS    TICKS_FOR_90DEG  /* turn segment (from drivetrain.h) */
#define FB_BASE_SPEED     40            /* PWM % used by CheckEncoders   */

/* Speed sweep shared by both tests */
#define BRAKE_SPEED_TEST   40
/* Hardware timer used for blocking delays in shooter/flywheel tests
 * (TIMERS module timer 15; separate from ES_Timer and won't conflict) */
#define TEST_HW_TIMER      15
static const signed char   load_speeds[]    = {20, 40, 60, 80, 100};
static const unsigned char load_num_speeds  = 5;

/*******************************************************************************
 * PRIVATE TYPES
 *******************************************************************************/

typedef enum {
    TEST_INIT,
    TEST_RUNNING,
    TEST_LIVE_TAPE,
    TEST_LIVE_PROX,
    TEST_MOTOR_SAMPLE,
    TEST_FLYWHEEL,
    TEST_AGITATOR,
    TEST_SEGMENT,   /* feedback test: waiting for ENCODER_EVENT or FB_TIMEOUT */
    TEST_SETTLING,  /* dead stop between segments (both tests)                 */
} TestState_t;

/*******************************************************************************
 * PRIVATE GLOBALS
 *******************************************************************************/

static uint8_t     MyPriority;
static TestState_t CurrentState = TEST_INIT;   /* module-level — must persist across calls */

/* Command interface */
static char          cmd_buf[CMD_BUF_LEN];
static unsigned char cmd_len = 0;

/* Live printing */
static uint32_t last_tape_print;
static uint32_t last_prox_print;
static uint8_t  live_tape_running = 0;
static uint8_t  live_prox_running = 0;

/* Sensor event posting toggle */
static uint8_t events_enabled = 0;

#ifndef TAPE_LIVE_TIMER
#define TAPE_LIVE_TIMER 0
#endif

/* Flywheel/agitator test state */
static uint8_t  flywheel_timer_active = 0;
static uint16_t flywheel_phase = 0;

/* Debounce state for tape */
static unsigned char last_t_fc = 0, last_t_fl = 0, last_t_fr = 0;
static unsigned char last_t_bl = 0, last_t_br = 0;
static signed char   db_t_fc = 0, db_t_fl = 0, db_t_fr = 0;
static signed char   db_t_bl = 0, db_t_br = 0;

/* Debounce state for prox */
static unsigned char last_p_fc = 0, last_p_fl = 0, last_p_fr = 0, last_p_bk = 0;
static signed char   db_p_fc = 0, db_p_fl = 0, db_p_fr = 0, db_p_bk = 0;

/* Motor sample state */
static unsigned char motor_sample_index = 0;
static signed char   motor_direction    = +1;
static const signed char   speeds[]     = {20, 40, 60, 80, 100};
static const unsigned char num_speeds   = 5;

/* Non-blocking rotation / advance state */
static uint8_t  rotate_active  = 0;
static int16_t  rotate_target  = 0;
static uint8_t  rotate_started = 0;
static uint8_t  advance_active = 0;
static int16_t  advance_target = 0;

/* Shared test-progress state (motor load + feedback tests) */
static uint8_t     ts_is_fb;       /* 1 = feedback test, 0 = raw load test */
static uint8_t     ts_section;     /* 0 = straight runs, 1 = turn runs      */
static uint8_t     ts_spd_idx;     /* index into load_speeds[]              */
static uint8_t     ts_dir;         /* 0 = FWD/CW, 1 = REV/CCW              */
static signed char ts_ldir;        /* direction multiplier for left motor   */
static signed char ts_rdir;        /* direction multiplier for right motor  */
static char        ts_label[16];   /* result row label                      */

/* Blocking-rotation constants */
#define ROTATE_TICKS_NUM  245U
#define ROTATE_TICKS_DEN   90U
#define ROTATE_TIMEOUT  6000000UL

#define STALL_SILENCE_ITERS  80000UL
#define KICK_SPEED           35
#define KICK_MIN_TICKS        3U
#define KICK_MAX_ITERS   150000UL
#define KICK_SETTLE_ITERS  5000UL
#define KICK_GRACE_ITERS  80000UL
#define MAX_KICKS             3

#define CORRECTION_TOLERANCE    5
#define CORRECTION_SPEED        35
#define CORRECTION_SETTLE_ITERS 5000UL
#define CORRECTION_TIMEOUT  500000UL

/*******************************************************************************
 * PRIVATE FUNCTION PROTOTYPES
 *******************************************************************************/

static void    help_line(const char *s);
static void    cmd_help(void);
static void    cmd_tape(void);
static void    cmd_tape_poll(void);
static void    cmd_prox(void);
static void    cmd_lidar(void);
static void    cmd_drive(char *arg);
static void    cmd_rotate(char *arg);
static void    cmd_advance(char *arg);
static void    cmd_motor_test(void);

/* Motor load test */
static int     load_run_segment(const char *label, signed char lspd, signed char rspd);
static void    cmd_motor_load_test(void);

/* ES-framework test helpers (shared by both tests) */
static void    test_setup_segment(void);
static void    test_print_segment(const char *suffix);
static uint8_t test_advance(void);
static void    test_start_fb_segment(void);
static void    cmd_feedback_test(void);

static void    cmd_flywheel(void);
static void    cmd_agitator(void);
static void    cmd_shooter(void);
static void    cmd_flywheel_exp(void);
static void    cmd_shooter_exp(char *arg);
static void    cmd_events(char *arg);
static void    cmd_beacon_scan(void);
static void    cmd_beacon(void);
static void    cmd_beacon_watch(void);
static void    cmd_bno055(void);

static int     test_rotation(int deg, signed char speed);
static int     test_rotation_simple(int deg, signed char speed);
static void    print_prompt(void);
static void    dispatch_cmd(void);

static void    post_tape_on(TapeSensor_t s);
static void    post_tape_off(TapeSensor_t s);
static void    post_prox_on(ProxSensor_t s);
static void    post_prox_off(ProxSensor_t s);

/*******************************************************************************
 * PUBLIC FUNCTIONS — ES SERVICE INTERFACE
 *******************************************************************************/

uint8_t InitTestService(uint8_t Priority) {
    ES_Event ThisEvent;
    MyPriority = Priority;

    printf("\r\n=== ES Test Framework ===\r\n");
    printf("Type 'help' for commands\r\n");
    print_prompt();

    last_tape_print = 0;
    last_prox_print = 0;

    ThisEvent.EventType = ES_INIT;
    return ES_PostToService(MyPriority, ThisEvent);
}

uint8_t PostTestService(ES_Event ThisEvent) {
    return ES_PostToService(MyPriority, ThisEvent);
}

/* ================================================================
 *  RUN SERVICE
 * ================================================================ */
ES_Event RunTestService(ES_Event ThisEvent) {
    uint8_t TransitionTest = FALSE;

    switch (CurrentState) {
        case TEST_INIT:
            if (ThisEvent.EventType == ES_INIT) {
                CurrentState = TEST_RUNNING;
            }
            break;

        case TEST_RUNNING:
            if (ThisEvent.EventType == ES_KEYINPUT) {
                char c = (char)ThisEvent.EventParam;
                if (c == '\r' || c == '\n') {
                    cmd_buf[cmd_len] = '\0';
                    printf("\r\n");
                    dispatch_cmd();
                    cmd_len = 0;
                    print_prompt();
                } else if (cmd_len < CMD_BUF_LEN - 1) {
                    PutChar(c);
                    cmd_buf[cmd_len++] = c;
                }
            }

            if (ThisEvent.EventType == TAPE_ON) {
                static const char * const name[] = {"FC", "FR", "FL", "BR", "BL"};
                uint8_t idx = (uint8_t)ThisEvent.EventParam;
                printf("[TAPE_ON  %s]\r\n", (idx < 5) ? name[idx] : "?");
            }
            if (ThisEvent.EventType == TAPE_OFF) {
                static const char * const name[] = {"FC", "FR", "FL", "BR", "BL"};
                uint8_t idx = (uint8_t)ThisEvent.EventParam;
                printf("[TAPE_OFF %s]\r\n", (idx < 5) ? name[idx] : "?");
            }
            if (ThisEvent.EventType == PROX_TRIGGERED) {
                static const char * const name[] = {"FC", "FR", "FL", "BR", "BL"};
                uint8_t idx = (uint8_t)ThisEvent.EventParam;
                printf("[PROX_ON  %s]\r\n", (idx < 5) ? name[idx] : "?");
            }
            if (ThisEvent.EventType == PROX_CLEARED) {
                static const char * const name[] = {"FC", "FR", "FL", "BR", "BL"};
                uint8_t idx = (uint8_t)ThisEvent.EventParam;
                printf("[PROX_OFF %s]\r\n", (idx < 5) ? name[idx] : "?");
            }

            if (ThisEvent.EventType == ES_TIMEOUT
                    && ThisEvent.EventParam == TAPE_LIVE_TIMER && live_tape_running) {
                TapeSensor_t i;
                for (i = 0; i < NUM_TAPE_SENSORS; i++) {
                    uint8_t state = Sensors_ReadTape(i);
                    ES_Event e = {.EventType = (state == TAPE_ON_TAPE) ? TAPE_OFF : TAPE_ON,
                                  .EventParam = i};
                    ES_PostAll(e);
                }
                ES_Timer_InitTimer(TAPE_LIVE_TIMER, TAPE_LIVE_PERIOD_MS);
                return ThisEvent;
            }

            if (ThisEvent.EventType == ENCODER_EVENT) {
                if (rotate_active) {
                    rotate_active = 0;
                    printf("Rotate %+d deg: done  L=%u R=%u ticks\r\n",
                           (int)rotate_target,
                           Sensors_LeftEncoderGet(), Sensors_RightEncoderGet());
                    print_prompt();
                } else if (advance_active) {
                    advance_active = 0;
                    printf("Advance %+d ticks: done  L=%u R=%u ticks\r\n",
                           (int)advance_target,
                           Sensors_LeftEncoderGet(), Sensors_RightEncoderGet());
                    print_prompt();
                }
            }
            break;

        /* ----------------------------------------------------------------
         * TEST_SEGMENT — feedback test segment running.
         * CheckEncoders drives motors and fires ENCODER_EVENT when done.
         * FB_TIMEOUT_TIMER_ID fires if the segment takes too long.
         * ---------------------------------------------------------------- */
        case TEST_SEGMENT:
            if (ThisEvent.EventType == ENCODER_EVENT) {
                /* CheckEncoders already stopped the motors */
                ES_Timer_StopTimer(FB_TIMEOUT_TIMER_ID);
                test_print_segment("");
                ES_Timer_InitTimer(SETTLE_TIMER_ID, SETTLE_MS);
                CurrentState = TEST_SETTLING;

            } else if (ThisEvent.EventType == ES_TIMEOUT
                       && ThisEvent.EventParam == FB_TIMEOUT_TIMER_ID) {
                /* Timed out — read before stopping encoder */
                Drivetrain_LeftMtrSpeed(0);
                Drivetrain_RightMtrSpeed(0);
                test_print_segment("  [TIMEOUT]");
                StopEncoders();
                ES_Timer_InitTimer(SETTLE_TIMER_ID, SETTLE_MS);
                CurrentState = TEST_SETTLING;
            }
            break;

        /* ----------------------------------------------------------------
         * TEST_SETTLING — 1-second dead stop between segments.
         * Kicks off the next segment when the timer fires.
         * ---------------------------------------------------------------- */
        case TEST_SETTLING:
            if (ThisEvent.EventType == ES_TIMEOUT
                && ThisEvent.EventParam == SETTLE_TIMER_ID) {

                if (test_advance()) {
                    if (ts_is_fb) {
                        test_start_fb_segment();
                        CurrentState = TEST_SEGMENT;
                    } else {
                        /* Raw load test: run next segment (blocking), then re-arm settle */
                        signed char spd  = load_speeds[ts_spd_idx];
                        load_run_segment(ts_label, ts_ldir * spd, ts_rdir * spd);
                        ES_Timer_InitTimer(SETTLE_TIMER_ID, SETTLE_MS);
                        /* stay in TEST_SETTLING */
                    }
                } else {
                    printf("------------------------------------------\r\n");
                    printf("=== Done ===\r\n");
                    printf("Diff > 0: left faster   Diff < 0: right faster\r\n");
                    CurrentState = TEST_RUNNING;
                    print_prompt();
                }
            }
            break;

        default:
            break;
    }

    if (TransitionTest) {
        ES_Event e = {.EventType = ES_EXIT, .EventParam = 0};
        RunTestService(e);
        CurrentState = TEST_RUNNING;
    }
    return ThisEvent;
}

/*******************************************************************************
 * COMMAND DISPATCHER
 *******************************************************************************/

static void dispatch_cmd(void) {
    if (cmd_len == 0) return;

    if (strcmp(cmd_buf, "help") == 0) {
        cmd_help();
    } else if (strcmp(cmd_buf, "tape") == 0) {
        cmd_tape();
    } else if (strcmp(cmd_buf, "tape watch") == 0) {
        cmd_tape_poll();
    } else if (strcmp(cmd_buf, "prox") == 0) {
        cmd_prox();
    } else if (strcmp(cmd_buf, "lidar") == 0) {
        cmd_lidar();
    } else if (strcmp(cmd_buf, "drive fwd") == 0) {
        Drivetrain_LeftMtrSpeed(60);
        Drivetrain_RightMtrSpeed(60);
        printf("Drive forward @ 60%%\r\n");
    } else if (strcmp(cmd_buf, "drive rev") == 0) {
        Drivetrain_LeftMtrSpeed(-60);
        Drivetrain_RightMtrSpeed(-60);
        printf("Drive backward @ 60%%\r\n");
    } else if (strcmp(cmd_buf, "drive stop") == 0) {
        Drivetrain_LeftMtrSpeed(0);
        Drivetrain_RightMtrSpeed(0);
        printf("Motors stopped\r\n");
    } else if (strcmp(cmd_buf, "steer l") == 0) {
        Drivetrain_LeftMtrSpeed(0);
        Drivetrain_RightMtrSpeed(60);
        printf("Steer left\r\n");
    } else if (strcmp(cmd_buf, "steer r") == 0) {
        Drivetrain_LeftMtrSpeed(60);
        Drivetrain_RightMtrSpeed(0);
        printf("Steer right\r\n");
    } else if (strncmp(cmd_buf, "rotate ", 7) == 0) {
        cmd_rotate(cmd_buf + 7);
    } else if (strncmp(cmd_buf, "advance ", 8) == 0) {
        cmd_advance(cmd_buf + 8);
    } else if (strcmp(cmd_buf, "enc read") == 0) {
        printf("Encoders: L=%u R=%u ticks\r\n",
               Sensors_LeftEncoderGet(), Sensors_RightEncoderGet());
    } else if (strcmp(cmd_buf, "enc reset") == 0) {
        Sensors_EncoderReset();
        printf("Encoders reset\r\n");
    } else if (strcmp(cmd_buf, "motor test") == 0) {
        cmd_motor_test();
    } else if (strcmp(cmd_buf, "motor load test") == 0) {
        cmd_motor_load_test();
    } else if (strcmp(cmd_buf, "feedback test") == 0) {
        cmd_feedback_test();
    } else if (strcmp(cmd_buf, "flywheel") == 0) {
        cmd_flywheel();
    } else if (strcmp(cmd_buf, "agitator") == 0) {
        cmd_agitator();
    } else if (strcmp(cmd_buf, "shooter") == 0) {
        cmd_shooter();
    } else if (strcmp(cmd_buf, "flywheel exp") == 0) {
        cmd_flywheel_exp();
    } else if (strncmp(cmd_buf, "shooter exp", 11) == 0) {
        cmd_shooter_exp((cmd_buf[11] == ' ') ? cmd_buf + 12 : NULL);
    } else if (strncmp(cmd_buf, "events ", 7) == 0) {
        cmd_events(cmd_buf + 7);
    } else if (strcmp(cmd_buf, "beacon scan") == 0) {
        cmd_beacon_scan();
    } else if (strcmp(cmd_buf, "beacon") == 0) {
        cmd_beacon();
    } else if (strcmp(cmd_buf, "beacon watch") == 0) {
        cmd_beacon_watch();
    } else if (strcmp(cmd_buf, "bno055") == 0) {
        cmd_bno055();
    } else if (strcmp(cmd_buf, "drive") == 0) {
        printf("Usage: drive fwd | drive rev | drive stop\r\n");
    } else if (strncmp(cmd_buf, "events", 6) == 0) {
        printf("Usage: events on | events off\r\n");
    } else {
        printf("Unknown: '%s'\r\n", cmd_buf);
    }
}

/*******************************************************************************
 * INDIVIDUAL COMMANDS
 *******************************************************************************/

/* Send a string char-by-char — PutChar blocks when TX buffer full,
 * so this can't overflow the UART no matter how many lines we print. */
static void help_line(const char *s) {
    printf("%s\r\n", s);
}

static void cmd_help(void) {
    printf("--- Drive ---\r\n");
    printf("  drive fwd | drive rev | drive stop\r\n");
    printf("  steer l | steer r\r\n");
    printf("  rotate <deg> | advance <ticks>\r\n");
    printf("  enc read | enc reset\r\n");
    printf("--- Sensors ---\r\n");
    printf("  tape | tape watch | prox | lidar\r\n");
    printf("  beacon | beacon watch | beacon scan\r\n");
    printf("  bno055\r\n");
    printf("--- Shooter ---\r\n");
    printf("  flywheel | agitator | shooter\r\n");
    printf("--- Tests ---\r\n");
    printf("  motor test | motor load test | feedback test\r\n");
    printf("  events on | events off\r\n");
}

static const char *tape_name(TapeSensor_t i) {
    static const char * const names[] = {"FL", "FC", "FR", "BL", "BR"};
    return (i < NUM_TAPE_SENSORS) ? names[i] : "?";
}

static void cmd_tape(void) {
    TapeSensor_t i;
    printf("TAPE STATE:\r\n");
    for (i = 0; i < NUM_TAPE_SENSORS; i++) {
        uint8_t state = Sensors_ReadTape(i);
        ES_Event e = {.EventType = (state == TAPE_ON_TAPE) ? TAPE_OFF : TAPE_ON,
                      .EventParam = i};
        ES_PostAll(e);
        printf("  %s = %d (%s)\r\n", tape_name(i), state,
               (state == TAPE_ON_TAPE) ? "no tape" : "TAPE");
    }
}

static void cmd_tape_poll(void) {
    if (live_tape_running) {
        ES_Timer_StopTimer(TAPE_LIVE_TIMER);
        live_tape_running = 0;
        printf("Tape poll stopped.\r\n");
        return;
    }
    live_tape_running = 1;
    last_tape_print = ES_Timer_GetTime();
    printf("Tape poll started (type any key to stop).\r\n");
    ES_Event e = {.EventType = ES_TIMEOUT, .EventParam = TAPE_LIVE_TIMER};
    RunTestService(e);
    ES_Timer_InitTimer(TAPE_LIVE_TIMER, TAPE_LIVE_PERIOD_MS);
}

static void cmd_prox(void) {
    printf("PROX: FL=%d FC=%d FR=%d BL=%d BK=%d\r\n",
           Sensors_ReadProx(PROX_FRONT_LEFT),
           Sensors_ReadProx(PROX_FRONT_CENTER),
           Sensors_ReadProx(PROX_FRONT_RIGHT),
           Sensors_ReadProx(PROX_BACK_LEFT),
           Sensors_ReadProx(PROX_BACK_RIGHT));
}

static void cmd_lidar(void) {
    uint32_t sum = 0;
    uint16_t samples[LIDAR_SAMPLES];
    uint8_t valid = 0;
    unsigned int s;
    for (s = 0; s < LIDAR_SAMPLES; s++) {
        LIDAR_Update();
        if (LIDAR_IsDataReady()) {
            samples[s] = LIDAR_GetDistance();
            sum += samples[s];
            valid++;
        } else {
            samples[s] = 0;
        }
    }
    printf("LIDAR: [%u %u %u %u %u] cm",
           samples[0], samples[1], samples[2], samples[3], samples[4]);
    if (valid > 0)
        printf("  avg: %u cm  strength: %u\r\n",
               (unsigned)(sum / valid), LIDAR_GetStrength());
    else
        printf("  no valid data\r\n");
}

static void cmd_drive(char *arg) { (void)arg; }

#define ROTATE_MIN 5

static void cmd_rotate(char *arg) {
    if (rotate_active) {
        printf("Rotate in progress (%+d deg)\r\n", (int)rotate_target);
        return;
    }
    int deg = atoi(arg);
    if (deg == 0 && arg[0] != '0') {
        printf("Usage: rotate <degrees>  (90, 180, -90, -180)\r\n");
        return;
    }
    if (Drivetrain_Rotate(deg) == ERROR) {
        printf("rotate: only 90 and 180 supported\r\n");
        return;
    }
    if (deg > 0) {   /* CW: left fwd, right rev */
        Drivetrain_LeftMtrSpeed(ROTATE_SPEED);
        Drivetrain_RightMtrSpeed(-ROTATE_SPEED);
    } else {         /* CCW: right fwd, left rev */
        Drivetrain_LeftMtrSpeed(-ROTATE_SPEED);
        Drivetrain_RightMtrSpeed(ROTATE_SPEED);
    }
    rotate_active = 1;
    rotate_target = deg;
    printf("Rotating %+d deg @ %d%%...\r\n", deg, ROTATE_SPEED);
}

static void cmd_advance(char *arg) {
    if (advance_active) {
        printf("Advance in progress (%+d ticks)\r\n", (int)advance_target);
        return;
    }
    int ticks = atoi(arg);
    if (ticks == 0 && arg[0] != '0') {
        printf("Usage: advance <ticks>  (positive=fwd, negative=rev)\r\n");
        return;
    }
    if (Drivetrain_Advance((int16_t)ticks) == ERROR) {
        printf("advance: 0 ticks not allowed\r\n");
        return;
    }
    if (ticks > 0) {
        Drivetrain_LeftMtrSpeed(ROTATE_SPEED);
        Drivetrain_RightMtrSpeed(ROTATE_SPEED);
    } else {
        Drivetrain_LeftMtrSpeed(-ROTATE_SPEED);
        Drivetrain_RightMtrSpeed(-ROTATE_SPEED);
    }
    advance_active = 1;
    advance_target = (int16_t)ticks;
    printf("Advancing %+d ticks @ %d%%...\r\n", ticks, ROTATE_SPEED);
}

static void cmd_motor_test(void) {
    printf("=== Motor Test ===\r\n");
    printf("-- Forward --\r\n");
    for (motor_sample_index = 0; motor_sample_index < num_speeds; motor_sample_index++) {
        printf("  %3d%%\r\n", speeds[motor_sample_index]);
        Drivetrain_LeftMtrSpeed(speeds[motor_sample_index]);
        Drivetrain_RightMtrSpeed(speeds[motor_sample_index]);
    }
    printf("-- Reverse --\r\n");
    for (motor_sample_index = 0; motor_sample_index < num_speeds; motor_sample_index++) {
        printf("  -%3d%%\r\n", speeds[motor_sample_index]);
        Drivetrain_LeftMtrSpeed(-speeds[motor_sample_index]);
        Drivetrain_RightMtrSpeed(-speeds[motor_sample_index]);
    }
    Drivetrain_LeftMtrSpeed(0);
    Drivetrain_RightMtrSpeed(0);
    printf("Motor test done.\r\n");
}

/*******************************************************************************
 * UTILITY / SHARED HELPERS
 *******************************************************************************/

static void print_prompt(void) {
    printf("> ");
}

static void cmd_events(char *arg) {
    if (strcmp(arg, "on") == 0) {
        events_enabled = 1;
        printf("Events enabled\r\n");
    } else if (strcmp(arg, "off") == 0) {
        events_enabled = 0;
        printf("Events disabled\r\n");
    } else {
        printf("Usage: events on | events off\r\n");
    }
}

static void test_print_segment(const char *suffix) {
    printf("  L=%-4u R=%-4u%s\r\n",
           Sensors_LeftEncoderGet(), Sensors_RightEncoderGet(), suffix);
}

/* Sensor event helpers — only post when events_enabled */
static void post_tape_on(TapeSensor_t s) {
    if (!events_enabled) return;
    ES_Event e = {.EventType = TAPE_ON, .EventParam = (uint16_t)s};
    ES_PostAll(e);
}
static void post_tape_off(TapeSensor_t s) {
    if (!events_enabled) return;
    ES_Event e = {.EventType = TAPE_OFF, .EventParam = (uint16_t)s};
    ES_PostAll(e);
}
static void post_prox_on(ProxSensor_t s) {
    if (!events_enabled) return;
    ES_Event e = {.EventType = PROX_TRIGGERED, .EventParam = (uint16_t)s};
    ES_PostAll(e);
}
static void post_prox_off(ProxSensor_t s) {
    if (!events_enabled) return;
    ES_Event e = {.EventType = PROX_CLEARED, .EventParam = (uint16_t)s};
    ES_PostAll(e);
}

/*******************************************************************************
 * BLOCKING ROTATION HELPERS
 * Used internally; cmd_rotate uses the non-blocking ES path instead.
 *******************************************************************************/

static int test_rotation_simple(int deg, signed char speed) {
    uint16_t target = (uint16_t)((uint32_t)(deg < 0 ? -deg : deg)
                                  * ROTATE_TICKS_NUM / ROTATE_TICKS_DEN);
    if (Drivetrain_Rotate(deg) == ERROR) {
        printf("test_rotation: angle unsupported\r\n");
        return 1;
    }
    signed char lspd = (deg > 0) ?  speed : (signed char)-(speed);
    signed char rspd = (deg > 0) ? (signed char)-(speed) :  speed;
    Drivetrain_LeftMtrSpeed(lspd);
    Drivetrain_RightMtrSpeed(rspd);
    unsigned long tmout = 0;
    while (tmout < ROTATE_TIMEOUT) {
        Sensors_EncoderUpdate();
        if (Sensors_LeftEncoderGet()  >= target ||
            Sensors_RightEncoderGet() >= target) break;
        tmout++;
    }
    Drivetrain_LeftMtrSpeed(0);
    Drivetrain_RightMtrSpeed(0);
    printf("Rotate %+d: L=%u R=%u  %s\r\n",
           deg, Sensors_LeftEncoderGet(), Sensors_RightEncoderGet(),
           (tmout >= ROTATE_TIMEOUT) ? "[TIMEOUT]" : "[OK]");
    return (tmout >= ROTATE_TIMEOUT) ? 1 : 0;
}

static int test_rotation(int deg, signed char speed) {
    return test_rotation_simple(deg, speed);
}

/*******************************************************************************
 * SHOOTER / FLYWHEEL TESTS
 * Blocking: use TIMERS hardware timer (TEST_HW_TIMER=15) so we don't busy-spin.
 *******************************************************************************/

static void cmd_flywheel(void) {
    printf("Flywheel: spinning up @ 100%% (3 s)...\r\n");
    Shooter_SetFlywheelSpeed(100);
    TIMERS_InitTimer(TEST_HW_TIMER, 3000);
    while (TIMERS_IsTimerExpired(TEST_HW_TIMER) != TIMER_EXPIRED) {}
    TIMERS_ClearTimerExpired(TEST_HW_TIMER);
    printf("Flywheel: dropping to 50%% (10 s)...\r\n");
    Shooter_SetFlywheelSpeed(50);
    TIMERS_InitTimer(TEST_HW_TIMER, 10000);
    while (TIMERS_IsTimerExpired(TEST_HW_TIMER) != TIMER_EXPIRED) {}
    TIMERS_ClearTimerExpired(TEST_HW_TIMER);
    Shooter_SetFlywheelSpeed(0);
    printf("-- Done --\r\n");
}

static void cmd_agitator(void) {
    printf("Agitator: running @ 20%% for 15 s...\r\n");
    Shooter_SetAgitatorSpeed(20);
    TIMERS_InitTimer(TEST_HW_TIMER, 15000);
    while (TIMERS_IsTimerExpired(TEST_HW_TIMER) != TIMER_EXPIRED) {}
    TIMERS_ClearTimerExpired(TEST_HW_TIMER);
    Shooter_SetAgitatorSpeed(0);
    printf("Agitator stopped.\r\n");
}

/* Full shooting sequence: spinup → settle → 3 agitator pulses */
static void cmd_shooter(void) {
    printf("Shooter: spin up 100%% (2 s)...\r\n");
    Shooter_SetFlywheelSpeed(100);
    TIMERS_InitTimer(TEST_HW_TIMER, 2000);
    while (TIMERS_IsTimerExpired(TEST_HW_TIMER) != TIMER_EXPIRED) {}
    TIMERS_ClearTimerExpired(TEST_HW_TIMER);

    printf("Shooter: flywheel 50%%, 3 agitator pulses...\r\n");
    Shooter_SetFlywheelSpeed(50);
    unsigned char p;
    for (p = 0; p < 3; p++) {
        printf("  pulse %u\r\n", (unsigned)p + 1);
        Shooter_SetAgitatorSpeed(20);
        TIMERS_InitTimer(TEST_HW_TIMER, 450);
        while (TIMERS_IsTimerExpired(TEST_HW_TIMER) != TIMER_EXPIRED) {}
        TIMERS_ClearTimerExpired(TEST_HW_TIMER);
        Shooter_SetAgitatorSpeed(0);
        TIMERS_InitTimer(TEST_HW_TIMER, 3000);
        while (TIMERS_IsTimerExpired(TEST_HW_TIMER) != TIMER_EXPIRED) {}
        TIMERS_ClearTimerExpired(TEST_HW_TIMER);
    }
    Shooter_SetFlywheelSpeed(0);
    printf("-- Done --\r\n");
}

/* Flywheel ramp test: step 20%→100% in 10% increments, 1 s each */
static void cmd_flywheel_exp(void) {
    printf("Flywheel exp: sweeping 20%%→100%% (1 s/step)...\r\n");
    signed char fw;
    for (fw = 20; fw <= 100; fw = (signed char)(fw + 10)) {
        printf("  %d%%\r\n", (int)fw);
        Shooter_SetFlywheelSpeed(fw);
        TIMERS_InitTimer(TEST_HW_TIMER, 1000);
        while (TIMERS_IsTimerExpired(TEST_HW_TIMER) != TIMER_EXPIRED) {}
        TIMERS_ClearTimerExpired(TEST_HW_TIMER);
    }
    Shooter_SetFlywheelSpeed(0);
    printf("-- Done --\r\n");
}

/* Shooter exp: optional flywheel PWM arg, 5 pulses matching AttackSubHSM timing */
static void cmd_shooter_exp(char *arg) {
    signed char fw_pwm = 50;
    if (arg != NULL && arg[0] != '\0') {
        int v = atoi(arg);
        if (v >= 1 && v <= 100) fw_pwm = (signed char)v;
        else printf("PWM out of range (1-100), using 50%%\r\n");
    }
    printf("Shooter exp: flywheel spinup 80%% (2 s) then %d%%, 5 pulses...\r\n",
           (int)fw_pwm);
    Shooter_SetFlywheelSpeed(80);
    TIMERS_InitTimer(TEST_HW_TIMER, 2000);
    while (TIMERS_IsTimerExpired(TEST_HW_TIMER) != TIMER_EXPIRED) {}
    TIMERS_ClearTimerExpired(TEST_HW_TIMER);

    Shooter_SetFlywheelSpeed(fw_pwm);
    TIMERS_InitTimer(TEST_HW_TIMER, 3000); /* settle at shoot speed */
    while (TIMERS_IsTimerExpired(TEST_HW_TIMER) != TIMER_EXPIRED) {}
    TIMERS_ClearTimerExpired(TEST_HW_TIMER);

    unsigned char p;
    for (p = 0; p < 5; p++) {
        printf("  pulse %u/5\r\n", (unsigned)p + 1);
        Shooter_SetAgitatorSpeed(20);
        TIMERS_InitTimer(TEST_HW_TIMER, 450);
        while (TIMERS_IsTimerExpired(TEST_HW_TIMER) != TIMER_EXPIRED) {}
        TIMERS_ClearTimerExpired(TEST_HW_TIMER);
        Shooter_SetAgitatorSpeed(0);
        TIMERS_InitTimer(TEST_HW_TIMER, 3000);
        while (TIMERS_IsTimerExpired(TEST_HW_TIMER) != TIMER_EXPIRED) {}
        TIMERS_ClearTimerExpired(TEST_HW_TIMER);
    }
    Shooter_SetFlywheelSpeed(0);
    printf("-- Done --\r\n");
}

/*******************************************************************************
 * MOTOR LOAD TEST  (non-blocking — uses TEST_SETTLING state in RunTestService)
 *
 * Sequence: straight FWD/REV at each speed, then CW/CCW turns at each speed.
 * Each segment runs blocking via load_run_segment(), then a 1 s ES settle timer
 * fires test_advance() for the next segment.
 *******************************************************************************/

static void test_setup_segment(void) {
    if (ts_section == 0) {
        ts_ldir = (ts_dir == 0) ? +1 : -1;
        ts_rdir = (ts_dir == 0) ? +1 : -1;
        snprintf(ts_label, sizeof(ts_label), "%s %3d%%",
                 (ts_dir == 0) ? "FWD" : "REV", (int)load_speeds[ts_spd_idx]);
    } else {
        ts_ldir = (ts_dir == 0) ? +1 : -1;
        ts_rdir = (ts_dir == 0) ? -1 : +1;
        snprintf(ts_label, sizeof(ts_label), "%s %3d%%",
                 (ts_dir == 0) ? " CW" : "CCW", (int)load_speeds[ts_spd_idx]);
    }
}

/* Advance to the next segment. Returns 1 if a segment was set up, 0 if done. */
static uint8_t test_advance(void) {
    ts_dir++;
    if (ts_dir > 1) {
        ts_dir = 0;
        ts_spd_idx++;
        if (ts_spd_idx >= load_num_speeds) {
            ts_spd_idx = 0;
            ts_section++;
            if (ts_section > 1) return 0;
        }
    }
    test_setup_segment();
    return 1;
}

/* Run one segment blocking: drive at lspd/rspd for LOAD_TEST_ITERS ticks,
 * stall-detect, brake, print L/R encoder counts + diff. */
static int load_run_segment(const char *label, signed char lspd, signed char rspd) {
    uint32_t     iters     = 0;
    uint32_t     no_change = 0;
    unsigned int last_l    = 0, last_r = 0;

    Sensors_EncoderReset();
    Drivetrain_LeftMtrSpeed(lspd);
    Drivetrain_RightMtrSpeed(rspd);

    for (iters = 0; iters < LOAD_TEST_ITERS; iters++) {
        Sensors_EncoderUpdate();
        unsigned int lt = Sensors_LeftEncoderGet();
        unsigned int rt = Sensors_RightEncoderGet();
        if (lt == last_l && rt == last_r) {
            if (++no_change >= LOAD_STALL_ITERS) {
                Drivetrain_LeftMtrSpeed(0);
                Drivetrain_RightMtrSpeed(0);
                printf("  %-14s  %-7u  %-7u  %+d  [STALL]\r\n",
                       label, lt, rt, (int)lt - (int)rt);
                return 1;
            }
        } else {
            no_change = 0;
            last_l    = lt;
            last_r    = rt;
        }
    }

    Drivetrain_LeftMtrSpeed(0);
    Drivetrain_RightMtrSpeed(0);
    Drivetrain_Brake();
    { volatile uint32_t d; for (d = 0; d < BRAKE_ITERS;       d++) asm("nop"); }
    { volatile uint32_t d; for (d = 0; d < LOAD_TEST_SETTLE;  d++) asm("nop"); }

    unsigned int lt = Sensors_LeftEncoderGet();
    unsigned int rt = Sensors_RightEncoderGet();
    printf("  %-14s  %-7u  %-7u  %+d\r\n", label, lt, rt, (int)lt - (int)rt);
    return 0;
}

static void cmd_motor_load_test(void) {
    ts_is_fb   = 0;
    ts_section = 0;
    ts_spd_idx = 0;
    ts_dir     = 0;
    test_setup_segment();
    printf("=== Motor Load Test ===\r\n");
    printf("  %-14s  %-7s  %-7s  Diff\r\n", "Segment", "L-ticks", "R-ticks");
    printf("------------------------------------------\r\n");
    signed char spd = load_speeds[ts_spd_idx];
    load_run_segment(ts_label, ts_ldir * spd, ts_rdir * spd);
    ES_Timer_InitTimer(SETTLE_TIMER_ID, SETTLE_MS);
    CurrentState = TEST_SETTLING;
}

/*******************************************************************************
 * FEEDBACK TEST  (non-blocking — CheckEncoders drives motors, ENCODER_EVENT fires)
 *
 * Same segment sequence as motor load test but uses InitEncoders/CheckEncoders
 * so the framework syncs left/right motors automatically.
 *******************************************************************************/

static void test_start_fb_segment(void) {
    uint16_t ticks = (ts_section == 0) ? FB_TARGET_TICKS : FB_TURN_TICKS;
    InitEncoders(ticks, ts_ldir, ts_rdir);
    Drivetrain_LeftMtrSpeed(ts_ldir * FB_BASE_SPEED);
    Drivetrain_RightMtrSpeed(ts_rdir * FB_BASE_SPEED);
    ES_Timer_InitTimer(FB_TIMEOUT_TIMER_ID, FB_TIMEOUT_MS);
}

static void cmd_feedback_test(void) {
    ts_is_fb   = 1;
    ts_section = 0;
    ts_spd_idx = 0;
    ts_dir     = 0;
    test_setup_segment();
    printf("=== Feedback Test (%u ticks straight / %u ticks turn @ %d%%) ===\r\n",
           FB_TARGET_TICKS, FB_TURN_TICKS, FB_BASE_SPEED);
    printf("  %-14s  %-7s  %-7s  Diff\r\n", "Segment", "L-ticks", "R-ticks");
    printf("------------------------------------------\r\n");
    test_start_fb_segment();
    CurrentState = TEST_SEGMENT;
}

/*******************************************************************************
 * BEACON DETECTOR TESTS
 *******************************************************************************/
#ifndef BEACON_WEAK_MIN_DIST_CM
#define BEACON_WEAK_MIN_DIST_CM 30
#endif
extern uint16_t Sensors_ReadBeaconADValue(void);

/* beacon — single snapshot: ADC peak, state, lidar distance, gate verdict */
static void cmd_beacon(void) {
    LIDAR_Update();
    uint16_t dist    = LIDAR_GetDistance();
    uint16_t adVal   = Sensors_ReadBeaconADValue();
    int8_t   state   = Sensors_ReadBeaconDetector();

    printf("=== Beacon Snapshot ===\r\n");
    printf("  ADC peak  : %u  (detect>=%u  rail>=%u)\r\n",
           adVal, BEACON_DETECT_THRESHOLD, BEACON_RAIL_THRESHOLD);
    printf("  State     : %s\r\n", state == BEACON_DETECTED ? "DETECTED" : "not detected");
    printf("  LiDAR     : %u cm\r\n", dist);

    if (adVal >= BEACON_DETECT_THRESHOLD && adVal < BEACON_RAIL_THRESHOLD) {
        printf("  Gate      : weak signal — %s (%u cm, need >=%d)\r\n",
               dist >= BEACON_WEAK_MIN_DIST_CM ? "PASS" : "BLOCKED",
               dist, BEACON_WEAK_MIN_DIST_CM);
    } else if (adVal >= BEACON_RAIL_THRESHOLD) {
        printf("  Gate      : railing — always accepted\r\n");
    } else {
        printf("  Gate      : below detect threshold\r\n");
    }
}

/* beacon watch — live poll: prints a row on every state change or every 5
 * windows as a heartbeat. Runs until reset. */
static void cmd_beacon_watch(void) {
    printf("=== Beacon Watch (continuous) — reset to stop ===\r\n");
    printf("  %-6s  %-12s  %-8s  %s\r\n", "ADC", "STATE", "LIDAR", "GATE");

    int8_t  lastState = -1;
    uint8_t windows   = 0;

    while (1) {
        int8_t   state = Sensors_ReadBeaconDetector();
        uint16_t adVal = Sensors_ReadBeaconADValue();
        LIDAR_Update();
        uint16_t dist  = LIDAR_GetDistance();

        /* print every state change, or every 5 windows as a heartbeat */
        if (state != lastState || (windows % 5) == 0) {
            const char *gate;
            if (adVal >= BEACON_RAIL_THRESHOLD)
                gate = "rail";
            else if (adVal >= BEACON_DETECT_THRESHOLD)
                gate = dist >= BEACON_WEAK_MIN_DIST_CM ? "weak-PASS" : "weak-BLOCK";
            else
                gate = "below";

            printf("  %-6u  %-12s  %-6u cm  %s\r\n",
                   adVal,
                   state == BEACON_DETECTED ? "DETECTED" : "not detected",
                   dist, gate);
            lastState = state;
        }
        windows++;
    }
}

/* beacon scan — spin CW until beacon detected, then stop */
static void cmd_beacon_scan(void) {
    printf("Scanning CW for beacon...\r\n");
    Drivetrain_LeftMtrSpeed(ROTATE_SPEED);
    Drivetrain_RightMtrSpeed(-ROTATE_SPEED);
    uint32_t iters = 0;
    while (Sensors_ReadBeaconDetector() != BEACON_DETECTED) {
        if (++iters > 6000000UL) {
            Drivetrain_LeftMtrSpeed(0);
            Drivetrain_RightMtrSpeed(0);
            printf("Scan timeout — beacon not found.\r\n");
            return;
        }
    }
    Drivetrain_LeftMtrSpeed(0);
    Drivetrain_RightMtrSpeed(0);
    LIDAR_Update();
    printf("Beacon found!  ADC=%u  LiDAR=%u cm\r\n",
           Sensors_ReadBeaconADValue(), LIDAR_GetDistance());
}

/*******************************************************************************
 * BNO055 IMU TEST
 *
 * Initializes I2C1 and the BNO055 in IMU mode (gyro + accel, no magnetometer),
 * then streams 30 heading readings at ~200 ms intervals (~6 seconds total).
 *
 * Expected output:
 *   BNO055 detected (chip ID = 0xA0) -- IMU mode active
 *   n    raw       deg
 *    1   1440      90.0    <- facing 90 degrees from starting orientation
 *    2   1441      90.0
 *   ...
 *
 * If heading stays near 0 and doesn't change when you rotate the sensor,
 * the IMU is working but not yet fully calibrated -- this is normal for IMU
 * mode; gyro zeroing takes a moment while stationary.
 *
 * If you see "READ ERROR" on every line, the BNO055 is not communicating:
 *   - Recheck SDA -> PORT Y pin 8, SCL -> PORT Y pin 6
 *   - Verify 3.3V VDD, GND, PS0=GND, PS1=GND, ADR=GND
 *   - Confirm pull-up resistors are present (4.7 kOhm to 3.3V on SDA+SCL)
 ******************************************************************************/

static void cmd_bno055(void)
{
    printf("=== BNO055 IMU Test ===\r\n");
    printf("SDA=Y8(RD9)  SCL=Y6(RD10)\r\n\r\n");

    /* Step 1: configure bit-bang I2C pins */
    printf("[1] I2C init (bit-bang)... ");
    BNO055_I2C_Init();
    printf("done\r\n");

    /* Step 2: GPIO sanity — verify pins are actually working before I2C */
    printf("[2] GPIO check:\r\n");
    uint8_t gpio[4];
    BNO055_GPIO_Test(gpio);
    printf("    SDA idle          = %d  (expect 1 = pull-up OK)\r\n", gpio[0]);
    printf("    SDA with SCL low  = %d  (expect 1)\r\n",              gpio[1]);
    printf("    SDA driven low    = %d  (expect 0)\r\n",              gpio[2]);
    printf("    SCL as input      = %d  (expect 1 = SCL wire connected)\r\n", gpio[3]);

    if (gpio[0] != 1) {
        printf("FAIL: SDA stuck low at idle.\r\n");
        printf("  -> Check pull-up on SDA. Check BNO055 not holding SDA low.\r\n");
        return;
    }
    if (gpio[2] != 0) {
        printf("FAIL: could not drive SDA low.\r\n");
        printf("  -> Y8 pin may not be output-capable or is disconnected.\r\n");
        return;
    }
    if (gpio[3] != 1) {
        printf("FAIL: SCL wire not connected to BNO055.\r\n");
        printf("  -> The Y6 wire is broken or plugged into the wrong header pin.\r\n");
        printf("  -> SDA works but SCL is open -- BNO055 never sees a clock.\r\n");
        return;
    }
    printf("    GPIO OK\r\n");

    /* Step 3: scan both possible BNO055 addresses */
    printf("[3] Scanning bus:\r\n");
    int8_t ack28 = BNO055_I2C_Ping(0x28);
    int8_t ack29 = BNO055_I2C_Ping(0x29);
    printf("    0x28 (ADR=GND): %s\r\n", ack28 == SUCCESS ? "ACK  <--" : "NACK");
    printf("    0x29 (ADR=VDD): %s\r\n", ack29 == SUCCESS ? "ACK  <--" : "NACK");

    if (ack28 != SUCCESS && ack29 != SUCCESS) {
        printf("FAIL: NACK on both addresses. Running verbose scan...\r\n");
        uint8_t mn28, mn29;
        BNO055_I2C_PingVerbose(0x28, &mn28);
        BNO055_I2C_PingVerbose(0x29, &mn29);
        printf("  0x28 ACK window min SDA = %d\r\n", mn28);
        printf("  0x29 ACK window min SDA = %d\r\n", mn29);
        if (mn28 == 0 || mn29 == 0) {
            printf("  -> Device IS briefly pulling SDA low.\r\n");
            printf("     Timing issue — try increasing BB_HALF_PERIOD in BNO055.c\r\n");
        } else {
            printf("  -> SDA never went low. Device not responding at all.\r\n");
            printf("     Check: fresh wires, RST tied to 3.3V, chip not defective.\r\n");
        }
        return;
    }

    if (ack28 != SUCCESS && ack29 == SUCCESS) {
        printf("NOTE: device at 0x29 -- ADR pin is HIGH, not GND.\r\n");
        printf("      Code expects 0x28. Tie ADR to GND and retry.\r\n");
        return;
    }

    /* Step 4: read chip ID raw */
    printf("[4] Reading chip ID... ");
    uint8_t chip_id = 0;
    int8_t rd = BNO055_ReadReg(BNO055_REG_CHIP_ID, &chip_id);
    if (rd != SUCCESS) {
        printf("read ERROR (I2C fail after ACK)\r\n");
        return;
    }
    printf("0x%02X %s\r\n", chip_id, chip_id == 0xA0 ? "(OK)" : "(WRONG -- expect 0xA0)");
    if (chip_id != 0xA0) return;

    /* Step 5: full init + stream */
    printf("[5] Setting IMU mode...\r\n");
    if (BNO055_Init() != SUCCESS) {
        printf("ERROR: mode switch failed.\r\n");
        return;
    }

    /* Read chip ID to confirm communication is live */
    uint8_t cid = 0;
    BNO055_ReadReg(BNO055_REG_CHIP_ID, &cid);
    printf("BNO055 detected  chip_id=0x%02X  (expect 0xA0)\r\n", (unsigned)cid);
    printf("IMU mode active (gyro + accel, no magnetometer)\r\n");
    printf("Heading is relative to orientation at init time.\r\n\r\n");
    printf("  %-3s  %-8s  %-10s  %s\r\n", "n", "raw", "heading", "gyro-Z raw");
    printf("  ---  --------  ----------  ----------\r\n");

    uint8_t i;
    for (i = 0; i < 30; i++) {
        int16_t hdg_raw  = BNO055_GetHeadingRaw();
        int16_t gyro_raw = BNO055_GetGyroZRaw();

        if (hdg_raw < 0) {
            printf("  %2u   READ ERROR\r\n", (unsigned)(i + 1));
        } else {
            uint16_t deg_int  = (uint16_t)((uint16_t)hdg_raw / 16U);
            uint16_t deg_frac = (uint16_t)(((uint16_t)hdg_raw & 0x0FU) * 10U / 16U);
            printf("  %2u   %-8d  %3u.%u deg     %d\r\n",
                   (unsigned)(i + 1), (int)hdg_raw,
                   (unsigned)deg_int, (unsigned)deg_frac,
                   (int)gyro_raw);
        }

        /* ~200 ms delay (spin loop at 80 MHz, ~5 cycles/iter) */
        { volatile uint32_t d; for (d = 0; d < 3200000UL; d++) asm("nop"); }
    }

    printf("\r\n-- Done --\r\n");
    printf("If heading changes when you rotate the sensor, BNO055 is working.\r\n");
}

#endif /* TEST_FRAMEWORK */