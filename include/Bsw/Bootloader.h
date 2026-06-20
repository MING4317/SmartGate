/*
 * Bootloader.h — UDS Flash Bootloader (0x34/0x36/0x37)
 */
#ifndef BOOTLOADER_H
#define BOOTLOADER_H

#include "Common/Std_Types.h"
#include "Common/Compiler.h"

FUNC(void, BL_CODE) Bl_Init(void);

/* CRC32 (IEEE 802.3) */
FUNC(uint32, BL_CODE) Bl_CalcCRC32(const uint8 *data, uint32 length);

/* UDS 34: RequestDownload — setup download parameters */
FUNC(Std_ReturnType, BL_CODE) Bl_RequestDownload(uint32 addr, uint32 size);

/* UDS 36: TransferData — receive a data block */
FUNC(Std_ReturnType, BL_CODE) Bl_TransferData(uint8 blockCounter,
                                               const uint8 *data, uint16 length);

/* UDS 37: RequestTransferExit — finalize and verify */
FUNC(Std_ReturnType, BL_CODE) Bl_RequestTransferExit(void);

FUNC(uint32, BL_CODE) Bl_GetCRC(void);
FUNC(uint32, BL_CODE) Bl_GetBytesReceived(void);

#endif
