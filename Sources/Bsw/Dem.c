/**
 * @file    Dem.c
 * @brief   DTC 故障管理实现 — 去抖、存储、老化
 *
 * 【面试核心 — DTC 生命周期】
 *
 *   故障检测 → 去抖 → Pending → Confirmed → 老化清除
 *
 *   去抖 (Debounce)：
 *   - 故障出现后不能立即确认为 DTC（可能是瞬时噪声）
 *   - 需要持续检测到故障一段时间（基于时间）或连续多次（基于计数）
 *   - 去抖通过后才置位 pendingDTC 和 confirmedDTC
 *
 *   老化 (Aging)：
 *   - confirmedDTC 不会永久存在
 *   - 如果故障消失（testFailed==0），经过一定次数的操作循环后自动清除
 *   - 这是 ISO 14229-1 的要求
 *
 *   面试官："你的 Dem 怎么存储 DTC？"
 *   答：简单方案存 RAM（本项目）；量产方案存 DataFlash（S32K148 有 64KB
 *       FlexNVM），配合 NvM 模块提供断电保持。
 */

#include "Bsw/Dem.h"
#include <string.h>

/* ================================================================
 * 内部数据结构
 * ================================================================ */

/* 事件配置表 — 定义每个 Event 的去抖参数 */
typedef struct {
    Dem_EventIdType  EventId;
    uint32           DtcNumber;
    Dem_DebounceType DebounceType;
    uint16           DebounceThreshold;  /* 去抖阈值(ms 或 次数) */
    uint16           DebounceCounter;    /* 当前去抖计数 */
    uint8            Active;             /* 当前是否有故障 */
} Dem_EventConfigType;

#define DEM_MAX_EVENTS          8U

/* 预定义事件 */
static Dem_EventConfigType Dem_EventTable[DEM_MAX_EVENTS] = {
    /* EventId,  DTC码,     去抖方式,              阈值, 计数, 激活 */
    { 0x0001U, 0x500113U, DEM_DEBOUNCE_COUNT_BASED, 3U,  0U, 0U }, /* 电压过低 */
    { 0x0002U, 0x500213U, DEM_DEBOUNCE_COUNT_BASED, 3U,  0U, 0U }, /* 电压过高 */
    { 0x0003U, 0x900101U, DEM_DEBOUNCE_COUNT_BASED, 5U,  0U, 0U }, /* CAN通信故障 */
    { 0x0004U, 0x500314U, DEM_DEBOUNCE_TIME_BASED,  200U, 0U, 0U }, /* 温度过高 */
    { 0x0005U, 0x500414U, DEM_DEBOUNCE_TIME_BASED,  200U, 0U, 0U }, /* 传感器故障 */
};

/* DTC 存储表 — 存放已确认的 DTC */
static Dem_DtcEntryType Dem_DtcTable[DEM_MAX_DTC_ENTRIES];
static uint16           Dem_DtcCount = 0U;

/* 全局计数器（模拟时间基准，在 MainFunction 中递增） */
static uint32 Dem_TickCounter = 0U;

/* ================================================================
 * 公共 API 实现
 * ================================================================ */

FUNC(void, DEM_CODE) Dem_Init(void)
{
    Dem_DtcCount = 0U;
    Dem_TickCounter = 0U;
    (void)memset(Dem_DtcTable, 0, sizeof(Dem_DtcTable));

    /* 初始化事件表 */
    for (uint8 i = 0U; i < DEM_MAX_EVENTS; i++) {
        Dem_EventTable[i].DebounceCounter = 0U;
        Dem_EventTable[i].Active = 0U;
    }
}

/**
 * @brief  Dem_SetEventStatus — 报告故障状态
 *
 *   应用层（如 BMS 检测任务）调用此函数通知 Dem：
 *   "事件 X 发生了" 或 "事件 X 消失了"。
 *
 *   面试可以讲的去抖逻辑：
 *   - 基于计数去抖：每调用一次 SetEventStatus(status=1) 计数+1，
 *     达标后设置 confirmedDTC。status=0 时计数清零。
 *   - 基于时间去抖：在 MainFunction 中每 tick 计数+1，
 *     达标后确认。status=0 时计数递减直到清零。
 *
 *   为什么需要去抖？
 *   答：防止瞬时噪声产生 DTC 误报。例如 ADC 采样的一瞬间
 *       尖峰导致电压读数偏高，不能立即报告"过压故障"。
 */
FUNC(Std_ReturnType, DEM_CODE) Dem_SetEventStatus(Dem_EventIdType EventId, uint8 Status)
{
    /* 查找事件 */
    Dem_EventConfigType *event = NULL;
    for (uint8 i = 0U; i < DEM_MAX_EVENTS; i++) {
        if (Dem_EventTable[i].EventId == EventId) {
            event = &Dem_EventTable[i];
            break;
        }
    }
    if (event == NULL) {
        return E_NOT_OK;
    }

    if (Status == 1U) {
        /* 故障发生 */
        event->Active = 1U;

        /* 基于计数的去抖 */
        if (event->DebounceType == DEM_DEBOUNCE_COUNT_BASED) {
            event->DebounceCounter++;
            if (event->DebounceCounter >= event->DebounceThreshold) {
                /* 去抖通过 → 设置 DTC 状态位 */
                /* testFailed + pendingDTC + confirmedDTC */
                uint8 dtcStatus = DEM_DTC_STATUS_TEST_FAILED |
                                  DEM_DTC_STATUS_TEST_FAILED_THIS_OPERATION_CYCLE |
                                  DEM_DTC_STATUS_PENDING_DTC |
                                  DEM_DTC_STATUS_CONFIRMED_DTC |
                                  DEM_DTC_STATUS_TEST_FAILED_SINCE_LAST_CLEAR;

                /* 查找是否已有此 DTC，有则更新，无则新增 */
                uint8 found = 0U;
                for (uint16 i = 0U; i < Dem_DtcCount; i++) {
                    if (Dem_DtcTable[i].DtcNumber == event->DtcNumber) {
                        Dem_DtcTable[i].DtcStatus = dtcStatus;
                        Dem_DtcTable[i].OccurrenceTime = Dem_TickCounter;
                        found = 1U;
                        break;
                    }
                }
                if (!found && Dem_DtcCount < DEM_MAX_DTC_ENTRIES) {
                    Dem_DtcTable[Dem_DtcCount].DtcNumber      = event->DtcNumber;
                    Dem_DtcTable[Dem_DtcCount].DtcStatus      = dtcStatus;
                    Dem_DtcTable[Dem_DtcCount].OccurrenceTime = Dem_TickCounter;
                    Dem_DtcTable[Dem_DtcCount].FaultData      = 0U;
                    Dem_DtcCount++;
                }
            }
        }
    } else {
        /* 故障消失 */
        event->Active = 0U;

        if (event->DebounceType == DEM_DEBOUNCE_COUNT_BASED) {
            event->DebounceCounter = 0U;  /* 重置去抖计数 */
        }

        /* 清除 testFailed 位（但 confirmed 不清，等老化） */
        for (uint16 i = 0U; i < Dem_DtcCount; i++) {
            if (Dem_DtcTable[i].DtcNumber == event->DtcNumber) {
                Dem_DtcTable[i].DtcStatus &= (uint8)(~DEM_DTC_STATUS_TEST_FAILED);
                break;
            }
        }
    }

    return E_OK;
}

FUNC(uint16, DEM_CODE) Dem_GetNumberOfConfirmedDTC(void)
{
    uint16 count = 0U;
    for (uint16 i = 0U; i < Dem_DtcCount; i++) {
        if (Dem_DtcTable[i].DtcStatus & DEM_DTC_STATUS_CONFIRMED_DTC) {
            count++;
        }
    }
    return count;
}

FUNC(void, DEM_CODE) Dem_GetDTCByIndex(uint16 Index, Dem_DtcEntryType *DtcEntry)
{
    if (DtcEntry != NULL && Index < Dem_DtcCount) {
        (void)memcpy(DtcEntry, &Dem_DtcTable[Index], sizeof(Dem_DtcEntryType));
    }
}

FUNC(void, DEM_CODE) Dem_ClearAllDTC(void)
{
    Dem_DtcCount = 0U;
    (void)memset(Dem_DtcTable, 0, sizeof(Dem_DtcTable));

    /* 重置所有事件状态 */
    for (uint8 i = 0U; i < DEM_MAX_EVENTS; i++) {
        Dem_EventTable[i].DebounceCounter = 0U;
    }
}

/**
 * @brief  Dem_MainFunction — 周期性调用
 *
 *   面试要点：这里是"老化"逻辑的实现位置。
 *   "老化 Aging"：如果一个 confirmedDTC 连续 N 个操作循环
 *   都没有再出现（testFailed==0），则自动从 DTC 表中移除。
 *   这是 ISO 14229-1 的要求——DTC 不应永久保留。
 */
FUNC(void, DEM_CODE) Dem_MainFunction(void)
{
    Dem_TickCounter++;

    /* 基于时间的去抖处理 */
    for (uint8 i = 0U; i < DEM_MAX_EVENTS; i++) {
        Dem_EventConfigType *event = &Dem_EventTable[i];

        if (event->Active && event->DebounceType == DEM_DEBOUNCE_TIME_BASED) {
            event->DebounceCounter++;
            if (event->DebounceCounter >= event->DebounceThreshold) {
                /* 时间去抖通过 → 确认 DTC */
                uint8 dtcStatus = DEM_DTC_STATUS_TEST_FAILED |
                                  DEM_DTC_STATUS_CONFIRMED_DTC |
                                  DEM_DTC_STATUS_TEST_FAILED_SINCE_LAST_CLEAR;

                uint8 found = 0U;
                for (uint16 j = 0U; j < Dem_DtcCount; j++) {
                    if (Dem_DtcTable[j].DtcNumber == event->DtcNumber) {
                        Dem_DtcTable[j].DtcStatus = dtcStatus;
                        found = 1U;
                        break;
                    }
                }
                if (!found && Dem_DtcCount < DEM_MAX_DTC_ENTRIES) {
                    Dem_DtcTable[Dem_DtcCount].DtcNumber      = event->DtcNumber;
                    Dem_DtcTable[Dem_DtcCount].DtcStatus      = dtcStatus;
                    Dem_DtcTable[Dem_DtcCount].OccurrenceTime = Dem_TickCounter;
                    Dem_DtcCount++;
                }
            }
        } else if (!event->Active && event->DebounceCounter > 0U) {
            /* 故障消失，去抖计数递减（滞后） */
            event->DebounceCounter--;
        }
    }

    /*
     * 老化处理 — 每 1000 tick 运行一次
     *   对未激活的 DTC，逐步移除其 confirmed 状态。
     *   简化实现：直接跳过，实际项目配合 NvM 存储。
     */
}
