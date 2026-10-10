/*
 * section_common.h
 *
 *  Created on: 2026年1月7日
 *      Author: huxl
 */

#ifndef SERVICES_LOGIC_SECTION_COMMON_H_
#define SERVICES_LOGIC_SECTION_COMMON_H_

#include <stdint.h>
#include <stdbool.h>

#define FAULT_RETRY_INTERVAL_MS                  120000   // 故障重试间隔60秒
#define SECTION_CONNECT_CIRCUIT_DEGAUSS_TIME      5000   // 连接回路消磁时间
#define SECTION_DISCONNECT_CIRCUIT_DEGAUSS_TIME  10000   // 断开回路消磁时间
// 电源运行状态
typedef enum
{
    POWER_STANDBY = 0,           // 待机
	POWER_SINGLE_RUNNING,        // 单机运行
    POWER_PARALLEL_RUNNING,      // 并机运行
    POWER_FAULT,                 // 故障
    POWER_UNKNOWN                // 未知
} PowerRunState_t;

// 电源状态结构体
typedef struct
{
    PowerRunState_t run_state;     // 运行状态
    bool single_to_parallel_flag;
    uint32_t status_word;          // 状态字原始值
} PowerStatus_t;

// 开关状态
typedef enum
{
    SWITCH_OFF = 0,            // 断开
    SWITCH_ON                  // 接通
} SwitchState_t;

// 区段柜工作状态
typedef enum
{
    CABINET_STATE_STANDBY = 0, // 待机（单机断开、母线1断开）
    CABINET_STATE_SINGLE,      // 单机（单机接通、母线1断开）
    CABINET_STATE_PARALLEL,    // 并机（单机断开、母线1接通）
    CABINET_STATE_BACKUP,      // 备用（单机接通、母线1接通）
    CABINET_STATE_INVALID      // 无效状态
} CabinetState_t;

// 执行结果
typedef enum
{
    RESULT_SUCCESS = 0,        // 成功
    RESULT_WAIT,               // 等待状态
    RESULT_FAILED,             // 失败
    RESULT_INVALID_STATE,      // 无效状态
    RESULT_COMM_ERROR,         // 通信错误
    RESULT_TIMEOUT,            // 超时
    RESULT_EMERGENCY_STOP      // 急停激活
} ExecuteResult_t;

// 报警类型
typedef enum
{
    ALARM_NONE = 0,           // 提示
    ALARM_QSx_STATE_ERR,      // 刀闸QSx状态异常
    ALARM_QF1_STATE_ERR,      // QF1状态异常
    ALARM_QF2_STATE_ERR,      // QF2状态异常
    ALARM_QR1_STATE_ERR,      // QR1状态异常
    ALARM_QR2_STATE_ERR,      // QR2状态异常
    ALARM_QR3_STATE_ERR,      // 消磁QR3状态异常
    ALARM_QR8_STATE_ERR,      // 消磁QR3状态异常
    ALARM_CABINET_SWITCH_MISMATCH,  // 柜体和开关不匹配
    ALARM_PWR_STATE_MISMATCH,       // 电源状态不匹配
    ALARM_HASCYCLE,                 // 柜体有回路
    ALARM_PARA_FACTOR_MISMATHC,     // 并机系数不匹配
    ALARM_PWR_FLT,                  // 电源故障-区段停机
    ALARM_SYNC_DISCONNECT,          // 同步柜解列-区段停机
    ALARM_SYNC_LOST_SIGNAL,         // 丢失同步柜信号
    ALARM_AUTO_SELFSTART_FAL,       // 自启流程失败
    ALARM_FAULT,                    // 状态转换异常
    ALARM_MAX
} AlarmType_t;

// 反馈输入
typedef enum
{
    DI_ID_LOCALREMOTE = 0,     // 本地远端
    DI_ID_EMERGENCY_STOP,      // 急停
    DI_ID_RESET,               // 复位(点动)
    DI_ID_A3QF1,               // 单机QF1
    DI_ID_A3QF2,               // 并机QF2
    DI_ID_A3QS1,               // 单机/并机母线刀闸
    DI_ID_A3K17,               // 检修母线刀闸
    DI_ID_A3QS2,               // 补偿电容刀闸
    DI_ID_A3QS3,               // 消磁刀闸
    DI_ID_A3TB3_1,             // UPS供电
    DI_ID_A3TB3_2,             // 市电反馈
    DI_ID_A3QF3,               // KM1消磁晶闸管反馈
    DI_ID_SINGLE,              // 面板单机按钮(点动)
    DI_ID_BUS1,                // 面板并机按钮(点动)
    DI_ID_SHORT1,              // 面板1号短接按钮(点动)
    DI_ID_IMPACT_VEHICLE,      // 冲击车
    DI_ID_COMPENSATION_VEHICLE,// 补偿车
    DI_ID_REM_SINGLE_START,    // 远控单机启动
    DI_ID_REM_SINGLE_END,      // 远控单机停止
    DI_ID_REM_PARALLEL_START,  // 远控并机启动
    DI_ID_REM_PARALLEL_END,    // 远控并机停止
    DI_ID_REM_SHORT1_START,    // 远控1号消磁启动
    DI_ID_REM_SHORT2_START,    // 远控2号消磁启动
    DI_ID_A3QR1,               // 单机QR1
    DI_ID_A3QR2,               // 并机QR2
    DI_ID_A3QF8,               // KM2消磁晶闸管反馈
    DI_ID_SHORT2,              // 面板2号短接按钮(点动)
    DI_ID_A3QS5,               // 2号补偿刀闸
    DI_ID_A3QS6,               // 2号消磁刀闸
    DI_ID_A3QS4,               // 2号工作刀闸
    DI_ID_A3K19,               // 2号检修刀闸
    DI_ID_A3QS7_1,             // JH01/1
    DI_ID_A3QS7_2,             // JH01/2
    DI_ID_A3QS8_1,             // JH02/1
    DI_ID_A3QS8_2,             // JH02/2
    DI_ID_A3QS9_1,             // JH03/1
    DI_ID_A3QS9_2,             // JH03/2
    DI_ID_A3QS10_1,            // JH04/1
    DI_ID_A3QS10_2,            // JH04/2
    DI_ID_A3QS11_1,            // JH05/1
    DI_ID_A3QS11_2,            // JH05/2
    DI_ID_A3QS12_1,            // JH06/1
    DI_ID_A3QS12_2,            // JH06/2
    DI_ID_A3QS13_1,            // JH07/1
    DI_ID_A3QS13_2,            // JH07/2
    DI_ID_A3QS14_1,            // JH08/1
    DI_ID_A3QS14_2,            // JH08/2
    DI_ID_A3QS15_1,            // JH09/1
    DI_ID_A3QS15_2,            // JH09/2
    DI_ID_A3QS16_1,            // JH10/1
    DI_ID_A3QS16_2,            // JH10/2
    DI_ID_A3QS17_1,            // JH11/1
    DI_ID_A3QS17_2,            // JH11/2
    DI_ID_A3QS18_1,            // JH12/1
    DI_ID_A3QS18_2,            // JH12/2
    DI_ID_MAX                  // Max
} DigitalInputType_t;

// 按钮输出
typedef enum
{
    DO_ID_REMOTE_SINGLE_CTRL_FEED = 0,   // 本地远端
    DO_ID_K2,          // 一号消磁指示灯
    DO_ID_A3QF1,       // 单机QF1
    DO_ID_REMOTE_PARALEL_CTRL_FEED,      // 消磁按键K5
    DO_ID_A3QF2,       // 并机QF2
    DO_ID_A3QR8,       // 二号消磁回路QR8
    DO_ID_A3QR3,       // 一号消磁回路QR3
    DO_ID_A3QR4,       // 补偿电容QR4
    DO_ID_A3QR5,       // 补偿电容QR5
    DO_ID_A3QR6,       // 补偿电容QR6
    DO_ID_A3QR7,       // 补偿电容QR7
    DO_ID_K14,         // 二号消磁指示灯
    DO_ID_RUNLED,      // 运行灯
    DO_ID_FLTLED,      // 故障灯
    DO_ID_A3QR9,       // 补偿电容QR9
    DO_ID_A3QR10,      // 补偿电容QR10
    DO_ID_A3QR11,      // 补偿电容QR11
    DO_ID_A3QR12,      // 补偿电容QR12
    DO_ID_A3QR1,       // 单机QR1
    DO_ID_A3QR2,       // 并机QR2
    DO_ID_RESET,       // 复位后取消点动记录状态
    DO_ID_SINGLE_SET,        // 设置面板单机反馈的点动记录
    DO_ID_PARALLEL_SET,      // 设置面板并机反馈的点动记录
    DO_ID_SHORT_SET,         // 设置面板消磁反馈的点动记录
    DO_ID_SHORT2_SET         // 设置面板2号消磁反馈的点动记录
} DigitalOutputType_t;

// 三相电压采集点类型
typedef enum
{
    VOLTAGE_U5_PHASE_A = 0,   // U5_A相电压
    VOLTAGE_U5_PHASE_B,       // U5_B相电压
    VOLTAGE_U5_PHASE_C,       // U5_C相电压
    VOLTAGE_U6_PHASE_A,       // U6_A相电压
    VOLTAGE_U6_PHASE_B,       // U6_B相电压
    VOLTAGE_U6_PHASE_C,       // U6_C相电压
    VOLTAGE_U7_PHASE_A,       // U7_A相电压
    VOLTAGE_U7_PHASE_B,       // U7_B相电压
    VOLTAGE_U7_PHASE_C        // U7_C相电压
} VoltageReadType_t;

// 三相电流采集点类型
typedef enum
{
    CURRENT_I5_PHASE_A = 0,   // I5_A相电流
    CURRENT_I5_PHASE_B,       // I5_B相电流
    CURRENT_I5_PHASE_C,       // I5_C相电流
    CURRENT_I6_PHASE_A,       // I6_A相电流
    CURRENT_I6_PHASE_B,       // I6_B相电流
    CURRENT_I6_PHASE_C,       // I6_C相电流
} CurrentReadType_t;

#endif /* SERVICES_LOGIC_SECTION_COMMON_H_ */
