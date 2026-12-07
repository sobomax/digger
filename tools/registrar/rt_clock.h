/* Digger Reloaded
   Copyright (c) Maksym Sobolyev <sobomax@sippysoft.com> */

#ifndef RT_CLOCK_H
#define RT_CLOCK_H

#include <stdint.h>

/*
 * The time netsim_sip goes by in the registrar tools: netsim_monotonic_ns()
 * is linked to __wrap_netsim_monotonic_ns() (-Wl,--wrap), which returns
 * this clock, moved only by the tools. All of netsim_sip's times (the
 * now_ms its packets are handled at, netsim_sip_run()'s, digger_log's)
 * come from it.
 */
#define RT_CLOCK_START_MS 1000000ULL

void rt_clock_reset(void);
void rt_clock_advance_ms(uint64_t ms);
uint64_t rt_clock_ms(void);

#endif
