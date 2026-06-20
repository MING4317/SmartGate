/**
 * @file    CanTp.c
 * @brief   CAN Transport Protocol 实现 — ISO 15765-2
 *
 * 【面试核心 — 这个状态机是展示技术深度的最佳模块】
 *
 * 数据流向：
 *   CAN 硬件 → CanIf (轮询IRQ) → CanIf RxIndication回调
 *   → CanTp_RxHandler() → 解析PCI字节 → 判断帧类型
 *     → SF: 直接投递给 PduR
 *     → FF: 进入 WAIT_RX 状态，等待 CF 收齐
 *     → CF: 拼接到缓冲，全部收齐后投递给 PduR
 *
 * 发送流程：
 *   Dcm → CanTp_Transmit()
 *     → 数据 ≤7 字节：直接发 SF
 *     → 数据 >7 字节：发 FF → 等 FC → 逐块发 CF
 *
 * 【面试官追问"为什么 STmin 很重要？"】
 *   答：STmin 是连续帧之间的最小间隔。如果设为 0ms，
 *   发送方可能以总线极限速率发包，导致接收方缓冲溢出
 *   （尤其当接收方是资源受限的 MCU 时）。
 *   这是 ISO 15765-2 流控机制的核心——接收方主导传输节奏。
 */

#include "Bsw/CanTp.h"
#include "Bsw/CanIf.h"
#include <string.h>

/* ================================================================
 * UDS CAN ID 定义 — 与 CanIf.c 中保持一致
 * ================================================================ */
#define CANTP_RX_PDU_ID         0x7E0U  /* 物理寻址请求（诊断仪→ECU） */
#define CANTP_TX_PDU_ID         0x7E8U  /* 物理寻址响应（ECU→诊断仪） */

/* ================================================================
 * 内部状态变量
 * ================================================================ */

static CanTp_StateType CanTp_State = CANTP_OFF;

/* 接收缓冲 — 存放正在重组的长报文 */
static uint8  CanTp_RxBuffer[CANTP_MAX_RX_BUFFER];
static uint16 CanTp_RxTotalLength;      /* 从 FF 中解析出的总长度 */
static uint16 CanTp_RxReceivedLength;   /* 已收到的字节数 */
static uint8  CanTp_RxExpectedSN;       /* 期望的下一个序列号 */

/* 发送缓冲 */
static uint8  CanTp_TxBuffer[CANTP_MAX_RX_BUFFER];
static uint16 CanTp_TxTotalLength;      /* 待发送总长度 */
static uint16 CanTp_TxSentLength;       /* 已发送字节数 */
static uint8  CanTp_TxBlockSize;        /* 当前块剩余帧数 */
static uint8  CanTp_TxSequenceNumber;   /* 当前发送序列号 */
static uint8  CanTp_TxSTmin;            /* 帧间隔 (ms) */
static uint32 CanTp_TxLastCFTime;       /* 上一帧 CF 发送时间戳 */

/* 超时计数器（在 MainFunction 中递减） */
static uint32 CanTp_TimeoutCounter;

/* 上层回调 */
static CanTp_RxIndicationType   CanTp_RxCallback = NULL;
static CanTp_TxConfirmationType CanTp_TxCallback = NULL;

/* ================================================================
 * 内部函数声明
 * ================================================================ */

/**
 * @brief  解析 PCI (Protocol Control Information) 字节
 *   CAN Data[0] 的高 4 位决定了帧类型
 */
static uint8 CanTp_GetPciType(uint8 pciByte)
{
    return (pciByte & CANTP_PCI_TYPE_MASK);
}

/**
 * @brief  发送一个 CAN 帧（通过 CanIf）
 *   @param data  帧数据（含 PCI 字节）
 *   @param len   帧长度
 */
static Std_ReturnType CanTp_SendCanFrame(const uint8 *data, uint8 len)
{
    CanIf_PduInfoType PduInfo;
    PduInfo.SduDataPtr  = (uint8 *)data;
    PduInfo.SduLength   = len;
    PduInfo.SwPduHandle = CANTP_TX_PDU_ID;

    return CanIf_Transmit(CANTP_TX_PDU_ID, &PduInfo);
}

/**
 * @brief  发送单帧 SF
 *   格式: Data[0] = 0x0N (N=数据长度)
 *         Data[1..N] = 有效数据
 */
static Std_ReturnType CanTp_SendSingleFrame(const uint8 *data, uint8 length)
{
    uint8 sfBuffer[64];  /* CAN FD 最大 */
    sfBuffer[0] = (uint8)(CANTP_PCI_TYPE_SF | (length & 0x0FU));
    (void)memcpy(&sfBuffer[1], data, length);
    return CanTp_SendCanFrame(sfBuffer, length + 1U);
}

/**
 * @brief  发送首帧 FF
 *   格式: Data[0] = 0x1N (N=总长度高4位)
 *         Data[1] = 总长度低8位
 *         Data[2..7] = 前6字节数据
 */
static Std_ReturnType CanTp_SendFirstFrame(uint16 totalLength, const uint8 *data)
{
    uint8 ffBuffer[64];
    ffBuffer[0] = (uint8)(CANTP_PCI_TYPE_FF | ((totalLength >> 8) & 0x0FU));
    ffBuffer[1] = (uint8)(totalLength & 0xFFU);

    uint8 firstChunk = 6U;  /* FF 只能带 6 字节数据 */
    if (totalLength < firstChunk) {
        firstChunk = (uint8)totalLength;
    }
    (void)memcpy(&ffBuffer[2], data, firstChunk);
    return CanTp_SendCanFrame(ffBuffer, firstChunk + 2U);
}

/**
 * @brief  发送连续帧 CF
 *   格式: Data[0] = 0x2N (N=序列号 0-15)
 *         Data[1..7] = 后续数据
 */
static Std_ReturnType CanTp_SendConsecutiveFrame(uint8 seqNum,
                                                  const uint8 *data, uint8 length)
{
    uint8 cfBuffer[64];
    cfBuffer[0] = (uint8)(CANTP_PCI_TYPE_CF | (seqNum & 0x0FU));
    (void)memcpy(&cfBuffer[1], data, length);
    return CanTp_SendCanFrame(cfBuffer, length + 1U);
}

/**
 * @brief  发送流控帧 FC
 *   格式: Data[0] = 0x30 (FC=继续发送)
 *         Data[1] = BlockSize
 *         Data[2] = STmin (ms)
 */
static Std_ReturnType CanTp_SendFlowControl(uint8 blockSize, uint8 stMin)
{
    uint8 fcBuffer[8];
    fcBuffer[0] = CANTP_PCI_TYPE_FC | CANTP_FC_STATUS_CTS;
    fcBuffer[1] = blockSize;
    fcBuffer[2] = stMin;
    fcBuffer[3] = 0xAAU;  /* 填充 */
    fcBuffer[4] = 0xAAU;
    fcBuffer[5] = 0xAAU;
    fcBuffer[6] = 0xAAU;
    fcBuffer[7] = 0xAAU;
    return CanTp_SendCanFrame(fcBuffer, 8U);
}

/* ================================================================
 * CanIf 回调 — CanIf 收到报文后回调此函数
 * ================================================================ */

/**
 * @brief  从 CanIf 收到 CAN 报文时的处理
 *   解析 PCI 字节，根据帧类型做不同处理
 */
static void CanTp_RxHandler(CanIf_PduIdType PduId,
                             const CanIf_PduInfoType *PduInfo)
{
    if (PduInfo == NULL || PduInfo->SduDataPtr == NULL ||
        PduInfo->SduLength == 0U) {
        return;
    }

    uint8  pciByte = PduInfo->SduDataPtr[0];
    uint8  pciType = CanTp_GetPciType(pciByte);
    uint16 dataOffset;
    uint8  dataLen;

    switch (pciType) {
    case CANTP_PCI_TYPE_SF:
    {
        /* 单帧 — 直接投递给上层 */
        uint8 sfLength = (pciByte & 0x0FU);
        if (sfLength > 0U && CanTp_RxCallback != NULL) {
            CanTp_RxCallback((uint16)PduId,
                             &PduInfo->SduDataPtr[1],
                             sfLength);
        }
        break;
    }

    case CANTP_PCI_TYPE_FF:
    {
        /* 首帧 — 解析总长度，准备接收缓冲 */
        CanTp_RxTotalLength =
            (uint16)(((uint16)(pciByte & 0x0FU) << 8) | PduInfo->SduDataPtr[1]);
        CanTp_RxReceivedLength = 0U;
        CanTp_RxExpectedSN     = 1U;  /* 下一个 CF 的 SN 从 1 开始 */

        /* 复制 FF 中携带的前 6 字节数据 */
        dataLen = (uint8)(PduInfo->SduLength - 2U);
        if (CanTp_RxTotalLength < dataLen) {
            dataLen = (uint8)CanTp_RxTotalLength;
        }
        if (dataLen > 0U && CanTp_RxTotalLength <= CANTP_MAX_RX_BUFFER) {
            (void)memcpy(CanTp_RxBuffer, &PduInfo->SduDataPtr[2], dataLen);
            CanTp_RxReceivedLength = dataLen;
        }

        CanTp_State = CANTP_WAIT_RX;

        /* 发送流控帧 — 告诉发送方可以继续发 */
        (void)CanTp_SendFlowControl(CANTP_DEFAULT_BLOCKSIZE,
                                     CANTP_DEFAULT_STMIN_MS);
        break;
    }

    case CANTP_PCI_TYPE_CF:
    {
        /* 连续帧 — 拼接到接收缓冲 */
        if (CanTp_State != CANTP_WAIT_RX) {
            break;  /* 状态不对，忽略 */
        }

        uint8 seqNum = (pciByte & 0x0FU);
        if (seqNum != CanTp_RxExpectedSN) {
            /* 序列号不对 — 实际项目这里应该请求重传或报错
             * 简化处理：直接忽略错序帧 */
            break;
        }

        dataOffset = 1U;  /* 跳过 PCI 字节 */
        dataLen    = (uint8)(PduInfo->SduLength - dataOffset);
        uint16 remaining = CanTp_RxTotalLength - CanTp_RxReceivedLength;
        if (dataLen > remaining) {
            dataLen = (uint8)remaining;
        }

        if ((CanTp_RxReceivedLength + dataLen) <= CANTP_MAX_RX_BUFFER) {
            (void)memcpy(&CanTp_RxBuffer[CanTp_RxReceivedLength],
                         &PduInfo->SduDataPtr[dataOffset], dataLen);
            CanTp_RxReceivedLength += dataLen;
        }

        /* 序列号递增 (0-15 循环) */
        CanTp_RxExpectedSN = (CanTp_RxExpectedSN + 1U) & 0x0FU;

        /* 收齐了 → 投递给上层 */
        if (CanTp_RxReceivedLength >= CanTp_RxTotalLength) {
            CanTp_State = CANTP_IDLE;
            if (CanTp_RxCallback != NULL) {
                CanTp_RxCallback((uint16)PduId,
                                 CanTp_RxBuffer,
                                 CanTp_RxTotalLength);
            }
        }
        break;
    }

    case CANTP_PCI_TYPE_FC:
    {
        /* 流控帧 — 发送方收到此帧才能继续发 CF */
        if (CanTp_State == CANTP_WAIT_TX_FC) {
            uint8 flowStatus = (pciByte & 0x0FU);
            if (flowStatus == CANTP_FC_STATUS_CTS) {
                CanTp_TxBlockSize = PduInfo->SduDataPtr[1];
                CanTp_TxSTmin     = PduInfo->SduDataPtr[2];
                CanTp_TxSequenceNumber = 0U;
                CanTp_State = CANTP_TX_IN_PROGRESS;
            } else if (flowStatus == CANTP_FC_STATUS_WAIT) {
                /* 对方忙，保持等待状态 */
            } else {
                /* Overflow — 传输失败，回 IDLE */
                CanTp_State = CANTP_IDLE;
            }
        }
        break;
    }

    default:
        break;
    }
}

/* ================================================================
 * 公共 API 实现
 * ================================================================ */

FUNC(Std_ReturnType, CANTP_CODE) CanTp_Init(void)
{
    CanTp_State            = CANTP_IDLE;
    CanTp_RxTotalLength    = 0U;
    CanTp_RxReceivedLength = 0U;
    CanTp_RxExpectedSN     = 0U;
    CanTp_TxTotalLength    = 0U;
    CanTp_TxSentLength     = 0U;
    CanTp_TimeoutCounter   = 0U;

    /* 向 CanIf 注册接收回调 — 这样 CanIf 收到诊断报文就会通知我们 */
    CanIf_RegisterRxIndication(CANTP_RX_PDU_ID, CanTp_RxHandler);

    return E_OK;
}

FUNC(Std_ReturnType, CANTP_CODE) CanTp_Transmit(const uint8 *data, uint16 length)
{
    if (data == NULL || length == 0U || length > CANTP_MAX_RX_BUFFER) {
        return E_NOT_OK;
    }
    if (CanTp_State != CANTP_IDLE) {
        return E_NOT_OK;  /* 上次传输还没完成 */
    }

    if (length <= 7U) {
        /* 短报文 → 单帧发送 */
        return CanTp_SendSingleFrame(data, (uint8)length);
    }

    /* 长报文 → 先发 FF，等 FC，再逐块发 CF
     *   第一步：发首帧 */
    (void)memcpy(CanTp_TxBuffer, data, length);
    CanTp_TxTotalLength  = length;
    CanTp_TxSentLength   = 6U;  /* FF 带了前 6 字节 */
    if (CanTp_TxSentLength > length) {
        CanTp_TxSentLength = length;
    }
    CanTp_State = CANTP_WAIT_TX_FC;
    CanTp_TimeoutCounter = CANTP_N_BS_TIMEOUT_MS;

    return CanTp_SendFirstFrame(length, data);
}

FUNC(void, CANTP_CODE) CanTp_MainFunction(void)
{
    /*
     * 面试：MainFunction 是 AUTOSAR BSW 模块的标准设计模式。
     * 每个 BSW 模块都有一个周期性调用的 MainFunction，
     * 在其中处理异步逻辑（定时器、状态机、超时）。
     *
     * 这里负责：
     * 1. 发送状态机推进 — 在 TX_IN_PROGRESS 状态下逐帧发送 CF
     * 2. 超时检测 — 等待 FC 超时 / 发送超时
     */

    /* === 超时检测 === */
    if (CanTp_TimeoutCounter > 0U) {
        CanTp_TimeoutCounter--;
        if (CanTp_TimeoutCounter == 0U) {
            /* 超时！回 IDLE */
            CanTp_State = CANTP_IDLE;
        }
    }

    /* === 发送连续帧 CF === */
    if (CanTp_State == CANTP_TX_IN_PROGRESS) {
        /* STmin 帧间隔控制 — 简单实现：每调用一次 MainFunction 发一帧
         *   实际项目用硬件定时器精确控制间隔 */
        if (CanTp_TxBlockSize > 0U &&
            CanTp_TxSentLength < CanTp_TxTotalLength) {

            uint16 remaining = CanTp_TxTotalLength - CanTp_TxSentLength;
            uint8  chunkSize = 7U;  /* 经典 CAN 每帧 7 字节 */
            if (remaining < chunkSize) {
                chunkSize = (uint8)remaining;
            }

            (void)CanTp_SendConsecutiveFrame(
                CanTp_TxSequenceNumber,
                &CanTp_TxBuffer[CanTp_TxSentLength],
                chunkSize);

            CanTp_TxSentLength += chunkSize;
            CanTp_TxSequenceNumber = (CanTp_TxSequenceNumber + 1U) & 0x0FU;
            CanTp_TxBlockSize--;

            /* 全部发完 → 通知上层 → 回 IDLE */
            if (CanTp_TxSentLength >= CanTp_TxTotalLength) {
                CanTp_State = CANTP_IDLE;
                if (CanTp_TxCallback != NULL) {
                    CanTp_TxCallback(CANTP_TX_PDU_ID);
                }
            }
            /* 一块发完 → 等下一个 FC */
            else if (CanTp_TxBlockSize == 0U) {
                CanTp_State = CANTP_WAIT_TX_FC;
                CanTp_TimeoutCounter = CANTP_N_BS_TIMEOUT_MS;
            }
        }
    }
}

FUNC(void, CANTP_CODE) CanTp_RegisterRxIndication(CanTp_RxIndicationType Callback)
{
    CanTp_RxCallback = Callback;
}

FUNC(void, CANTP_CODE) CanTp_RegisterTxConfirmation(CanTp_TxConfirmationType Callback)
{
    CanTp_TxCallback = Callback;
}

FUNC(CanTp_StateType, CANTP_CODE) CanTp_GetState(void)
{
    return CanTp_State;
}
