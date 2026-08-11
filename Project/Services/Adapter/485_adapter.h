/*
 * 485_adapter.h
 *
 *  Created on: 2026年3月31日
 *      Author: huxl
 */

#ifndef SERVICES_ADAPTER_485_ADAPTER_H_
#define SERVICES_ADAPTER_485_ADAPTER_H_


#include <stdint.h>
#include <stdbool.h>

typedef enum
{
    UART485_ID_REM_SINGLE,    // 远控单机启动
    UART485_ID_REM_PARALLEL,  // 远控并机启动
    UART485_ID_REM_SHORT,     // 远控1号消磁启动
    UART485_ID_REM_SHORT2,    // 远控2号消磁启动
    UART485_ID_REM_RESET,     // 远控消磁停止
    UART485_ID_GRID,          // 远控一键解列
    UART485_ID_REM_CAP1,      // 远控补偿电容1控制
    UART485_ID_REM_CAP2,      // 远控补偿电容2控制
    UART485_ID_REM_CAP3,      // 远控补偿电容3控制
    UART485_ID_REM_CAP4,      // 远控补偿电容4控制
    UART485_ID_REM_CAP5,      // 远控补偿电容5控制
    UART485_ID_REM_CAP6,      // 远控补偿电容6控制
    UART485_ID_REM_CAP7,      // 远控补偿电容7控制
    UART485_ID_REM_CAP8,      // 远控补偿电容8控制
} UART485_Adapter_SwitchType_t;


extern void UART485_Adapter_Init(void);
extern uint16_t UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_Adapter_SwitchType_t Type);
extern uint16_t UART485_Adapter_GetDcsSwitchCtrlStatus(UART485_Adapter_SwitchType_t Type);
void UART485_Adapter_MainLoop(void);

#endif /* SERVICES_ADAPTER_485_ADAPTER_H_ */







