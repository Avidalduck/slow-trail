#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef uint64_t u64;
typedef struct TestThread *Thread;
#define SYSCLOCK_ARM11 268123480
Thread threadCreate(void (*fn)(void *), void *arg, size_t stack, int priority, int core, bool detached);
int threadJoin(Thread thread, u64 timeout);
void threadFree(Thread thread);
u64 svcGetSystemTick(void);
int GSPGPU_InvalidateDataCache(const void *address, uint32_t size);
