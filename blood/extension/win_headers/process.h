#ifndef _PROCESS_H_
#define _PROCESS_H_
#include <stddef.h>
#include <stdint.h>
uintptr_t _beginthread(void (__cdecl *start)(void *), unsigned stack_size, void *arg);
void _endthread(void);
#endif
