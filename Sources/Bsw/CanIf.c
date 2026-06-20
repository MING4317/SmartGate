/*
 * CanIf.c - CAN Interface layer
 * PduId = CAN ID directly (no mapping table)
 */

#include "Bsw/CanIf.h"
#include "can.h"
#include "uart.h"
#include <string.h>

#define CANIF_MAX_CALLBACKS  8U

typedef struct {
    uint32 CanId;
    uint8  ControllerId;
    CanIf_RxIndicationType   RxCallback;
    CanIf_TxConfirmationType TxCallback;
} CanIf_CallbackEntry;

static CanIf_CallbackEntry CanIf_Callbacks[CANIF_MAX_CALLBACKS];
static uint8               CanIf_CallbackCount = 0U;
static CanIf_ControllerStateType CanIf_ControllerState[CANIF_MAX_CHANNELS];

static CanIf_CallbackEntry* CanIf_FindEntry(uint32 CanId, uint8 ControllerId)
{
    for (uint8 i = 0U; i < CanIf_CallbackCount; i++) {
        if (CanIf_Callbacks[i].CanId == CanId &&
            CanIf_Callbacks[i].ControllerId == ControllerId) {
            return &CanIf_Callbacks[i];
        }
    }
    return NULL;
}

FUNC(Std_ReturnType, CANIF_CODE) CanIf_Init(void)
{
    for (uint8 i = 0U; i < CANIF_MAX_CHANNELS; i++) {
        CanIf_ControllerState[i] = CANIF_CS_UNINIT;
    }
    CanIf_CallbackCount = 0U;

    /* Enable self-reception for loopback test */
    CAN0->MCR &= ~(1UL << 17U);
    CAN1->MCR &= ~(1UL << 17U);

    CanIf_ControllerState[0] = CANIF_CS_STARTED;
    CanIf_ControllerState[1] = CANIF_CS_STARTED;
    return E_OK;
}

static Std_ReturnType CanIf_RegisterCallback(uint32 CanId, uint8 ControllerId,
    CanIf_RxIndicationType RxCb, CanIf_TxConfirmationType TxCb)
{
    if (CanIf_CallbackCount >= CANIF_MAX_CALLBACKS) return E_NOT_OK;
    CanIf_Callbacks[CanIf_CallbackCount].CanId        = CanId;
    CanIf_Callbacks[CanIf_CallbackCount].ControllerId = ControllerId;
    CanIf_Callbacks[CanIf_CallbackCount].RxCallback   = RxCb;
    CanIf_Callbacks[CanIf_CallbackCount].TxCallback   = TxCb;
    CanIf_CallbackCount++;
    return E_OK;
}

FUNC(void, CANIF_CODE) CanIf_RegisterRxIndication(CanIf_PduIdType PduId,
                                                   CanIf_RxIndicationType Callback)
{
    CanIf_CallbackEntry* e = CanIf_FindEntry((uint32)PduId, 0U);
    if (e) e->RxCallback = Callback;
    else   CanIf_RegisterCallback((uint32)PduId, 0U, Callback, NULL);
}

FUNC(void, CANIF_CODE) CanIf_RegisterTxConfirmation(CanIf_PduIdType PduId,
                                                     CanIf_TxConfirmationType Callback)
{
    CanIf_CallbackEntry* e = CanIf_FindEntry((uint32)PduId, 0U);
    if (e) e->TxCallback = Callback;
    else   CanIf_RegisterCallback((uint32)PduId, 0U, NULL, Callback);
}

FUNC(Std_ReturnType, CANIF_CODE) CanIf_Transmit(CanIf_PduIdType PduId,
                                                 const CanIf_PduInfoType *PduInfo)
{
    if (PduInfo == NULL || PduInfo->SduDataPtr == NULL) return E_NOT_OK;
    if (PduInfo->SduLength > 8U) return E_NOT_OK;

    can_message_t Tx_msg;
    memset(&Tx_msg, 0, sizeof(Tx_msg));
    Tx_msg.cs     = 0U;
    Tx_msg.id     = (uint32)PduId;
    Tx_msg.length = PduInfo->SduLength;
    memcpy(Tx_msg.data, PduInfo->SduDataPtr, PduInfo->SduLength);

    /* PduId = CAN ID, determine controller */
    uint8 ctrl = 0U;
    if (PduId == 0x7E0U || PduId == 0x7E8U || PduId == 0x7DFU) ctrl = 0U;

    if (ctrl == 0U) CAN_Send(&can_pal0_instance, TX_MAILBOX_CAN0, &Tx_msg);
    else            CAN_Send(&can_pal1_instance, TX_MAILBOX_CAN1, &Tx_msg);
    return E_OK;
}

FUNC(CanIf_ControllerStateType, CANIF_CODE) CanIf_GetControllerState(uint8 ControllerId)
{
    if (ControllerId >= CANIF_MAX_CHANNELS) return CANIF_CS_UNINIT;
    return CanIf_ControllerState[ControllerId];
}

FUNC(void, CANIF_CODE) CanIf_MainFunction(void)
{
    CanIf_PduInfoType PduInfo;
    uint8             dataBuffer[64];
    CanIf_PduIdType   PduId;

    /* CAN0 RX — process with registered callback */
    if (IRQ_CAN0_RX == 1U) {
        CanIf_CallbackEntry* e = CanIf_FindEntry(recvMsg_CAN0.id, 0U);
        if (e && e->RxCallback) {
            PduInfo.SduDataPtr  = dataBuffer;
            PduInfo.SduLength   = recvMsg_CAN0.length;
            PduInfo.SwPduHandle = recvMsg_CAN0.id;
            memcpy(dataBuffer, recvMsg_CAN0.data, recvMsg_CAN0.length);
            e->RxCallback((CanIf_PduIdType)recvMsg_CAN0.id, &PduInfo);
        }
        IRQ_CAN0_RX = 0U;
    }

    /* CAN1 RX — print UDS response data for monitor tool */
    if (IRQ_CAN1_RX == 1U) {
        if (recvMsg_CAN1.id == 0x7E8U) {
            u1_printf("CAN1_RX: ID=0x7E8 LEN=%d DATA=", recvMsg_CAN1.length);
            for (uint8_t _i=0; _i<recvMsg_CAN1.length; _i++)
                u1_printf("%02X", recvMsg_CAN1.data[_i]);
            u1_printf("\r\n");
        }
        CanIf_CallbackEntry* e = CanIf_FindEntry(recvMsg_CAN1.id, 1U);
        if (e && e->RxCallback) {
            PduInfo.SduDataPtr  = dataBuffer;
            PduInfo.SduLength   = recvMsg_CAN1.length;
            PduInfo.SwPduHandle = recvMsg_CAN1.id;
            memcpy(dataBuffer, recvMsg_CAN1.data, recvMsg_CAN1.length);
            e->RxCallback((CanIf_PduIdType)recvMsg_CAN1.id, &PduInfo);
        }
        IRQ_CAN1_RX = 0U;
    }
}
