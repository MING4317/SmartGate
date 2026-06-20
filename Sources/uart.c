/*
 * SmartGate UART driver
 */
#include"cpu.h"
#include"uart.h"

#include <stdio.h>
#include <string.h>
#include "stdarg.h"
#include <stdint.h>
#include <stdbool.h>

char USART1_TX_BUF[200];

   void u1_printf(char* fmt,...)
   {
       uint32_t bytesRemaining;
       va_list ap;
       va_start(ap,fmt);
       vsprintf((char*)USART1_TX_BUF,fmt,ap);
       va_end(ap);
       LPUART_DRV_SendData(INST_LPUART1, (uint8_t *)USART1_TX_BUF, strlen(USART1_TX_BUF));
    while (LPUART_DRV_GetTransmitStatus(INST_LPUART1, &bytesRemaining)
               != STATUS_SUCCESS)  {}
   }

/* Non-blocking UART read: check STAT register first */
uint8_t u1_getc(uint8_t *ch)
{
    /* LPUART1 base address, STAT[RDRF] bit 21 = data ready */
    if (((*(volatile uint32_t *)(0x4006B014UL)) & (1UL << 21U)) != 0U) {
        status_t s = LPUART_DRV_ReceiveDataPolling(INST_LPUART1, ch, 1U);
        if (s == STATUS_SUCCESS) return 1U;
    }
    return 0U;
}
