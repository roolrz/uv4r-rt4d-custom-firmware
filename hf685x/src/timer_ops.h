#ifndef FM100_TIMER_OPS_H
#define FM100_TIMER_OPS_H

/* timer_control (0xa1c48). GET_PERIOD returns the configured interval,
 * even when only part of the interval remains before expiry. */
#define TIMER_SET_PERIOD    0
#define TIMER_GET_PERIOD    1
#define TIMER_GET_REMAINING 2
#define TIMER_RUN_ONCE      3
#define TIMER_RUN_PERIODIC  4

#endif
