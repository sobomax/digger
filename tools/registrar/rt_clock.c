/* Digger Reloaded
   Copyright (c) Maksym Sobolyev <sobomax@sippysoft.com> */

#include "rt_clock.h"

static uint64_t rt_now_ms = RT_CLOCK_START_MS;

uint64_t __wrap_netsim_monotonic_ns(void);

uint64_t
__wrap_netsim_monotonic_ns(void)
{

  return (rt_now_ms * 1000000ULL);
}

void
rt_clock_reset(void)
{

  rt_now_ms = RT_CLOCK_START_MS;
}

void
rt_clock_advance_ms(uint64_t ms)
{

  rt_now_ms += ms;
}

uint64_t
rt_clock_ms(void)
{

  return (rt_now_ms);
}
