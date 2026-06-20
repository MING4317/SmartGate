/**
 * @file    Dem.h
 * @brief   Diagnostic Event Manager — DTC 故障管理 (ISO 14229-1)
 *
 * 【面试必考 — DTC 状态字节】
 *   每个 DTC 带 8 位状态，bit 定义：
 *   bit0: testFailed — 当前检测到故障
 *   bit1: testFailedThisOperationCycle — 本上电周期内发生过故障
 *   bit2: pendingDTC — 待确认故障（去抖中）
 *   bit3: confirmedDTC — 已确认故障（可被 0x19 读到）
 *   bit4: testNotCompletedSinceLastClear — 上次清除后未完成测试
 *   bit5: testFailedSinceLastClear — 上次清除后有过故障
 *   bit6: testNotCompletedThisOperationCycle — 本周期未完成测试
 *   bit7: warningIndicatorRequested — 请求亮 MIL 故障灯
 *
 *   【面试官："pendingDTC 和 confirmedDTC 的区别？"】
 *   答：故障刚出现时是 pending（去抖中），只有持续一段时间
 *       （去抖通过）才变成 confirmed。这是防抖机制，
 *       避免瞬时噪声/干扰产生误报。confirmed 的 DTC
 *       才能被诊断仪通过 0x19 服务读到。
 *
 *   DTC 格式（3 字节）：
 *   高 2 位 = 格式标识（00=ISO 14229-1）
 *   中 2 位 = 类别（00=PCBU 动力/底盘/车身）
 *   中 12 位 = DTC 编号（0x000-0xFFF）
 *   低 8 位 = 故障类型
 *
 *   示例：0x500113
 *   = 00 01 000000010001 00010011
 *   → ISO 格式, PCBU类别, 编号 0x011, 类型 0x13(电压过低)
 */

#ifndef DEM_H
#define DEM_H

#include "Common/Std_Types.h"
#include "Common/Compiler.h"

/* DTC 状态位 */
#define DEM_DTC_STATUS_TEST_FAILED                      (0x01U)
#define DEM_DTC_STATUS_TEST_FAILED_THIS_OPERATION_CYCLE (0x02U)
#define DEM_DTC_STATUS_PENDING_DTC                      (0x04U)
#define DEM_DTC_STATUS_CONFIRMED_DTC                    (0x08U)
#define DEM_DTC_STATUS_TEST_NOT_COMPLETED_SINCE_LAST_CLEAR (0x10U)
#define DEM_DTC_STATUS_TEST_FAILED_SINCE_LAST_CLEAR     (0x20U)
#define DEM_DTC_STATUS_TEST_NOT_COMPLETED_THIS_CYCLE    (0x40U)
#define DEM_DTC_STATUS_WARNING_INDICATOR_REQUESTED      (0x80U)

/* 去抖方式 */
typedef enum {
    DEM_DEBOUNCE_NONE       = 0x00U,  /* 无去抖 — 立即确认 */
    DEM_DEBOUNCE_TIME_BASED = 0x01U,  /* 基于时间 — 持续Xms */
    DEM_DEBOUNCE_COUNT_BASED= 0x02U   /* 基于计数 — 连续N次 */
} Dem_DebounceType;

/* DTC 条目 */
typedef struct {
    uint32  DtcNumber;          /* 完整 24 位 DTC 码    */
    uint8   DtcStatus;          /* DTC 状态字节          */
    uint32  OccurrenceTime;     /* 首次发生时间戳(ms)   */
    uint32  FaultData;          /* 故障快照数据          */
} Dem_DtcEntryType;

/* 故障事件 */
typedef uint16 Dem_EventIdType;

#define DEM_MAX_DTC_ENTRIES     16U

/* ================================================================
 * API
 * ================================================================ */

FUNC(void, DEM_CODE) Dem_Init(void);

/**
 * @brief  报告故障事件状态
 *   @param EventId 事件 ID
 *   @param Status  0=故障消失, 1=故障发生
 */
FUNC(Std_ReturnType, DEM_CODE) Dem_SetEventStatus(Dem_EventIdType EventId, uint8 Status);

FUNC(uint16, DEM_CODE) Dem_GetNumberOfConfirmedDTC(void);
FUNC(void, DEM_CODE) Dem_GetDTCByIndex(uint16 Index, Dem_DtcEntryType *DtcEntry);
FUNC(void, DEM_CODE) Dem_ClearAllDTC(void);
FUNC(void, DEM_CODE) Dem_MainFunction(void);

#endif /* DEM_H */
