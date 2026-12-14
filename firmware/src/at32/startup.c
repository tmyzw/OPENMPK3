/* OPENMPK3 — startup for the AT32F415RBT7 variant (PID 0x1049), running at 0x0800A000 behind
 * Akai's 40 KiB bootloader area (0x0000-0x9FFF: bootloader + staged copy).
 *
 * Cortex-M4 has VTOR, so the vector table stays in flash and only SCB->VTOR must be set. The
 * bootloader jumps here without reloading MSP (its stack lives inside our RAM), so load our own
 * stack pointer first. */
#include <stdint.h>
#include <string.h>
#include "mcu.h"

extern uint32_t _sidata, _sdata, _edata, _sbss, _ebss, _estack;
int main(void);

void Default_Handler(void) { for (;;) { } }
#define WEAK __attribute__((weak, alias("Default_Handler")))
void Reset_Handler(void);
WEAK void NMI_Handler(void);
WEAK void HardFault_Handler(void);
WEAK void SVC_Handler(void);
WEAK void PendSV_Handler(void);
WEAK void SysTick_Handler(void);
WEAK void TMR3_GLOBAL_IRQHandler(void);
WEAK void OTGFS1_IRQHandler(void);
WEAK void FLASH_IRQHandler(void);

/* 16 Cortex-M4 system vectors + 76 AT32F415 interrupt vectors.
 * Only the vectors this firmware enables are routed; anything else would be a spurious entry. */
__attribute__((section(".isr_vector"), used))
void (*const vectors[92])(void) = {
    [0]  = (void (*)(void))&_estack,
    [1]  = Reset_Handler,
    [2]  = NMI_Handler,
    [3]  = HardFault_Handler,
    [11] = SVC_Handler,
    [14] = PendSV_Handler,
    [15] = SysTick_Handler,
    [16 + 4]  = FLASH_IRQHandler,          /* FLASH            */
    [16 + 29] = TMR3_GLOBAL_IRQHandler,    /* TMR3 50 kHz tick */
    [16 + 67] = OTGFS1_IRQHandler,         /* USB OTG FS       */
};

__attribute__((naked)) void Reset_Handler(void)
{
    __asm volatile ("cpsid i\n ldr r0, =_estack\n mov sp, r0\n b reset_c\n");
}

__attribute__((used, noreturn)) void reset_c(void)
{
    /* the bootloader leaves SysTick (and possibly USB) running: silence everything before IRQs come on */
    SysTick->CTRL = 0;
    NVIC->ICER[0] = 0xFFFFFFFFu;
    NVIC->ICER[1] = 0xFFFFFFFFu;
    NVIC->ICER[2] = 0xFFFFFFFFu;
    NVIC->ICPR[0] = 0xFFFFFFFFu;
    NVIC->ICPR[1] = 0xFFFFFFFFu;
    NVIC->ICPR[2] = 0xFFFFFFFFu;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
    SCB->VTOR = (uint32_t)(uintptr_t)vectors;   /* vector table in flash at 0x0800A000 */

    memcpy(&_sdata, &_sidata, (size_t)((char *)&_edata - (char *)&_sdata));
    memset(&_sbss, 0, (size_t)((char *)&_ebss - (char *)&_sbss));
    __asm volatile ("cpsie i");
    main();
    for (;;) { }
}
