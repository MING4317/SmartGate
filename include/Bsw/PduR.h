/**
 * @file    PduR.h
 * @brief   PDU Router — 协议数据单元路由
 *
 * 【面试知识点 — 为什么要 PduR？】
 *   面试官："为什么不让 Dcm 直接调用 CanTp？多一层不是浪费吗？"
 *   答：
 *   1. 解耦：Dcm 不需要知道下面是 CAN 还是 LIN 还是以太网(DoIP)。
 *      PduR 把传输协议对上屏蔽，换一种总线不需要改 Dcm 代码。
 *   2. 复用：多个诊断协议可以共享同一个 CanTp 实例。
 *      PduR 根据协议类型路由到不同的上层。
 *   3. 网关场景：网关 ECU 的 PduR 可以把 CAN 诊断请求路由
 *      到 LIN 子网或其他 CAN 通道。
 *   4. 安全：PduR 可以做第一层安全检查（如过滤非授权的 CAN ID）。
 *
 *   在 AUTOSAR CP 中，PduR 是一个独立的 BSW 模块。
 *   我们这里实现简化版：路由 CanTp ↔ Dcm。
 *
 *   实际项目中 PduR 的路由表由 EB tresos 工具生成配置代码。
 */

#ifndef PDUR_H
#define PDUR_H

#include "Common/Std_Types.h"
#include "Common/Compiler.h"

/* ================================================================
 * PduR 路由路径定义
 *
 *   面试：这是 AUTOSAR 中的 PduR Routing Path。
 *   每个路径定义了 「源模块 → 目标模块」 的映射。
 * ================================================================ */

/* 路由路径 ID */
typedef enum {
    PDUR_PATH_CANTP_TO_DCM = 0x00U,  /* CanTp 接收 → 投递给 Dcm */
    PDUR_PATH_DCM_TO_CANTP = 0x01U   /* Dcm 发送 → 投递给 CanTp */
} PduR_RoutingPathType;

/* ================================================================
 * API 函数声明
 * ================================================================ */

/**
 * @brief  PduR 初始化 — 注册各模块之间的回调
 *   把 CanTp 的 RxIndication 连接到 Dcm 的处理函数，
 *   这样 CanTp 收到完整诊断报文后就能路由到 Dcm 处理。
 */
FUNC(void, PDUR_CODE) PduR_Init(void);

/**
 * @brief  PduR 发送 — Dcm 组装好响应后调用此函数发送
 *   PduR 负责把数据交给正确的传输层（CanTp）
 *   @param data   待发送数据
 *   @param length 数据长度
 *   @return E_OK / E_NOT_OK
 */
FUNC(Std_ReturnType, PDUR_CODE) PduR_Transmit(const uint8 *data, uint16 length);

#endif /* PDUR_H */
