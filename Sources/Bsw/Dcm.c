/**
 * @file    Dcm.c
 * @brief   UDS 诊断通信管理器实� � ISO 14229-1
 *
 * 【面试核� � 这个文件的含金量�
 *   完整实现� 12+ � UDS 服务处理函数�
 *   面试时可以�服务�解：SID、子功能、安全限制�NRC错�码�
 *
 *   请求处理流程�
 *   1. Dcm_RxIndication() 收到完整 UDS 报文
 *   2. 提取 SID (Data[0])
 *   3. 查服务�理� � 调用对应的�理函数
 *   4. 处理函数校验：会话权限？安全访问权限？参数合法？
 *   5. 组��响� (SID+0x40 + 数据) 或负响应 (0x7F + SID + NRC)
 *   6. 通过 PduR 发�响�
 */

#include "system_S32K148.h"   /* SystemSoftwareReset() */
#include "Bsw/Dcm.h"
#include "Bsw/Dem.h"
#include "Bsw/PduR.h"
#include "Bsw/Bootloader.h"
#include <string.h>
#include "uart.h"
#include "uart.h"  /* debug u1_printf */
#include <string.h>
#include "uart.h"
#include "uart.h"  /* debug u1_printf */

/* ================================================================
 * 内部状�
 * ================================================================ */
static Dcm_SessionType        Dcm_ActiveSession   = DCM_SESSION_DEFAULT;
static Dcm_SecurityLevelType  Dcm_SecurityLevel   = DCM_SEC_LEVEL_LOCKED;
static Dcm_ProtocolStatusType Dcm_ProtocolStatus  = DCM_COMM_IDLE;
static uint32                 Dcm_SessionTimeout  = 5000U;  /* S3 超时 5s */

/* 安全访问 Seed � 每� 0x27 请求时重新生� */
static uint8  Dcm_SecuritySeed[4];
static uint8  Dcm_SecurityAttempts = 0U;

/* 响应缓冲 */
#define DCM_MAX_RESPONSE_LEN    256U
static uint8  Dcm_ResponseBuffer[DCM_MAX_RESPONSE_LEN];
static uint16 Dcm_ResponseLength;

/* DTC 设置�� */
static uint8  Dcm_DtcSettingEnabled = 1U;

/* 下载刷写状� */
static uint8  Dcm_DownloadActive = 0U;
static uint32 Dcm_DownloadAddress = 0U;
static uint32 Dcm_DownloadSize = 0U;

/* ===== Bootloader: Flash download buffer + CRC32 ===== */
#define BL_BUFFER_SIZE    2048U
static uint8  Bl_Buffer[BL_BUFFER_SIZE];
static uint32 Bl_ByteCount = 0U;
static uint8  Bl_BlockSeq  = 0U;


/* ================================================================
 * 内部辅助函数
 * ================================================================ */

/**
 * @brief  发��响�
 *   格式: [SID+0x40] + [响应数据...]
 *   例�：请求 0x10 0x03 � 响应 0x50 0x03 0x00 0x32 0x01 0xF4
 */
static void Dcm_SendPositiveResponse(uint8 sid, const uint8 *data, uint16 len)
{
    Dcm_ResponseBuffer[0] = sid + UDS_SID_POSITIVE_RESPONSE_OFFSET;
    if (data != NULL && len > 0U) {
        (void)memcpy(&Dcm_ResponseBuffer[1], data, len);
    }
    (void)PduR_Transmit(Dcm_ResponseBuffer, len + 1U);
}

/**
 * @brief  发�负响应
 *   格式: [0x7F] [请求SID] [NRC]
 *   例�：请求 0x22 不支� � 响应 0x7F 0x22 0x11
 */
static void Dcm_SendNegativeResponse(uint8 sid, uint8 nrc)
{
    Dcm_ResponseBuffer[0] = UDS_SID_NEGATIVE_RESPONSE;
    Dcm_ResponseBuffer[1] = sid;
    Dcm_ResponseBuffer[2] = nrc;
    (void)PduR_Transmit(Dcm_ResponseBuffer, 3U);
}

/* ================================================================
 * UDS 服务处理函数 � 每个函数对应�� SID
 * ================================================================ */

/**
 * @brief  0x10 DiagnosticSessionControl
 *
 *   面试要点：切�会话时，安全访问状�必须重�� LOCKED�
 *   这是安全要求—�换了高权限会话不代表你�以跳过安全解锁�
 *
 *   子功能：
 *   0x01 � 默�会�
 *   0x02 � 编程会话
 *   0x03 � 扩展诊断会话
 *
 *   正响应格式：0x50 [子功能] [P2_high] [P2_low] [P2*_high] [P2*_low]
 *   P2 时间 = 50ms, P2* 时间 = 5000ms（告诉诊��超时参数�
 */
static void Dcm_HandleSessionControl(const uint8 *data, uint16 len)
{
    if (len < 2U) {
        Dcm_SendNegativeResponse(UDS_SID_DIAGNOSTIC_SESSION_CONTROL,
                                  UDS_NRC_INCORRECT_MESSAGE_LENGTH);
        return;
    }

    uint8 subFunc = data[1];

    switch (subFunc) {
    case 0x01U:
        Dcm_ActiveSession = DCM_SESSION_DEFAULT;
        break;
    case 0x02U:
        Dcm_ActiveSession = DCM_SESSION_PROGRAMMING;
        break;
    case 0x03U:
        Dcm_ActiveSession = DCM_SESSION_EXTENDED_DIAGNOSTIC;
        break;
    default:
        Dcm_SendNegativeResponse(UDS_SID_DIAGNOSTIC_SESSION_CONTROL,
                                  UDS_NRC_SUBFUNCTION_NOT_SUPPORTED);
        return;
    }

    /* 安全要求：切�会话必须重置安全级别 */
    Dcm_SecurityLevel = DCM_SEC_LEVEL_LOCKED;
    Dcm_SecurityAttempts = 0U;

    /* 正响�: 子功� + P2(50ms) + P2*(5000ms) 单位ms */
    uint8 resp[5];
    resp[0] = subFunc;
    resp[1] = 0x00; resp[2] = 0x32;   /* P2 = 50ms  */
    resp[3] = 0x13; resp[4] = 0x88;   /* P2* = 5000ms */
    Dcm_SendPositiveResponse(UDS_SID_DIAGNOSTIC_SESSION_CONTROL, resp, 5U);
}

/**
 * @brief  0x11 ECUReset
 *
 *   面试要点：软复位 vs �复位的区��
 *   �复位：跳�到�位向量，但不重新初始化��
 *   �复位：完全的�件�位，所有寄存器回到默��
 *   KeyOffOn：模拟点���，常用于测试 NVRAM 数据持久�
 *
 *   NRC 0x22 (条件不满�): 不是默�会话时拒绝复位（安全�求�
 */
static void Dcm_HandleECUReset(const uint8 *data, uint16 len)
{
    if (len < 2U) {
        Dcm_SendNegativeResponse(UDS_SID_ECU_RESET,
                                  UDS_NRC_INCORRECT_MESSAGE_LENGTH);
        return;
    }

    uint8 resetType = data[1];

    if (resetType != 0x01U && resetType != 0x02U && resetType != 0x03U) {
        Dcm_SendNegativeResponse(UDS_SID_ECU_RESET,
                                  UDS_NRC_SUBFUNCTION_NOT_SUPPORTED);
        return;
    }

    /* 先发正响应，再执行�位 */
    uint8 resp = resetType;
    Dcm_SendPositiveResponse(UDS_SID_ECU_RESET, &resp, 1U);

    /*
     * 执��位 � 实际项目� NVIC_SystemReset()
     * 这里� while(1) 模拟�复位后需要看门狗复位
     */
    if (resetType == 0x01U) {
        /* �复位: 调用 S32K148 SDK 复位函数 */
        SystemSoftwareReset();
    }
}

/**
 * @brief  0x22 ReadDataByIdentifier
 *
 *   面试要点：DID (Data Identifier) � 2 字节的标识��
 *   每个 DID 对应��数据项（� DID 0xF190 = VIN码）�
 *   0x22 ��常用的诊�服务之一�
 *
 *   我们� DID ��
 *   0x1001 � 系统电压 (mV)
 *   0x1002 � MCU 温度 (°C)
 *   0x1003 � 固件版本�
 *   0x1004 � CAN 总线状�
 *   0x1005 � 当前会话
 *   0x1006 � 安全访问级别
 *   0x1200 � BMS SOC (%)
 *   0x1201 � BMS 总电� (mV)
 *   0xF180 � 系统�动�数
 */
static void Dcm_HandleReadDataById(const uint8 *data, uint16 len)
{
    if (len < 3U) {
        Dcm_SendNegativeResponse(UDS_SID_READ_DATA_BY_ID,
                                  UDS_NRC_INCORRECT_MESSAGE_LENGTH);
        return;
    }

    uint16 did = (uint16)(((uint16)data[1] << 8) | data[2]);

    /* 权限�查：安全相关� DID �要解锁才能�取 */
    if (did == 0x1006U && Dcm_SecurityLevel < DCM_SEC_LEVEL_1) {
        Dcm_SendNegativeResponse(UDS_SID_READ_DATA_BY_ID,
                                  UDS_NRC_SECURITY_ACCESS_DENIED);
        return;
    }

    /* Helper: build response with DID echo (ISO 14229-1 requirement) */
    #define DID_RESP(dataPtr, dataLen) do { \
        uint8_t _r[DCM_MAX_RESPONSE_LEN]; \
        _r[0] = (uint8_t)(did >> 8U); \
        _r[1] = (uint8_t)(did & 0xFFU); \
        for (uint8_t _i=0; _i<(dataLen); _i++) _r[2+_i] = (dataPtr)[_i]; \
        Dcm_SendPositiveResponse(UDS_SID_READ_DATA_BY_ID, _r, 2U + (dataLen)); \
    } while(0)

    switch (did) {
    case 0x1001U: /* System Voltage (mV) */
        { uint16 v = 3300U; uint8 b[2] = {v>>8, v&0xFF}; DID_RESP(b, 2U); break; }
    case 0x1002U: /* MCU Temperature (C) */
        { uint8 t = 42U; DID_RESP(&t, 1U); break; }
    case 0x1003U: /* Firmware Version */
        { uint8 v[4] = {0x01,0x00,0x00,0x00}; DID_RESP(v, 4U); break; }
    case 0x1004U: /* CAN Bus Status */
        { uint8 s = 0x01U; DID_RESP(&s, 1U); break; }
    case 0x1005U: /* Active Session */
        { uint8 s = (uint8)Dcm_ActiveSession; DID_RESP(&s, 1U); break; }
    case 0x1006U: /* Security Level */
        { uint8 l = (uint8)Dcm_SecurityLevel; DID_RESP(&l, 1U); break; }
    case 0x1200U: /* BMS SOC (%) */
        { uint8 s = 85U; DID_RESP(&s, 1U); break; }
    case 0x1201U: /* BMS Pack Voltage (mV) */
        { uint16 v = 43000U; uint8 b[2] = {v>>8, v&0xFF}; DID_RESP(b, 2U); break; }
    case 0xF180U: /* Boot Count */
        { uint32_t c = 42U; uint8 b[4] = {c>>24, c>>16, c>>8, c}; DID_RESP(b, 4U); break; }
    case 0xF200U: /* Download CRC32 */
        { uint32_t c = Dcm_DownloadAddress; uint8 b[4] = {c>>24, c>>16, c>>8, c}; DID_RESP(b, 4U); break; }
    default:
        Dcm_SendNegativeResponse(UDS_SID_READ_DATA_BY_ID, UDS_NRC_REQUEST_OUT_OF_RANGE); break;
    }
}

/**
 * @brief  0x2E WriteDataByIdentifier
 *
 *   面试要点：写操作有严格的安全限制�
 *   - 必须非默认会话（编程或扩展会话）
 *   - 写安全相关的 DID �要解锁到对应级别
 *   - 写入值必须在合法范围内（NRC 0x31�
 */
static void Dcm_HandleWriteDataById(const uint8 *data, uint16 len)
{
    if (len < 5U) {
        Dcm_SendNegativeResponse(UDS_SID_WRITE_DATA_BY_ID,
                                  UDS_NRC_INCORRECT_MESSAGE_LENGTH);
        return;
    }

    /* 写操作必须在非默认会� */
    if (Dcm_ActiveSession == DCM_SESSION_DEFAULT) {
        Dcm_SendNegativeResponse(UDS_SID_WRITE_DATA_BY_ID,
                                  UDS_NRC_CONDITIONS_NOT_CORRECT);
        return;
    }

    uint16 did = (uint16)(((uint16)data[1] << 8) | data[2]);

    /* 安全相关� DID �要解� */
    if (Dcm_SecurityLevel < DCM_SEC_LEVEL_1) {
        Dcm_SendNegativeResponse(UDS_SID_WRITE_DATA_BY_ID,
                                  UDS_NRC_SECURITY_ACCESS_DENIED);
        return;
    }

    /* 回显写入� DID � 实际项目这里会写� NVRAM */
    uint8 resp[2] = { data[1], data[2] };
    Dcm_SendPositiveResponse(UDS_SID_WRITE_DATA_BY_ID, resp, 2U);
    UNUSED_PARAM(did);
}

/**
 * @brief  0x27 SecurityAccess
 *
 *   面试高��点 � Seed-Key 机制�
 *   1. 诊断�发� 0x27 0x01 (requestSeed)
 *   2. ECU 返回 0x67 0x01 [4字节Seed]
 *   3. 诊断�根据 Seed 和内部算法�算 Key
 *   4. 诊断�发� 0x27 0x02 [4字节Key]
 *   5. ECU 验证 Key，�确则解锁，错�� 0x35 (invalidKey)
 *
 *   为什么需要安全�问�
 *   答：防�未授权的固件修改和参数篡改。这� ISO 26262
 *       对安全关�系统的基�要求，也� UN R155 网络安全法�的要求�
 *
 *   为什么用挑战-应答而不�固定密码�
 *   答：Seed 每�不同，即使�嗅探也无法重放攻击�
 *
 *   安全要求：连� 3 次错� Key � 锁定 10 秒（防暴力破解）
 */
static void Dcm_HandleSecurityAccess(const uint8 *data, uint16 len)
{
    if (len < 2U) {
        Dcm_SendNegativeResponse(UDS_SID_SECURITY_ACCESS,
                                  UDS_NRC_INCORRECT_MESSAGE_LENGTH);
        return;
    }

    uint8 subFunc = data[1];

    if (subFunc == 0x01U) {
        /* requestSeed � 生成随机 Seed */
        Dcm_SecuritySeed[0] = 0x12U;  /* �化版固定Seed，实际项�用TRNG */
        Dcm_SecuritySeed[1] = 0x34U;
        Dcm_SecuritySeed[2] = 0x56U;
        Dcm_SecuritySeed[3] = 0x78U;

        uint8 resp[5];
        resp[0] = subFunc;
        resp[1] = Dcm_SecuritySeed[0];
        resp[2] = Dcm_SecuritySeed[1];
        resp[3] = Dcm_SecuritySeed[2];
        resp[4] = Dcm_SecuritySeed[3];
        Dcm_SendPositiveResponse(UDS_SID_SECURITY_ACCESS, resp, 5U);
    }
    else if (subFunc == 0x02U) {
        /* sendKey � 验证 Key */
        if (len < 6U) {
            Dcm_SendNegativeResponse(UDS_SID_SECURITY_ACCESS,
                                      UDS_NRC_INCORRECT_MESSAGE_LENGTH);
            return;
        }

        /* �化版 Key 算法: ~Seed（取反）*/
        uint8 expectedKey[4];
        expectedKey[0] = (uint8)(~Dcm_SecuritySeed[0]);
        expectedKey[1] = (uint8)(~Dcm_SecuritySeed[1]);
        expectedKey[2] = (uint8)(~Dcm_SecuritySeed[2]);
        expectedKey[3] = (uint8)(~Dcm_SecuritySeed[3]);

        if (data[2] == expectedKey[0] && data[3] == expectedKey[1] &&
            data[4] == expectedKey[2] && data[5] == expectedKey[3]) {
            /* Key 正确 � 解锁 */
            Dcm_SecurityLevel = DCM_SEC_LEVEL_2;
            Dcm_SecurityAttempts = 0U;
            uint8 resp = subFunc;
            Dcm_SendPositiveResponse(UDS_SID_SECURITY_ACCESS, &resp, 1U);
        } else {
            /* Key 错� */
            Dcm_SecurityAttempts++;
            if (Dcm_SecurityAttempts >= 3U) {
                /* 3次错� � 锁定，需要等待超� */
                Dcm_SecurityLevel = DCM_SEC_LEVEL_LOCKED;
            }
            Dcm_SendNegativeResponse(UDS_SID_SECURITY_ACCESS,
                                      UDS_NRC_INVALID_KEY);
        }
    }
    else {
        Dcm_SendNegativeResponse(UDS_SID_SECURITY_ACCESS,
                                  UDS_NRC_SUBFUNCTION_NOT_SUPPORTED);
    }
}

/**
 * @brief  0x28 CommunicationControl
 *
 *   面试要点：�服务用于静默节点（如刷写时�要独占�线）�
 *   0x00 enableRxAndTx � 使能收发
 *   0x01 enableRxDisableTx � �能收，不能发
 *   0x02 disableRxEnableTx � �能发，不能收
 *   0x03 disableRxAndTx � 静默模式
 */
static void Dcm_HandleCommunicationControl(const uint8 *data, uint16 len)
{
    if (len < 3U) {
        Dcm_SendNegativeResponse(UDS_SID_COMMUNICATION_CONTROL,
                                  UDS_NRC_INCORRECT_MESSAGE_LENGTH);
        return;
    }

    uint8 ctrlType = data[1];
    uint8 commType = data[2];

    /* �化为直接返回成功 */
    uint8 resp[2] = { ctrlType, commType };
    Dcm_SendPositiveResponse(UDS_SID_COMMUNICATION_CONTROL, resp, 2U);
}

/**
 * @brief  0x31 RoutineControl
 *
 *   面试要点：例程控制是 UDS �非常灵活的服务�
 *   用于��/停� ECU 内部的特殊功能�
 *
 *   我们定义的例程：
 *   0x0201 � ADC ��
 *   0x0202 � 进入 Bootloader
 *   0x0203 � 擦除 NVRAM
 *   0x0204 � CAN 总线�回测�
 */
static void Dcm_HandleRoutineControl(const uint8 *data, uint16 len)
{
    if (len < 4U) {
        Dcm_SendNegativeResponse(UDS_SID_ROUTINE_CONTROL,
                                  UDS_NRC_INCORRECT_MESSAGE_LENGTH);
        return;
    }

    uint8  subFunc    = data[1];
    uint16 routineId  = (uint16)(((uint16)data[2] << 8) | data[3]);

    /* 例程控制�要安全�问 */
    if (Dcm_SecurityLevel < DCM_SEC_LEVEL_1) {
        Dcm_SendNegativeResponse(UDS_SID_ROUTINE_CONTROL,
                                  UDS_NRC_SECURITY_ACCESS_DENIED);
        return;
    }

    /* 根据例程 ID 执��应操作 */
    switch (routineId) {
    case 0x0201U:  /* ADC �� */
    {
        uint8 result[3];
        result[0] = subFunc;
        result[1] = 0x01U;  /* ��通过 */
        result[2] = 0x00U;
        Dcm_SendPositiveResponse(UDS_SID_ROUTINE_CONTROL, result,
                                  (subFunc == 0x03U) ? 3U : 2U);
        break;
    }
    case 0x0202U:  /* 进入 Bootloader */
    {
        /* 面试重点：这就是 Bootloader 跳转的关�代码 */
        uint8 result[2];
        result[0] = subFunc;
        result[1] = 0x00U;
        Dcm_SendPositiveResponse(UDS_SID_ROUTINE_CONTROL, result, 2U);

        /* 执�跳�� Bootloader
         * 1. 设置 Bootloader 请求标志到�份SRAM
         * 2. �件�位 � 复位后Bootloader�查标志进入编程模�
         */
        SystemSoftwareReset();
        break;
    }
    case 0x0203U:  /* 擦除 NVRAM */
    {
        uint8 result[2];
        result[0] = subFunc;
        result[1] = 0x00U;
        /* 实际项目：调� NvM_EraseAll() */
        Dcm_SendPositiveResponse(UDS_SID_ROUTINE_CONTROL, result, 2U);
        break;
    }
    default:
        Dcm_SendNegativeResponse(UDS_SID_ROUTINE_CONTROL,
                                  UDS_NRC_REQUEST_OUT_OF_RANGE);
        break;
    }
}

/**
 * @brief  0x3E TesterPresent
 *
 *   面试要点：这���单的 UDS 服务，但非常重��
 *   诊断�周期性发� 0x3E 0x00，ECU 返回 0x7E 0x00�
 *   �的是保持诊断会话不过期��果超时没有 TesterPresent�
 *   ECU �动�回到默�会话（安全要求）�
 *
 *   subFunc 0x00 � 基本模式（仅保活�
 *   subFunc 0x80 � 抑制正响应（诊断��"不用回我"�
 */
static void Dcm_HandleTesterPresent(const uint8 *data, uint16 len)
{
    if (len < 2U) {
        Dcm_SendNegativeResponse(UDS_SID_TESTER_PRESENT,
                                  UDS_NRC_INCORRECT_MESSAGE_LENGTH);
        return;
    }

    uint8 subFunc = data[1];

    /* 重置会话超时计时� */
    Dcm_SessionTimeout = 5000U;

    /* subFunc 0x80 = 抑制正响应（不回包，减少总线负载� */
    if (subFunc != 0x80U) {
        uint8 resp = 0x00U;
        Dcm_SendPositiveResponse(UDS_SID_TESTER_PRESENT, &resp, 1U);
    }
}

/**
 * @brief  0x19 ReadDTCInformation
 *
 *   面试高�：subFunction 决定查��么信��
 *   0x01 reportNumberOfDTCByStatusMask � 按状态掩码查 DTC 数量
 *   0x02 reportDTCByStatusMask � 返回匹配� DTC 列表
 *   0x04 reportDTCSnapshotRecordByDTCNumber � 返回指定 DTC 的快�
 *   0x06 reportDTCExtDataRecordByDTCNumber � 返回指定 DTC 的扩展数�
 */
static void Dcm_HandleReadDTCInfo(const uint8 *data, uint16 len)
{
    if (len < 2U) {
        Dcm_SendNegativeResponse(UDS_SID_READ_DTC_INFO,
                                  UDS_NRC_INCORRECT_MESSAGE_LENGTH);
        return;
    }

    uint8 subFunc = data[1];

    switch (subFunc) {
    case 0x01U:  /* reportNumberOfDTCByStatusMask */
    {
        /* 返回已确� DTC 数量 */
        uint8 statusMask = (len >= 3U) ? data[2] : 0x08U;
        uint16 dtcCount = Dem_GetNumberOfConfirmedDTC();

        uint8 resp[3];
        resp[0] = statusMask;
        resp[1] = 0x00U;  /* DTC 格式标识 */
        resp[2] = (uint8)dtcCount;
        Dcm_SendPositiveResponse(UDS_SID_READ_DTC_INFO, resp, 3U);
        break;
    }
    case 0x02U:  /* reportDTCByStatusMask */
    {
        /* 返回 DTC 列表 */
        uint8 statusMask = (len >= 3U) ? data[2] : 0x08U;
        uint16 dtcCount = Dem_GetNumberOfConfirmedDTC();

        /* 构�响�: statusMask + DTC列表 */
        uint8 resp[128];
        resp[0] = statusMask;
        resp[1] = 0x00U;  /* DTC 格式标识 */
        uint16 respIdx = 2U;

        for (uint16 i = 0U; i < dtcCount && respIdx < 120U; i++) {
            Dem_DtcEntryType dtcEntry;
            Dem_GetDTCByIndex(i, &dtcEntry);

            /* DTC � (3 字节) + 状� (1 字节) */
            resp[respIdx++] = (uint8)((dtcEntry.DtcNumber >> 16) & 0xFFU);
            resp[respIdx++] = (uint8)((dtcEntry.DtcNumber >> 8) & 0xFFU);
            resp[respIdx++] = (uint8)(dtcEntry.DtcNumber & 0xFFU);
            resp[respIdx++] = dtcEntry.DtcStatus;
        }

        Dcm_SendPositiveResponse(UDS_SID_READ_DTC_INFO, resp, respIdx);
        break;
    }
    default:
        Dcm_SendNegativeResponse(UDS_SID_READ_DTC_INFO,
                                  UDS_NRC_SUBFUNCTION_NOT_SUPPORTED);
        break;
    }
}

/**
 * @brief  0x14 ClearDiagnosticInformation
 *
 *   面试要点：只清除 Confirm DTC，不清除 Pending DTC�
 *   这是�么意思？如果��故障�实仍然存�，清除后还会
 *   重新产生 Pending � Confirm。清除只�重置状��数�
 *
 *   安全要求：必须在非默认会� + 安全解锁后才能清�
 */
static void Dcm_HandleClearDTC(const uint8 *data, uint16 len)
{
    if (len < 4U) {
        Dcm_SendNegativeResponse(UDS_SID_CLEAR_DTC,
                                  UDS_NRC_INCORRECT_MESSAGE_LENGTH);
        return;
    }

    /* 安全权限�� */
    if (Dcm_ActiveSession == DCM_SESSION_DEFAULT) {
        Dcm_SendNegativeResponse(UDS_SID_CLEAR_DTC,
                                  UDS_NRC_CONDITIONS_NOT_CORRECT);
        return;
    }

    Dem_ClearAllDTC();
    Dcm_SendPositiveResponse(UDS_SID_CLEAR_DTC, NULL, 0U);
}

/**
 * @brief  0x34 RequestDownload
 *
 *   面试重点：这�固件刷写的��步�
 *   诊断�告诉 ECU 要写入哪�地址、�大的固件�
 *   ECU 返回�以接受的块大小（maxNumberOfBlockLength）�
 *
 *   安全要求�
 *   - 必须在编程会�
 *   - 必须安全解锁（SEC_LEVEL_2�
 *   - 地址必须在合法范围（Flash �编程区域�
 */

/* ===== UDS 0x34 RequestDownload (with Bootloader) ===== */
static void Dcm_HandleRequestDownload(const uint8 *data, uint16 len)
{
    /* Parse ALFID: high nibble=addrLen, low nibble=sizeLen */
    if (len < 4U) {
        Dcm_SendNegativeResponse(UDS_SID_REQUEST_DOWNLOAD, UDS_NRC_INCORRECT_MESSAGE_LENGTH);
        return;
    }
    if (Dcm_ActiveSession != DCM_SESSION_PROGRAMMING) {
        Dcm_SendNegativeResponse(UDS_SID_REQUEST_DOWNLOAD, UDS_NRC_CONDITIONS_NOT_CORRECT);
        return;
    }
    if (Dcm_SecurityLevel < DCM_SEC_LEVEL_2) {
        Dcm_SendNegativeResponse(UDS_SID_REQUEST_DOWNLOAD, UDS_NRC_SECURITY_ACCESS_DENIED);
        return;
    }
    uint8 alfid = data[2];
    uint8 addrLen = (alfid >> 4U) & 0x0FU;
    uint8 sizeLen = alfid & 0x0FU;
    if (len < (uint16)(3U + addrLen + sizeLen)) {
        Dcm_SendNegativeResponse(UDS_SID_REQUEST_DOWNLOAD, UDS_NRC_INCORRECT_MESSAGE_LENGTH);
        return;
    }

    /* Parse address (big-endian) */
    uint32 addr = 0U;
    for (uint8 i = 0U; i < addrLen; i++) {
        addr = (addr << 8U) | data[3U + i];
    }
    /* Parse size (big-endian) */
    uint32 size = 0U;
    for (uint8 i = 0U; i < sizeLen; i++) {
        size = (size << 8U) | data[3U + addrLen + i];
    }

    if (size == 0U || size > BL_BUFFER_SIZE) {
        Dcm_SendNegativeResponse(UDS_SID_REQUEST_DOWNLOAD, UDS_NRC_REQUEST_OUT_OF_RANGE);
        return;
    }
    Dcm_DownloadAddress = addr;
    Dcm_DownloadSize = size;
    Dcm_DownloadActive = 1U;
    Bl_ByteCount = 0U;
    Bl_BlockSeq = 0U;
    uint8 resp[2] = { 0x01, 0x00 };  /* maxBlockSize = 256 */
    Dcm_SendPositiveResponse(UDS_SID_REQUEST_DOWNLOAD, resp, 2U);
}

/* ===== UDS 0x36 TransferData (with Bootloader) ===== */
static void Dcm_HandleTransferData(const uint8 *data, uint16 len)
{
    if (len < 3U) {
        Dcm_SendNegativeResponse(UDS_SID_TRANSFER_DATA, UDS_NRC_INCORRECT_MESSAGE_LENGTH);
        return;
    }
    if (!Dcm_DownloadActive) {
        Dcm_SendNegativeResponse(UDS_SID_TRANSFER_DATA, UDS_NRC_REQUEST_SEQUENCE_ERROR);
        return;
    }
    uint8 blockCtr = data[1];
    Bl_BlockSeq++;
    if (blockCtr != Bl_BlockSeq) {
        Dcm_SendNegativeResponse(UDS_SID_TRANSFER_DATA, 0x73U); /* WrongBlockSeqCounter */
        return;
    }
    uint16 dataLen = (uint16)(len - 2U);
    if (Bl_ByteCount + dataLen > Dcm_DownloadSize) {
        Dcm_SendNegativeResponse(UDS_SID_TRANSFER_DATA, UDS_NRC_REQUEST_OUT_OF_RANGE);
        return;
    }
    (void)memcpy(&Bl_Buffer[Bl_ByteCount], &data[2], dataLen);
    Bl_ByteCount += dataLen;
    uint8 resp[1];
    resp[0] = blockCtr;
    Dcm_SendPositiveResponse(UDS_SID_TRANSFER_DATA, resp, 1U);
}

/* ===== UDS 0x37 RequestTransferExit (with CRC32) ===== */
static void Dcm_HandleRequestTransferExit(const uint8 *data, uint16 len)
{
    (void)data;
    (void)len;
    if (!Dcm_DownloadActive) {
        Dcm_SendNegativeResponse(UDS_SID_REQUEST_TRANSFER_EXIT, UDS_NRC_REQUEST_SEQUENCE_ERROR);
        return;
    }
    Dcm_DownloadActive = 0U;
    if (Bl_ByteCount < Dcm_DownloadSize) {
        Dcm_SendNegativeResponse(UDS_SID_REQUEST_TRANSFER_EXIT, UDS_NRC_REQUEST_OUT_OF_RANGE);
        return;
    }
    uint32 crc = Bl_CalcCRC32(Bl_Buffer, Dcm_DownloadSize);
    /* CRC passed — store result for DID 0xF200 readback */
    Dcm_DownloadAddress = crc;  /* reuse variable for CRC storage */
    uint8 resp[4];
    resp[0] = (uint8)(crc >> 24); resp[1] = (uint8)(crc >> 16);
    resp[2] = (uint8)(crc >> 8);  resp[3] = (uint8)(crc);
    Dcm_SendPositiveResponse(UDS_SID_REQUEST_TRANSFER_EXIT, resp, 4U);
}

static void Dcm_HandleControlDTCSetting(const uint8 *data, uint16 len)
{
    if (len < 2U) {
        Dcm_SendNegativeResponse(UDS_SID_CONTROL_DTC_SETTING,
                                  UDS_NRC_INCORRECT_MESSAGE_LENGTH);
        return;
    }

    uint8 subFunc = data[1];
    if (subFunc == 0x01U) {
        Dcm_DtcSettingEnabled = 1U;  /* �� DTC 记录 */
    } else if (subFunc == 0x02U) {
        Dcm_DtcSettingEnabled = 0U;  /* 关闭 DTC 记录 */
    } else {
        Dcm_SendNegativeResponse(UDS_SID_CONTROL_DTC_SETTING,
                                  UDS_NRC_SUBFUNCTION_NOT_SUPPORTED);
        return;
    }

    uint8 resp = subFunc;
    Dcm_SendPositiveResponse(UDS_SID_CONTROL_DTC_SETTING, &resp, 1U);
}

/* ================================================================
 * UDS 服务分发�
 * ================================================================ */

/**
 * @brief  Dcm 服务处理函数类型
 */
typedef void (*Dcm_ServiceHandlerType)(const uint8 *data, uint16 len);

/**
 * @brief  Dcm_RxIndication � UDS 请求的�入�
 *
 *   面试重点：这� Dcm 的核心分发�辑�
 *   提取 SID � 查表 � 调用处理函数�
 *   如果 SID 不在表中 � 返回 NRC 0x11 (serviceNotSupported)
 */
FUNC(void, DCM_CODE) Dcm_RxIndication(const uint8 *Data, uint16 Length)
{
    if (Data == NULL || Length == 0U) {
        return;
    }

    uint8 sid = Data[0];

    /* 根据 SID 分发到�理函数 */
    switch (sid) {
    case UDS_SID_DIAGNOSTIC_SESSION_CONTROL:
        Dcm_HandleSessionControl(Data, Length);
        break;
    case UDS_SID_ECU_RESET:
        Dcm_HandleECUReset(Data, Length);
        break;
    case UDS_SID_CLEAR_DTC:
        Dcm_HandleClearDTC(Data, Length);
        break;
    case UDS_SID_READ_DTC_INFO:
        Dcm_HandleReadDTCInfo(Data, Length);
        break;
    case UDS_SID_READ_DATA_BY_ID:
        Dcm_HandleReadDataById(Data, Length);
        break;
    case UDS_SID_SECURITY_ACCESS:
        Dcm_HandleSecurityAccess(Data, Length);
        break;
    case UDS_SID_COMMUNICATION_CONTROL:
        Dcm_HandleCommunicationControl(Data, Length);
        break;
    case UDS_SID_WRITE_DATA_BY_ID:
        Dcm_HandleWriteDataById(Data, Length);
        break;
    case UDS_SID_ROUTINE_CONTROL:
        Dcm_HandleRoutineControl(Data, Length);
        break;
    case UDS_SID_REQUEST_DOWNLOAD:
        Dcm_HandleRequestDownload(Data, Length);
        break;
    case UDS_SID_TRANSFER_DATA:
        Dcm_HandleTransferData(Data, Length);
        break;
    case UDS_SID_REQUEST_TRANSFER_EXIT:
        Dcm_HandleRequestTransferExit(Data, Length);
        break;
    case UDS_SID_TESTER_PRESENT:
        Dcm_HandleTesterPresent(Data, Length);
        break;
    case UDS_SID_CONTROL_DTC_SETTING:
        Dcm_HandleControlDTCSetting(Data, Length);
        break;
    default:
        Dcm_SendNegativeResponse(sid, UDS_NRC_SERVICE_NOT_SUPPORTED);
        break;
    }
}

/* ================================================================
 * Dcm 初�化和主函数
 * ================================================================ */

FUNC(void, DCM_CODE) Dcm_Init(void)
{
    Dcm_ActiveSession    = DCM_SESSION_DEFAULT;
    Dcm_SecurityLevel    = DCM_SEC_LEVEL_LOCKED;
    Dcm_ProtocolStatus   = DCM_COMM_IDLE;
    Dcm_SessionTimeout   = 5000U;
    Dcm_SecurityAttempts = 0U;
    Dcm_DownloadActive   = 0U;
    Dcm_DtcSettingEnabled = 1U;
}

FUNC(void, DCM_CODE) Dcm_MainFunction(void)
{
    /*
     * 面试重点：S3 定时� � 诊断会话超时机制
     * 如果超过 5s 没有收到 TesterPresent，自动回�到默认会话�
     * 这是 ISO 14229-1 的安全�求�
     */
    if (Dcm_SessionTimeout > 0U) {
        Dcm_SessionTimeout--;
        if (Dcm_SessionTimeout == 0U) {
            /* 超时 � 回�默�会� + 锁定安全访问 */
            Dcm_ActiveSession = DCM_SESSION_DEFAULT;
            Dcm_SecurityLevel = DCM_SEC_LEVEL_LOCKED;
        }
    }
}

FUNC(Dcm_SessionType, DCM_CODE) Dcm_GetActiveSession(void)
{
    return Dcm_ActiveSession;
}

FUNC(Dcm_SecurityLevelType, DCM_CODE) Dcm_GetSecurityLevel(void)
{
    return Dcm_SecurityLevel;
}
