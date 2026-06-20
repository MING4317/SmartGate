/**
 * @file    PduR.c
 * @brief   PDU Router 实现 — CanTp ↔ Dcm 之间的报文路由
 *
 * 【面试可以讲的架构决策】
 *   为什么 PduR 不做数据处理，只做路由？
 *   答：这是"单一职责原则"。PduR 的职责就是转发，
 *       数据处理交给 Dcm，传输交给 CanTp。
 *       如果 PduR 也开始解析 UDS 报文，那就违反了分层原则，
 *       上层协议变了（如 UDS→OBD）PduR 也得改。
 *
 *   回调链全景图：
 *   CAN IRQ → CanIf 轮询 → CanIf_RxIndication → CanTp_RxHandler
 *   → (收齐多帧后) CanTp_RxCallback → PduR_CantpRxIndication
 *   → Dcm_RxIndication → Dcm 解析 SID → 组装响应 → PduR_Transmit
 *   → CanTp_Transmit → 分段发送 → CAN 硬件
 */

#include "Bsw/PduR.h"
#include "Bsw/CanTp.h"
#include "Bsw/Dcm.h"
#include <string.h>

/* ================================================================
 * CanTp 回调实现 — CanTp 收齐完整报文后调用此函数
 * ================================================================ */

/**
 * @brief  CanTp 接收回调 — 路由到 Dcm
 *   CanTp 收齐完整诊断报文后，通过此函数交给 Dcm 处理
 */
static void PduR_CantpRxIndication(uint16 PduId,
                                    const uint8 *DataPtr, uint16 Length)
{
    /* 路由到 Dcm — Dcm 解析 UDS SID 并处理 */
    UNUSED_PARAM(PduId);
    Dcm_RxIndication(DataPtr, Length);
}

/**
 * @brief  CanTp 发送确认回调
 */
static void PduR_CantpTxConfirmation(uint16 PduId)
{
    UNUSED_PARAM(PduId);
    /* 发送完成，当前不需要额外处理 */
}

/* ================================================================
 * 公共 API 实现
 * ================================================================ */

FUNC(void, PDUR_CODE) PduR_Init(void)
{
    /*
     * 核心操作：建立 CanTp → Dcm 的回调链
     *
     * 面试要点 — 这是典型的"发布-订阅"模式：
     *   CanTp 不关心谁在接收数据，只负责提供注册接口。
     *   PduR 在初始化时把 Dcm 的处理函数注册到 CanTp。
     *   报文到达 → CanTp 触发回调 → PduR → Dcm。
     *
     *   这样如果要换传输层（比如换成 LIN），
     *   只需要改 PduR_Init 中的注册逻辑，Dcm 不受影响。
     */
    CanTp_RegisterRxIndication(PduR_CantpRxIndication);
    CanTp_RegisterTxConfirmation(PduR_CantpTxConfirmation);
}

FUNC(Std_ReturnType, PDUR_CODE) PduR_Transmit(const uint8 *data, uint16 length)
{
    /*
     * Dcm 组装好 UDS 响应报文后，调用此函数发送。
     * PduR 把数据交给 CanTp，CanTp 负责分段(如需要)。
     *
     * 面试官追问："为什么不直接从 Dcm 调用 CanTp？"
     * 答：如果要支持 DoIP (UDS over Ethernet)，Dcm 调用 PduR，
     *     PduR 根据配置决定走 CanTp 还是 DoIP_Tp。
     *     如果 Dcm 直连 CanTp，换传输协议就得改 Dcm 代码，
     *     这违反了开闭原则（对扩展开放，对修改关闭）。
     */
    return CanTp_Transmit(data, length);
}
