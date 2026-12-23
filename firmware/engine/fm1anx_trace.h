#ifndef FM1ANX_TRACE_H
#define FM1ANX_TRACE_H
/* Offline, single-instance probes. No counters or calls in device builds. */
#ifdef FM1ANX_FX_TRACE
enum { PRE_TRIM, INPUT, BUS, VARIATION, LOW_EQ, MID_EQ, EQ, DELAY, REVERB, SUM, OUTPUT, TAPS };
void trace_pair(int tap, float l, float r);
void trace_begin(const void *fx);
void trace_store(const void *line, float scaled);
#else
#define trace_pair(tap,l,r) ((void)0)
#define trace_begin(fx) ((void)0)
#define trace_store(line,scaled) ((void)0)
#endif
#endif
