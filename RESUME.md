## 简历项目描述（直接复制粘贴）

### 智能车载通信网关 — SmartGate
*NXP S32K148 | FreeRTOS | CAN | UDS (ISO 14229-1) | Bootloader | Python*

- 在车规级 S32K148（Cortex-M4F @112MHz, ISO 26262 ASIL-B）平台上，参照 AUTOSAR Classic Platform 分层架构，实现完整 CAN 通信栈（CanIf/CanTp/PduR 三层解耦）与 UDS 诊断协议栈（ISO 14229-1），支持 14 项诊断服务及 DTC 故障管理（去抖/确认/老化生命周期）
- 基于 ISO 15765-2 实现 CAN 传输层多帧分段重组状态机（SF/FF/CF/FC 四帧类型），支持流控参数协商(BS/STmin)，配合 PduR 路由层实现协议栈上下层回调解耦
- 实现 Seed-Key 挑战应答安全访问机制，三级安全级别（Locked/Level1/Level2），编程会话与安全解锁双因子保护，并实现 0x34/0x36/0x37+CRC32 固件刷写流程
- 设计 7 任务 FreeRTOS 实时调度架构（CanIf→CanTp→Dcm→Dem→App），采用中断上半部+任务下半部模式处理 CAN 实时数据，满足 UDS P2/P2* 响应时间约束
- 开发 Python 串口-CAN-UDS 实时监控上位机，支持 UDS 响应自动解码、DID 解析与 CRC32 交叉验证

---

## 面试常见追问准备

**Q: CanIf 和 CAN Driver 有什么区别？**
A: CAN Driver 只操作硬件寄存器收发报文。CanIf 负责管理多路 HOH（Hardware Object Handle）、按 CAN ID 路由到不同上层（诊断走 CanTp，普通报文直接投递），是纯硬件操作和带管理逻辑的抽象层之间的桥梁。

**Q: 为什么需要 PduR 层？不让 Dcm 直接调用 CanTp？**
A: 解耦。如果后续要支持 DoIP（UDS over Ethernet），Dcm 只调用 PduR，PduR 根据配置选择 CanTp 还是 DoIP_Tp。Dcm 不需要改一行代码。这是开闭原则（对扩展开放，对修改关闭）。

**Q: DTC 的 pendingDTC 和 confirmedDTC 有什么区别？**
A: 故障刚出现时是 pending（去抖中），持续一段时间（或连续多次检测到）才变成 confirmed。这是防抖机制，避免瞬时噪声误报。0x19 诊断仪只能读到 confirmed 的 DTC。

**Q: 0x34 下载时地址/长度格式怎么处理？**
A: 通过 ALFID 字节动态解析。高 4 位 = 地址字节数，低 4 位 = 长度字节数。支持 1/2/4 字节格式，适配不同下载场景。

**Q: CRC32 为什么选 IEEE 802.3 多项式？**
A: 这是车规级常用标准。可检测所有单/双/奇数位错误及 ≤32bit 突发错误。实际量产项目用 SHA256+ECDSA 签名，CRC32 是快速完整性校验的第一关。
