/*
 * File:   MissionHSM.h
 *
 * Mission top-level Hierarchical State Machine.
 * Owns the sequence: INIT → DRIVE_TO_TAPE → ALIGN → TURN_TO_FOLLOW →
 * FOLLOW_FRONT_TAPE → TURN_CORNER → FOLLOW_SIDE_TAPE → ARRIVED_ISZ
 *
 * Sub-HSMs: AlignSubHSM, FollowSubHSM
 * Receives events from: SensorEventChecker (tape/prox/lidar), timer services,
 *                       turn completion (ENCODER_THRESHOLD), corner (CORNER_DETECTED)
 *
 * NO BLOCKING CODE — all waits are event-driven via ES timers or encoder thresholds.
 */

#ifndef MISSION_HSM_H
#define MISSION_HSM_H


/*******************************************************************************
 * PUBLIC #INCLUDES
 ******************************************************************************/

#include "ES_Configure.h"
#include "ES_Framework.h"


/*******************************************************************************
 * PUBLIC #DEFINES
 ******************************************************************************/

/* Mission speed constants */
#define DRIVE_SPEED      60
#define DRIVE_SLOW       55
#define ROTATE_SPEED     60

/* Obstacle avoidance — mirrored from mission.c for reference during migration */
#define OBSTACLE_LIDAR_CM      10
#define AVOID_DRIVE_SPEED     100   /* full speed for 75cm obstacle pass */
#define AVOID_DRIVE_CM         75
#define AVOID_DRIVE_MS         5000
#define AVOID_CLEAR_TIMEOUT_MS 3000

/* Align */
#define ALIGN_MAX_ATTEMPTS    5
#define ALIGN_TURN_MS         500
#define ALIGN_TIMEOUT_MS      3000

/* Lost tape */
#define LOST_TAPE_MS          150
#define LOST_TAPE_STOP_MS     1000

/* Corner detection */
#define CORNER_HOLD_MS        100


/*******************************************************************************
 * PUBLIC TYPEDEFS
 ******************************************************************************/

typedef enum {
    InitMissionState,
    DRIVE_TO_TAPE,
    SQUARE_TO_TAPE,
    ALIGN,
    TURN_TO_FOLLOW,
    FOLLOW_FRONT_TAPE,
    TURN_CORNER,
    FOLLOW_SIDE_TAPE,
    ARRIVED_ISZ,
} MissionState_t;


#endif /* MISSION_HSM_H */