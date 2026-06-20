/**
 * @file    Compiler.h
 * @brief   编译器适配 — 参考 AUTOSAR Compiler.h 规范
 *
 * 【面试知识点】
 *   汽车电子软件可能要在多个编译器上编译：
 *   - GCC (S32DS 内置)
 *   - IAR (很多 Tier-1 用 IAR for ARM)
 *   - Tasking (Infineon TriCore 常用)
 *   - GreenHills (高端项目用)
 *
 *   AUTOSAR 定义了一套编译器抽象宏来屏蔽差异。
 *   面试官看到你用 FUNC() / VAR() / P2CONST() 宏，
 *   就知道你接触过 AUTOSAR 代码风格。
 *
 *   MISRA-C:2012 知识点：
 *   - LOCAL_INLINE (static inline) 比函数宏安全，因为有类型检查
 *   - ARRAY_SIZE 宏用 sizeof 除法，比 #define 硬编码安全
 *   - 位操作宏 SET_BIT/CLEAR_BIT 避免直接移位运算（MISRA 规则 12.2）
 */

#ifndef COMPILER_H
#define COMPILER_H

/* ================================================================
 * 编译器识别
 * ================================================================ */
#if defined(__GNUC__)
    /* GCC / S32DS 内置 GCC */
    #define COMPILER_GCC
#elif defined(__IAR_SYSTEMS_ICC__)
    #define COMPILER_IAR
#elif defined(__TASKING__)
    #define COMPILER_TASKING
#else
    #define COMPILER_UNKNOWN
#endif

/* ================================================================
 * 存储类修饰符（Storage Class Specifiers）
 *
 * AUTOSAR 用宏来描述变量/常量的存储位置：
 *   VAR(uint8, AUTOMATIC) myVar;      → 栈上变量
 *   CONST(uint8, CONST) myConst;      → 常量
 *   P2VAR(uint8, AUTOMATIC) myPtr;    → 指针
 *
 *   面试官问"为什么要用宏包一层？"
 *   答：某些嵌入式编译器支持 __flash 关键字把常量放到 Flash 段，
 *       用宏可以在不改代码的情况下切换编译器。
 * ================================================================ */

/* 普通变量声明 */
#define VAR(type, memclass)         type
#define AUTOMATIC                   /* 栈上自动变量 */

/* 常量 — IAR 支持 __flash 把 const 放到 ROM */
#if defined(COMPILER_IAR)
    #define CONST(type, memclass)       __flash const type
#else
    #define CONST(type, memclass)       const type
#endif

/* 指针声明 */
#define P2VAR(ptrtype, memclass, ptrclass)  ptrtype *
#define P2CONST(ptrtype, memclass, ptrclass)  const ptrtype *

/* 函数声明修饰 — AUTOSAR 风格 */
#define FUNC(rettype, memclass)     rettype

/* ================================================================
 * 内存分段（Memory Sections）
 *
 *   面试重点：为什么要把数据放到不同段？
 *   答：S32K148 的 Flash 有 ECC 保护，关键配置（如标定参数）放 ECC Flash；
 *       安全变量的 NVRAM 映射放 SRAM_U（带 ECC 的 SRAM）；
 *       中断向量表放特定地址。Section 属性就是告诉链接器放哪里。
 * ================================================================ */
#if defined(COMPILER_GCC)
    /* GCC 的 section 属性 — 配合链接脚本(.ld) 使用 */
    #define SECTION_FLASH_CONFIG    __attribute__((section(".flash_config")))
    #define SECTION_NOINIT          __attribute__((section(".noinit")))
    #define SECTION_FAST_CODE       __attribute__((section(".fast_code")))
#else
    #define SECTION_FLASH_CONFIG
    #define SECTION_NOINIT
    #define SECTION_FAST_CODE
#endif

/* ================================================================
 * 函数修饰符
 * ================================================================ */
/* 内联函数 — 替代函数宏，
 *   MISRA-C:2012 规则 Dir 4.9 强烈建议用 inline 函数替代函数宏 */
#if defined(COMPILER_GCC) || defined(COMPILER_IAR)
    #define LOCAL_INLINE    static inline
#else
    #define LOCAL_INLINE    static
#endif

/* ================================================================
 * 实用宏（面试友好）
 * ================================================================ */
/* 数组元素数 — 比 #define ARRAY_SIZE 5 安全，改了数组不会忘改宏 */
#define ARRAY_SIZE(arr)     (sizeof(arr) / sizeof((arr)[0]))

/* 抑制未使用参数的编译器警告 */
#define UNUSED_PARAM(p)     ((void)(p))

/* 位操作 — MISRA 合规写法，
 *   用 uint32 强制转换确保位宽（避免 int 提升导致的问题） */
#define SET_BIT(reg, bit)       ((reg) |= (uint32)(1U << (bit)))
#define CLEAR_BIT(reg, bit)     ((reg) &= (uint32)(~(1U << (bit))))
#define READ_BIT(reg, bit)      (((reg) >> (bit)) & 1U)

#endif /* COMPILER_H */
