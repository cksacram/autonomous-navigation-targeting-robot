/**
 * @File tests.h
 *
 * @Brief Public interface for the ES test harness service (tests.c).
 */

#ifndef TESTS_H
#define TESTS_H

#include <stdint.h>
#include "ES_Configure.h"
#include "ES_Framework.h"

/**
 * @Function InitTestService(uint8_t Priority)
 * @param Priority — ES service priority (lower = higher priority)
 * @return TRUE if init succeeded, FALSE otherwise
 * @brief  Initializes the test service: hardware init, banner, framework start.
 */
uint8_t InitTestService(uint8_t Priority);

/**
 * @Function PostTestService(ES_Event ThisEvent)
 * @param ThisEvent — event to post
 * @return TRUE if the event was posted to the queue, FALSE if the queue was full
 * @brief  Posts an event to the test service's queue.
 */
uint8_t PostTestService(ES_Event ThisEvent);

/**
 * @Function RunTestService(ES_Event ThisEvent)
 * @param ThisEvent — event to process
 * @return ES_Event — pass-through event (currently returns ES_NO_EVENT)
 * @brief  Main service loop. Handles serial commands and drives tests.
 */
ES_Event RunTestService(ES_Event ThisEvent);

#endif /* TESTS_H */