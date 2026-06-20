#ifndef CAN_H_
#define CAN_H_

#ifdef __cplusplus
extern "C" {
#endif

#include "Cpu.h"

extern can_message_t recvMsg_CAN0;
extern can_message_t recvMsg_CAN1;

extern volatile uint8_t IRQ_CAN0_RX;
extern volatile uint8_t IRQ_CAN1_RX;

#define Rx_Filter  0x0

#define RX_MAILBOX_CAN0  (0UL)
#define TX_MAILBOX_CAN0  (1UL)

#define RX_MAILBOX_CAN1  (2UL)
#define TX_MAILBOX_CAN1  (3UL)

void CAN0_Init(void);
void CAN1_Init(void);

void CAN0_Callback_Func(uint32_t instance, can_event_t event, uint32_t buffIdx, void *flexcanState);
void CAN1_Callback_Func(uint32_t instance, can_event_t event, uint32_t buffIdx, void *flexcanState);

#ifdef __cplusplus
}
#endif

#endif /* CAN_H_ */




