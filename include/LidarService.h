/*
 * File:   LidarService.h
 *
 * LiDAR service stub — See LidarService.c for details.
 */

#ifndef LIDAR_SERVICE_H
#define LIDAR_SERVICE_H

#include <BOARD.h>
#include <ES_Configure.h>

uint8_t InitLidarService(uint8_t Priority);
uint8_t PostLidarService(ES_Event ThisEvent);
ES_Event RunLidarService(ES_Event ThisEvent);

#endif /* LIDAR_SERVICE_H */