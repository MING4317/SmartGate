/**
 * @file    Std_Types.h
 * @brief   标准类型定义 — 参考 AUTOSAR SWS_StdTypes
 *
 * 【面试知识点】
 *   AUTOSAR 要求所有基本类型统一用 uint8/uint16/sint8 等别名，
 *   不允许直接用 uint8_t。原因：
 *   1. 跨编译器兼容 — GCC/IAR/Tasking/GreenHills 的 stdint 实现不同
 *   2. 跨平台兼容 — TriCore 的 int 和 Cortex-M 的 int 可能不同
 *   3. MISRA-C 规范要求 — 明确位宽有助于避免溢出
 *
 *   Std_ReturnType (E_OK/E_NOT_OK) 是整个 BSW 的统一返回值类型。
 *   面试官问"你的函数返回什么"时，说 E_OK/E_NOT_OK 而不是 0/1，
 *   说明你真的看过 AUTOSAR 代码。
 */

#ifndef STD_TYPES_H
#define STD_TYPES_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* ================================================================
 * 标准数据类型（AUTOSAR 命名规范）
 *   命名规则：uint8 = unsigned 8-bit，sint16 = signed 16-bit
 *   面试时可以提：这是 AUTOSAR SWS_StdTypes 的简化实现
 * ================================================================ */

typedef uint8_t   uint8;    /**< 无符号 8 位  — 范围 0..255        */
typedef uint16_t  uint16;   /**< 无符号 16 位 — 范围 0..65535      */
typedef uint32_t  uint32;   /**< 无符号 32 位 — 范围 0..4,294,967,295 */
typedef uint64_t  uint64;   /**< 无符号 64 位                      */

typedef int8_t    sint8;    /**< 有符号 8 位  — 范围 -128..127     */
typedef int16_t   sint16;   /**< 有符号 16 位 — 范围 -32768..32767 */
typedef int32_t   sint32;   /**< 有符号 32 位                      */
typedef int64_t   sint64;   /**< 有符号 64 位                      */

typedef float     float32;  /**< 单精度浮点                         */
typedef double    float64;  /**< 双精度浮点                         */

/* ================================================================
 * 标准返回值（所有 BSW 模块统一使用）
 *   E_OK    = 操作成功 (0x00)
 *   E_NOT_OK = 操作失败 (0x01)
 *
 *   为什么 E_OK 是 0 而不是 1？
 *   答：历史惯例 + ARM 条件码。0 对应 ARM EQ 标志，
 *       许多编译器对 ret == 0 的优化更好。
 * ================================================================ */
typedef uint8 Std_ReturnType;
#define E_OK      (0x00U)
#define E_NOT_OK  (0x01U)

/* ================================================================
 * 标准宏（AUTOSAR 标配）
 * ================================================================ */
#ifndef STATUSTYPE
#define STATUSTYPE  Std_ReturnType
#endif

#define STD_HIGH    (0x01U)  /**< 物理高电平 — 对应 Dio_LevelType */
#define STD_LOW     (0x00U)  /**< 物理低电平                        */

#define STD_ACTIVE  (0x01U)  /**< 逻辑激活（如 DTC 生效）           */
#define STD_IDLE    (0x00U)  /**< 逻辑空闲                          */

#define STD_ON      (0x01U)
#define STD_OFF     (0x00U)

/* ================================================================
 * 空指针定义
 * ================================================================ */
#ifndef NULL_PTR
#define NULL_PTR    ((void *)0)
#endif

/*
 * AUTOSAR 编译器抽象宏 — 编译器厂商无关的声明方式
 *   FUNC(ret, memclass)  →  声明函数返回值
 *   P2VAR(type, memclass, ptrclass)  →  声明指针
 *
 *   面试能讲：这些宏在 AUTOSAR 中是强制使用的，目的是实现
 *   "一次编写，多编译器编译"。虽在我们的项目中只是透传，但
 *   代码风格已经和 AUTOSAR 接轨。
 */
#define FUNC(rettype, memclass)  rettype
#define P2VAR(ptrtype, memclass, ptrclass)  ptrtype *

#endif /* STD_TYPES_H */
