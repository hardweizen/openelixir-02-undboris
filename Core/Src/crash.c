/*
 * crash.c
 *
 * What happens when the firmware crashes (CPU fault): silence and a message. Without this the
 * DMA repeated the last audio blocks until the LXR was switched off.
 *
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include "main.h"
#include <string.h>
#include "lcd.h"
#include "Soundengine/AudioCodecManager.h"

extern uint32_t _dtcm_stack;

static void crash_hex(char* out, uint32_t value, uint8_t digits)
{
	while(digits)
	{
		out[--digits] = "0123456789ABCDEF"[value & 0xf];
		value >>= 4;
	}
}

//frame: the registers the CPU saved (r0-r3, r12, lr, pc, xpsr), 0 if the stack pointer was invalid
__attribute__((used, noreturn)) void crash_show(const uint32_t* frame)
{
	//silence first: the DMA keeps playing these buffers, nothing refills them any more
	memset(dma_buffer, 0, sizeof(dma_buffer));
	memset(dma_buffer2, 0, sizeof(dma_buffer2));
	__DSB();

	//address of the instruction and kind of the fault (CFSR, its highest bit is 25)
	char where[17] = "-------- .......";
	if(frame)
		crash_hex(where, frame[6], 8);
	crash_hex(&where[9], SCB->CFSR, 7);

	//the display may have been in the middle of a character: start it again
	lcd_init();
	lcd_setcursor(0, 1);
	lcd_string("Crash! Restart  ");
	lcd_setcursor(0, 2);
	lcd_string(where);
	while(1);
}

//The stack pointer itself can be what went wrong: then start with a new stack.
#define CRASH_HANDLER(name) \
__attribute__((naked)) void name(void) \
{ \
	__asm volatile( \
		"cpsid i              \n" \
		"mrs   r0, msp        \n" \
		"ldr   r1, =_dtcm_stack \n" \
		"sub   r2, r1, #0x1f000 \n"	/* 4 KB above the start of the DTCM */ \
		"cmp   r0, r2         \n" \
		"blo   1f             \n" \
		"sub   r2, r1, #32    \n" \
		"cmp   r0, r2         \n" \
		"bls   2f             \n" \
		"1: movs r0, #0       \n" \
		"mov   sp, r1         \n" \
		"2: b  crash_show     \n" \
		".ltorg               \n"); \
}

CRASH_HANDLER(HardFault_Handler)
CRASH_HANDLER(MemManage_Handler)
CRASH_HANDLER(BusFault_Handler)
CRASH_HANDLER(UsageFault_Handler)
