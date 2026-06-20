/**
 * @file    Dcm.h
 * @brief   Diagnostic Communication Manager — UDS 协议处理 (ISO 14229-1)
 *
 * 【面试高频 — UDS 服务 SID 分类】
 *
 *   诊断与通信管理（0x10 系列）：
 *   0x10 DiagnosticSessionControl — 切换诊断会话（默认/编程/扩展）
 *   0x11 ECUReset — 复位 ECU
 *   0x3E TesterPresent — 保持诊断会话不超时
 *
 *   数据传输（0x20 系列）：
 *   0x22 ReadDataByIdentifier — 按 DID 读取数据
 *   0x2E WriteDataByIdentifier — 按 DID 写入参数
 *
 *   存储数据传输（0x30 系列）：
 *   0x34 RequestDownload — 请求下载（固件刷写准备）
 *   0x36 TransferData — 传输数据块
 *   0x37 RequestTransferExit — 传输结束
 *
 *   故障码（0x14/0x19）：
 *   0x14 ClearDiagnosticInformation — 清除故障码
 *   0x19 ReadDTCInformation — 读取故障码
 *
 *   安全访问：
 *   0x27 SecurityAccess — Seed-Key 挑战应答
 *
 *   其他：
 *   0x28 CommunicationControl — 禁止/使能通信
 *   0x31 RoutineControl — 执行/停止自定义例程
 *   0x85 ControlDTCSetting — 控制 DTC 记录开关
 *
 *   【面试官："为什么要切换诊断会话？"】
 *   答：安全隔离。默认会话只能读取基础数据，编程会话才能刷写固件，
 *       扩展会话才能修改关键参数。配合 0x27 安全访问使用。
 *       这对应 ISO 26262 的安全分区设计理念。
 */

#ifndef DCM_H
#define DCM_H

#include "Common/Std_Types.h"
#include "Common/Compiler.h"

/* ================================================================
 * UDS 协议常量 — SID (Service Identifier)
 * ================================================================ */
#define UDS_SID_DIAGNOSTIC_SESSION_CONTROL      0x10U
#define UDS_SID_ECU_RESET                       0x11U
#define UDS_SID_CLEAR_DTC                       0x14U
#define UDS_SID_READ_DTC_INFO                   0x19U
#define UDS_SID_READ_DATA_BY_ID                 0x22U
#define UDS_SID_SECURITY_ACCESS                 0x27U
#define UDS_SID_COMMUNICATION_CONTROL           0x28U
#define UDS_SID_WRITE_DATA_BY_ID                0x2EU
#define UDS_SID_ROUTINE_CONTROL                 0x31U
#define UDS_SID_REQUEST_DOWNLOAD                0x34U
#define UDS_SID_TRANSFER_DATA                   0x36U
#define UDS_SID_REQUEST_TRANSFER_EXIT           0x37U
#define UDS_SID_TESTER_PRESENT                  0x3EU
#define UDS_SID_CONTROL_DTC_SETTING             0x85U

/* 正响应: 请求 SID + 0x40 */
#define UDS_SID_POSITIVE_RESPONSE_OFFSET        0x40U

/* 负响应 SID */
#define UDS_SID_NEGATIVE_RESPONSE               0x7FU

/* 负响应码 NRC — 面试常问含义 */
#define UDS_NRC_GENERAL_REJECT                  0x10U  /* 通用拒绝             */
#define UDS_NRC_SERVICE_NOT_SUPPORTED           0x11U  /* 不支持该服务          */
#define UDS_NRC_SUBFUNCTION_NOT_SUPPORTED       0x12U  /* 不支持该子功能        */
#define UDS_NRC_INCORRECT_MESSAGE_LENGTH        0x13U  /* 报文长度不正确        */
#define UDS_NRC_CONDITIONS_NOT_CORRECT          0x22U  /* 条件不满足            */
#define UDS_NRC_REQUEST_SEQUENCE_ERROR          0x24U  /* 请求序列错误          */
#define UDS_NRC_REQUEST_OUT_OF_RANGE            0x31U  /* 参数超出范围          */
#define UDS_NRC_SECURITY_ACCESS_DENIED          0x33U  /* 安全访问被拒绝        */
#define UDS_NRC_INVALID_KEY                     0x35U  /* 密钥无效              */
#define UDS_NRC_UPLOAD_DOWNLOAD_NOT_ACCEPTED    0x70U  /* 上传下载不被接受      */
#define UDS_NRC_RESPONSE_PENDING                0x78U  /* 响应挂起              */

/* ================================================================
 * 诊断会话类型
 *   面试官："默认会话和编程会话的区别？"
 *   答：不同会话是安全边界。
 *       默认会话 → 只读基础数据
 *       编程会话 → 允许刷写，但需先通过 0x27 安全访问
 *       扩展会话 → 允许修改标定参数，也需安全访问
 *
 *   超时机制：默认会话和扩展会话有 P2/P2* 超时，
 *   超时后无请求自动回退到默认会话。编程会话超时后
 *   直接回默认（安全考虑）。
 * ================================================================ */
typedef enum {
    DCM_SESSION_DEFAULT                 = 0x01U,
    DCM_SESSION_PROGRAMMING             = 0x02U,
    DCM_SESSION_EXTENDED_DIAGNOSTIC     = 0x03U
} Dcm_SessionType;

/* 安全访问级别 */
typedef enum {
    DCM_SEC_LEVEL_LOCKED    = 0x00U,  /* 已锁定 — 不可改参数 */
    DCM_SEC_LEVEL_1         = 0x01U,  /* 级别1 — 可改标定参数 */
    DCM_SEC_LEVEL_2         = 0x02U   /* 级别2 — 可刷写固件   */
} Dcm_SecurityLevelType;

/* 复位类型 */
typedef enum {
    DCM_RESET_HARD          = 0x01U,  /* 硬复位（重新上电）   */
    DCM_RESET_KEY_OFF_ON    = 0x02U,  /* 模拟点火循环         */
    DCM_RESET_SOFT          = 0x03U   /* 软复位（跳复位向量） */
} Dcm_ResetType;

/* 协议状态 */
typedef enum {
    DCM_COMM_IDLE           = 0x00U,  /* 空闲                 */
    DCM_COMM_PROCESSING     = 0x01U   /* 处理中               */
} Dcm_ProtocolStatusType;

/* ================================================================
 * API 函数声明
 * ================================================================ */

FUNC(void, DCM_CODE) Dcm_Init(void);
FUNC(void, DCM_CODE) Dcm_MainFunction(void);

/**
 * @brief  收到诊断请求（由 PduR 回调调用）
 *   @param Data   完整的 UDS 请求报文
 *   @param Length 报文长度
 */
FUNC(void, DCM_CODE) Dcm_RxIndication(const uint8 *Data, uint16 Length);

FUNC(Dcm_SessionType, DCM_CODE) Dcm_GetActiveSession(void);
FUNC(Dcm_SecurityLevelType, DCM_CODE) Dcm_GetSecurityLevel(void);

#endif /* DCM_H */
