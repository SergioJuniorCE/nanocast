#ifndef _ASSERT_H_
#define _ASSERT_H_
void abort(void) __attribute__((noreturn));
#ifdef NDEBUG
#define assert(e) ((void)0)
#else
#define assert(e) ((void)((e) ? 0 : (abort(), 0)))
#endif
#endif
