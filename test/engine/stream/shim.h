/* The host has no cache to invalidate (its inline function has ARM instructions). */
#include "stm32f7xx_hal.h"
#define SCB_InvalidateDCache_by_Addr(address, size) ((void)(address), (void)(size))
