/**
 * @file    CanIf.h
 * @brief   CAN Interface — 参考 AUTOSAR SWS_CanIf
 *
 * 【面试核心 — CanIf 的职责】
 *   CanIf 处于 BSW 最底层，是 MCAL 和上层协议栈之间的桥梁。
 *
 *   面试官："CanIf 和 CAN Driver 有什么区别？"
 *   答：CAN Driver（如 can_pal）只负责操作寄存器收发报文。
 *       CanIf 负责管理多路 TX/RX 硬件对象 (HOH)、按 CAN ID
 *       路由报文到正确的上层（Dcm 走 CanTp，仪表报文直接投递）。
 *       一个是纯硬件操作，一个是带管理逻辑的抽象层。
 *
 *   CanIf 的四个核心职责：
 *   1. 收发缓冲管理 — 每个 CAN ID 对应一个 HOH (Hardware Object Handle)
 *   2. 接收过滤 — 根据 CAN ID 路由给正确的上层
 *   3. 发送确认 — TX Confirmation 回调
 *   4. 控制器模式切换 — START/STOP/SLEEP
 */

#ifndef CANIF_H
#define CANIF_H

#include "Common/Std_Types.h"
#include "Common/Compiler.h"

/* ================================================================
 * 配置参数
 * ================================================================ */

/* S32K148 有 3 路 FlexCAN，目前我们用 2 路 (CAN0 + CAN1) */
#define CANIF_MAX_CHANNELS      2U

/* 每路最多 32 个 Message Buffer(MB)，
 *   这里分配 16 个 TX + 16 个 RX */
#define CANIF_MAX_TX_HOH        8U
#define CANIF_MAX_RX_HOH        8U

/* ================================================================
 * CAN 控制器状态
 *   UNINIT → STOPPED ↔ STARTED → SLEEP
 *   面试：这是 AUTOSAR CanSM 管理的状态机简化版
 * ================================================================ */
typedef enum {
    CANIF_CS_UNINIT   = 0x00U,   /* 未初始化           */
    CANIF_CS_STARTED  = 0x01U,   /* 正常运行           */
    CANIF_CS_STOPPED  = 0x02U,   /* 已停止             */
    CANIF_CS_SLEEP    = 0x03U    /* 睡眠模式           */
} CanIf_ControllerStateType;

/* ================================================================
 * PDU 模式
 *   PDU (Protocol Data Unit) 是 AUTOSAR 中的"数据包"概念。
 *   每个 CAN 报文就是一个 PDU。
 *
 *   - CANIF_PDU_MODE_DIRECT: 直接投递，用于普通 CAN 报文
 *   - CANIF_PDU_MODE_TP:     交给 CanTp 处理，用于诊断长报文
 *
 *   面试：为什么诊断报文要走 TP 模式？
 *   答：UDS 响应可能长达 4095 字节，一个 CAN 帧只有 8 字节（或 CAN-FD 64 字节），
 *       必须分段。CanTp 负责分段/重组，CanIf 识别到 TP 模式就把报文交给 CanTp。
 * ================================================================ */
typedef enum {
    CANIF_PDU_MODE_DIRECT    = 0x00U,  /* 直接投递给应用层   */
    CANIF_PDU_MODE_TP        = 0x01U   /* 交给 CanTp 处理     */
} CanIf_PduModeType;

/* PDU ID — 每个 CAN 报文在系统中的唯一标识 */
typedef uint16 CanIf_PduIdType;

/* CAN 报文结构（对应 AUTOSAR PduInfoType） */
typedef struct {
    uint8  *SduDataPtr;         /* 指向报文数据指针        */
    uint8  SduLength;           /* 数据长度（0-8 或 0-64） */
    CanIf_PduIdType SwPduHandle; /* 软件 PDU 句柄           */
} CanIf_PduInfoType;

/* ================================================================
 * CanIf 发送/接收配置
 *   把每个 CAN ID 映射到一个硬件对象 (HOH)
 * ================================================================ */
typedef struct {
    CanIf_PduIdType  PduId;          /* PDU 标识                 */
    uint32            CanId;          /* CAN 报文 ID（11位或29位）*/
    uint8             CanIdType;      /* 0=标准帧(11bit) 1=扩展帧(29bit) */
    uint8             ControllerId;   /* CAN 控制器编号(0/1)     */
    uint8             HohId;          /* 硬件对象句柄(MB编号)    */
    CanIf_PduModeType PduMode;        /* PDU 传输模式             */
} CanIf_HohConfigType;

/* ================================================================
 * 回调函数类型
 *   "下层不依赖上层"原则：CanIf 不需要知道 CanTp 的存在，
 *   通过回调函数解耦。
 *
 *   RxIndication: CanIf 收到报文→回调此函数→通知上层
 *   TxConfirmation: CAN 硬件确认发送成功→回调此函数→通知上层
 * ================================================================ */
typedef void (*CanIf_TxConfirmationType)(CanIf_PduIdType PduId);
typedef void (*CanIf_RxIndicationType)(CanIf_PduIdType PduId,
                                       const CanIf_PduInfoType *PduInfoPtr);

/* ================================================================
 * API 函数声明
 * ================================================================ */

/**
 * @brief  CanIf 初始化
 *   初始化所有 CAN 控制器，注册回调
 *   @return E_OK / E_NOT_OK
 */
FUNC(Std_ReturnType, CANIF_CODE) CanIf_Init(void);

/**
 * @brief  发送 CAN 报文（上层调用此函数发报文）
 *   @param PduId   PDU ID（对应一个 CAN ID）
 *   @param PduInfo 报文数据和长度
 *   @return E_OK / E_NOT_OK
 */
FUNC(Std_ReturnType, CANIF_CODE) CanIf_Transmit(CanIf_PduIdType PduId,
                                                 const CanIf_PduInfoType *PduInfo);

/**
 * @brief  注册接收回调（由上层 CanTp/PduR 调用）
 *   当 CanIf 收到某个 PduId 的报文时，调用注册的回调函数
 */
FUNC(void, CANIF_CODE) CanIf_RegisterRxIndication(CanIf_PduIdType PduId,
                                                   CanIf_RxIndicationType Callback);

/**
 * @brief  注册发送确认回调
 */
FUNC(void, CANIF_CODE) CanIf_RegisterTxConfirmation(CanIf_PduIdType PduId,
                                                     CanIf_TxConfirmationType Callback);

/**
 * @brief  CanIf 主函数 — 在 FreeRTOS 任务中周期性调用
 *   轮询 CAN 硬件接收缓冲，收到报文就触发 RxIndication 回调
 */
FUNC(void, CANIF_CODE) CanIf_MainFunction(void);

/**
 * @brief  获取控制器状态（调试用）
 */
FUNC(CanIf_ControllerStateType, CANIF_CODE) CanIf_GetControllerState(uint8 ControllerId);

#endif /* CANIF_H */
