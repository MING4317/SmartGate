/**
 * @file    CanTp.h
 * @brief   CAN Transport Protocol — ISO 15765-2 实现
 *
 * 【面试必考 — ISO 15765-2 四种帧类型】
 *
 *   CAN 一帧只能传 8 字节，但 UDS 诊断报文可能长达 4095 字节。
 *   CanTp 负责把长报文拆成多帧发送，接收端再重组。
 *
 *   ┌─────────┬────────────────────────────────────────────┐
 *   │ 帧类型   │ PCI 字节 (CAN Data[0])                     │
 *   ├─────────┼────────────────────────────────────────────┤
 *   │ SF 单帧  │ 0x0N  N=数据长度(0-7), 适合≤7字节的短报文  │
 *   │ FF 首帧  │ 0x1N  高4位=1, 低4位+Data[1]=总长度(12bit) │
 *   │ CF 连续帧│ 0x2N  高4位=2, 低4位=序列号(0-15循环)     │
 *   │ FC 流控帧│ 0x30  Data[1]=BlockSize, Data[2]=STmin     │
 *   └─────────┴────────────────────────────────────────────┘
 *
 *   多帧传输流程（面试常要求画出时序图）：
 *   发送方                        接收方
 *     │                             │
 *     │──── FF (总长度=200字节) ───→│
 *     │                             │ 收到FF, 准备接收缓冲
 *     │←─── FC (BS=8, STmin=10ms) ─│ 发送流控帧: 每块8帧, 间隔10ms
 *     │                             │
 *     │──── CF#0 (SN=0) ──────────→│
 *     │──── CF#1 (SN=1) ──────────→│
 *     │──── ...                     │
 *     │──── CF#7 (SN=7) ──────────→│ ← 一块发完, 等下一个FC
 *     │                             │
 *     │←─── FC (BS=8, STmin=10ms) ─│ 继续发送
 *     │──── CF#8 (SN=0) ──────────→│
 *     │──── ...                     │
 *
 *   面试官："CAN-FD 支持 64 字节了，为什么还要 CanTp？"
 *   答：1) UDS 响应可能超过 64 字节（如刷写固件时的传输数据块）
 *       2) ISO 15765-2:2016 为 CAN-FD 定义了专门的分段格式
 *       3) 流控机制（BS/STmin）在 CAN-FD 下仍然需要
 *       4) 经典 CAN 和 CAN-FD 混用的网络仍然需要分段
 */

#ifndef CANTP_H
#define CANTP_H

#include "Common/Std_Types.h"
#include "Common/Compiler.h"

/* ================================================================
 * ISO 15765-2 协议常量
 * ================================================================ */

/* 帧类型掩码 — PCI 字节高 4 位 */
#define CANTP_PCI_TYPE_MASK         0xF0U
#define CANTP_PCI_TYPE_SF           0x00U  /* Single Frame      */
#define CANTP_PCI_TYPE_FF           0x10U  /* First Frame       */
#define CANTP_PCI_TYPE_CF           0x20U  /* Consecutive Frame */
#define CANTP_PCI_TYPE_FC           0x30U  /* Flow Control      */

/* 流控状态 (FC 帧 Data[0] 低 4 位) */
#define CANTP_FC_STATUS_CTS         0x00U  /* Continue To Send  */
#define CANTP_FC_STATUS_WAIT        0x01U  /* Wait              */
#define CANTP_FC_STATUS_OVFLW       0x02U  /* Overflow          */

/* 协议参数默认值 — 实际生产项目从配置文件读取 */
#define CANTP_DEFAULT_BLOCKSIZE     8U     /* 每块最多 8 帧     */
#define CANTP_DEFAULT_STMIN_MS      10U    /* 帧间隔 10ms       */
#define CANTP_N_AS_TIMEOUT_MS       1000U  /* 发送方超时 1s     */
#define CANTP_N_AR_TIMEOUT_MS       1000U  /* 接收方超时 1s     */
#define CANTP_N_BS_TIMEOUT_MS       1000U  /* 流控等待超时 1s   */
#define CANTP_N_CR_TIMEOUT_MS       1000U  /* 连续帧超时 1s     */

#define CANTP_MAX_RX_BUFFER         2048U  /* 最大接收缓冲      */

/* ================================================================
 * CanTp 状态机
 *
 *   面试官："画出 CanTp 的状态机"
 *   答：
 *   OFF → IDLE (初始化完成)
 *   IDLE → WAIT_RX (收到 FF，等待更多帧)
 *   IDLE → WAIT_TX_FC (上层要发长报文，发了 FF 等 FC)
 *   WAIT_TX_FC → TX_IN_PROGRESS (收到 FC=CTS，开始发 CF)
 *   TX_IN_PROGRESS → WAIT_TX_FC (一块发完，等下一个 FC)
 *   TX_IN_PROGRESS → IDLE (全部发完)
 *   WAIT_RX → IDLE (收完或超时)
 * ================================================================ */
typedef enum {
    CANTP_OFF              = 0x00U,  /* 未激活               */
    CANTP_IDLE             = 0x01U,  /* 空闲，等待报文        */
    CANTP_WAIT_RX          = 0x02U,  /* 正在接收多帧          */
    CANTP_WAIT_TX_FC       = 0x03U,  /* 等待接收方的流控帧    */
    CANTP_TX_IN_PROGRESS   = 0x04U   /* 连续帧发送中          */
} CanTp_StateType;

/* ================================================================
 * 回调函数类型（给上层 PduR / Dcm 用）
 * ================================================================ */

/**
 * @brief  收到完整报文时的回调
 *   当 CanTp 收齐所有分段后，调用此回调把完整报文投递给上层
 *   @param PduId    CAN 报文的 PDU ID
 *   @param DataPtr  完整报文数据指针
 *   @param Length   完整报文长度
 */
typedef void (*CanTp_RxIndicationType)(uint16 PduId,
                                       const uint8 *DataPtr,
                                       uint16 Length);

/**
 * @brief  发送完成回调
 */
typedef void (*CanTp_TxConfirmationType)(uint16 PduId);

/* ================================================================
 * API 函数声明
 * ================================================================ */

/**
 * @brief  初始化 CanTp 模块
 */
FUNC(Std_ReturnType, CANTP_CODE) CanTp_Init(void);

/**
 * @brief  发送数据（上层 Dcm 调用此函数发诊断响应）
 *
 *   CanTp 自动判断：
 *     ≤7 字节 → 发单帧 SF
 *     >7 字节 → 发首帧 FF，等流控 FC，再发连续帧 CF
 *
 *   @param data    数据缓冲区
 *   @param length  数据长度
 *   @return E_OK / E_NOT_OK
 */
FUNC(Std_ReturnType, CANTP_CODE) CanTp_Transmit(const uint8 *data, uint16 length);

/**
 * @brief  CanTp 主函数 — FreeRTOS 任务中周期性调用
 *   驱动状态机：超时检测、流控定时器、CF 发送节奏控制
 */
FUNC(void, CANTP_CODE) CanTp_MainFunction(void);

/**
 * @brief  注册接收回调（由 PduR 调用）
 */
FUNC(void, CANTP_CODE) CanTp_RegisterRxIndication(CanTp_RxIndicationType Callback);

/**
 * @brief  注册发送确认回调
 */
FUNC(void, CANTP_CODE) CanTp_RegisterTxConfirmation(CanTp_TxConfirmationType Callback);

/**
 * @brief  获取当前状态（调试用）
 */
FUNC(CanTp_StateType, CANTP_CODE) CanTp_GetState(void);

#endif /* CANTP_H */
