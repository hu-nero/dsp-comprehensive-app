/*
 * section_cabinet.c
 *
 *  Created on: 2026年1月6日
 *      Author: huxl
 */

#include "section_cabinet.h"
#include "Services/Adapter/can_adapter.h"
#include "Services/Adapter/485_adapter.h"
#include "SDK/Hal/Timer/hal_timer.h"
#include <string.h>
#include "main\Variable.h"
#include "Xintf\Custom_Xintf_ADC&IO.H"

static uint32_t gAutoRequestParallelCount = 0;
static union DataBit_Type Cap_Ctrl_Word_Old;
static uint32_t g_cabinet_period;
static uint32_t g_cabinet_grid_count;
static uint32_t g_cabinet_auto_second_reboot_count;
static uint16_t g_cabinet_grid;
static bool allow_convert_single; //故障自重启中第二次重启标志
static bool allow_sync_signal_lost_recovery; //同步柜信号丢失重启标志
static uint16_t g_cabinet_fault_count; //故障计数
static uint16_t g_cabinet_fault_code;
static uint32_t g_cabinet_fault_code_count;

static inline void Cabinet_SetCabinetReset(CabinetContext_t* Context);
static inline ExecuteResult_t Cabinet_ExecuteDegaussActionStart(CabinetContext_t* Context, uint32_t DelayMs);
static inline ExecuteResult_t Cabinet_ExecuteDegaussActionEnd(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_ResetFromEmergency(CabinetContext_t* Context);
// 回路执行流程
static ExecuteResult_t Cabinet_ConnectSingleCircuit(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_ConnectParallelCircuit(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_DisconnectSingleCircuit(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_DisconnectParallelCircuit(CabinetContext_t* Context);

// 面板消磁入口
static ExecuteResult_t Cabinet_PanelDegauss1Procedure(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_PanelDegauss2Procedure(CabinetContext_t* Context);

// 检修消磁
static ExecuteResult_t Cabinet_CheckLpDegauss1Procedure(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_CheckLpDegauss2Procedure(CabinetContext_t* Context);

// 执行流程
static void Cabinet_ExecuteFaultAutoReset(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_ExecuteKnifeSwitchProcedure(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_ExecuteEmergencyProcedure(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_Execute10sDegauss1Procedure(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_Execute10sDegauss2Procedure(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_ExecuteEmergencyStopDegaussProcedure(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_ExecuteLogicDegaussStart(CabinetContext_t* Context, uint32_t DelayMs);
static ExecuteResult_t Cabinet_ExecuteLogicDegaussEnd(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_ExecuteStandbyProcedure(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_ExecuteSingleProcedure(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_ExecuteParallelProcedure(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_ExecuteBackupProcedure(CabinetContext_t* Context);

static void Cabinet_SetAlarm(CabinetContext_t* Context, AlarmType_t Type, const char* Message);
static void Cabinet_UpdateCabinetState(CabinetContext_t* Context);
static void Cabinet_UpdateCommSectionToPowerStatus(CabinetContext_t* Context);
static void Cabinet_UpdateCommSectionToHMIStatus(CabinetContext_t* Context);
static void Cabinet_UpdateCommSectionToSyncStatus(CabinetContext_t* Context);

// 状态切换(待机、单机、并机、备机)
static ExecuteResult_t Cabinet_BackToStandby(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_BackToSingle(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_BackToParallel(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_BackToBackup(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_ErrBranch(CabinetContext_t* Context);

static void Cabinet_ContinueAction(CabinetContext_t* Context);
static void Cabinet_ProcessDemagnetizeWait(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_WaitForSwitchFeedback(CabinetContext_t* Context, uint16_t SwitchId, SwitchState_t TargetState, uint32_t TimeoutMs, uint32_t StableTime, uint32_t DelayMs);
static ExecuteResult_t Cabinet_WaitForQF3Feedback(CabinetContext_t* Context, SwitchState_t TargetState,uint32_t TimeoutMs, uint32_t StableTime, uint32_t DelayMs);
static ExecuteResult_t Cabinet_WaitForQF8Feedback(CabinetContext_t* Context, SwitchState_t TargetState,uint32_t TimeoutMs, uint32_t StableTime, uint32_t DelayMs);
static uint16_t Cabinet_CheckFeedbackTimeout(CabinetContext_t* Context, uint32_t TimeoutMs);

// 开关、回路检测
static inline void Cabinet_ReadAllSwitchStatus(CabinetContext_t* Context);
static inline bool Cabinet_SwitchIsMatchMode(CabinetContext_t* Context);
static inline bool Cabinet_SwitchIsMatchShortMode(CabinetContext_t* Context);
static bool Cabinet_HasCycle(CabinetContext_t* Context);
static bool Cabinet_IsSatisfyPowerParallel(CabinetContext_t* Context);

// 故障恢复函数
static void Cabinet_ProcessFaultReset(CabinetContext_t* Context);
static void Cabinet_ProcessAutoParallel(CabinetContext_t* Context);
static ExecuteResult_t Cabinet_OneclickDisconnect(CabinetContext_t* Context);
static void Cabinet_SendParallelRequest(CabinetContext_t* Context);
static void Cabinet_SyncSignalLostRecoveryProcess(CabinetContext_t* Context);

uint16_t
Cabinet_SetExternalAddr(uint16_t Addr)
{
	return CAN_Agent_SetExternalAddr(Addr);
}

bool
Cabinet_GetPowerOnlineStatus(void)
{
	AdapterStatus_t status = CAN_Adapter_GetAdapterStatus();
	return status.power_online_status;
}

uint16_t
Cabinet_GetComPowerToSectionParamStatus1(void)
{
	return CAN_Adapter_GetCommPowerToSectionStatus1();
}

uint16_t
Cabinet_GetComSyncToSectionStatus(void)
{
	return (uint16_t)CAN_Adapter_GetCommSyncToSectionStatus().sync_status.all;
}

uint16_t
Cabinet_GetComPowerToSectionStatus(void)
{
	return CAN_Adapter_GetCommPowerToSectionStatus();
}

// 区段柜控制初始化
bool
Cabinet_Init(CabinetContext_t* Context,
             SwitchControlFunc_t switch_ctrl,
             SwitchFeedFunc_t  switch_feed,
             VoltageReadFunc_t voltage_read,
             CurrentReadFunc_t current_read,
             AlarmCallback_t alarm_cb)
{
    if ((!Context) || (!switch_ctrl) ||
        (!switch_feed) || (!alarm_cb)||
        (!voltage_read) || (!current_read))
    {
        return false;
    }
    CAN_Adapter_Init();
    UART485_Adapter_Init();
    // 初始化上下文
    memset(Context, 0, sizeof(CabinetContext_t));

    // 保存回调函数
    Context->switch_control = switch_ctrl;
    Context->switch_feed = switch_feed;
    Context->voltage_read = voltage_read;
    Context->current_read = current_read;
    Context->alarm_callback = alarm_cb;

    // 设置默认状态
    Context->state = CABINET_STATE_STANDBY;
    Context->target_state = CABINET_STATE_INVALID;
    Context->emergency_stop_status = false;         // 急停状态
    Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
    Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
    Context->flt_degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
    Context->panel_degauss_1_flag = false;          // 1号面板消磁标志
    Context->panel_degauss_2_flag = false;          // 2号面板消磁标志
    Context->check_degauss_1_flag = false;          // 1号检修消磁标志
    Context->check_degauss_2_flag = false;          // 2号检修消磁标志
    // 读取面板、柜体开关状态
    Cabinet_ReadAllSwitchStatus(Context);

    // 初始化消磁相关状态
    Context->demagnetize_state = DEMAGNETIZE_IDLE;
    Context->demagnetize_counter = 0;
    Context->demagnetize_start_time = 0;

    // 初始化开关反馈等待状态
    Context->switch_feedback_wait_state = SWITCH_FEEDBACK_IDLE;
    Context->switch_feedback_start_time = 0;
    Context->switch_feedback_id = 0;
    Context->switch_feedback_target_state = SWITCH_OFF;
    Context->switch_feedback_stable_count = 0;

    // 故障自恢复
    Context->fault_recovery_state = AUTO_RECOVERY_IDLE;
    Context->fault_timer_start = 0;
    Context->fault_timer_duration = 0;
    Context->fault_code = 0;
    Context->parallel_request_sent = false;
    Context->parallel_request_start = 0;
    Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
    Context->recovery_degauss_start_time = 0;
    Context->recovery_degauss_delay_ms = 0;

    // 清除急停和故障标志，使能状态转换流程
    Context->fault_recovery_ctx.state_before_fault = CABINET_STATE_INVALID;
    Context->fault_recovery_ctx.u16npr_old_code = 0;
    Context->fault_recovery_ctx.last_fault_code = 0;
    Context->fault_recovery_ctx.last_fault_timestamp = 0;
    Context->fault_recovery_ctx.fault_status = true;

    // 接收屏幕复位脉冲信号
    Cap_Ctrl_Word_Old.DataInt = 0;
    // 周期计时
    g_cabinet_period = 5000;
    // 485的一键解列标志
    g_cabinet_grid = 0;
    g_cabinet_grid_count = 0;
    // 自动第二次重启成功与否计时
    g_cabinet_auto_second_reboot_count = 0;
    // 清空故障自启中的二次重启标志
    allow_convert_single = false;
    // 故障计数
    g_cabinet_fault_count = 0;
    // 上次故障字
    g_cabinet_fault_code = 0;
    // 故障计数 计时
    g_cabinet_fault_code_count = 0;
    // 初始化同步柜信号丢失重启标志
    allow_sync_signal_lost_recovery = true;
    return true;
}

// 周期处理函数
void
Cabinet_Process(CabinetContext_t* Context)
{
    if (!Context)
    {
        return;
    }

    // 急停流程
    Cabinet_ExecuteEmergencyProcedure(Context);
    // 故障急停、消磁
    Cabinet_ExecuteEmergencyStopDegaussProcedure(Context);
    // 更新柜子发布的消息
    Cabinet_UpdateCommSectionToSyncStatus(Context);
    Cabinet_UpdateCommSectionToPowerStatus(Context);
    Cabinet_UpdateCommSectionToHMIStatus(Context);
    (void)Cabinet_SetExternalAddr(Can_External_Addr);// 设置对外CAN地址
    UART485_Adapter_MainLoop();
    // 面板消磁流程
    Cabinet_PanelDegauss1Procedure(Context);
    Cabinet_PanelDegauss2Procedure(Context);
    Cabinet_CheckLpDegauss1Procedure(Context);
    Cabinet_CheckLpDegauss2Procedure(Context);
    // 刀闸状态检查处理
    Cabinet_ExecuteKnifeSwitchProcedure(Context);
    // 同步柜信号丢失故障重启检测
    Cabinet_SyncSignalLostRecoveryProcess(Context);
    // 读取面板、柜体开关状态
    Cabinet_ReadAllSwitchStatus(Context);
    // 检查开关反馈状态
    (void)Cabinet_CheckFeedbackTimeout(Context, 60000);
    // 急停下只允许面板消磁
    if (Context->emergency_stop_status == true)
    {
        return;
    }

    // 面板和远控的急停未触发（0128互斥添加）
    if ((Context->panel_degauss_1_flag == false) &&
        (Context->panel_degauss_2_flag == false))
    {
        switch (Context->demagnetize_state)
        {
            case DEMAGNETIZE_IDLE:
                {
                    // 远控
                    if (Context->switch_list.manual_switch == SWITCH_ON)
                    {
                        // 自复位
                        Cabinet_ExecuteFaultAutoReset(Context);
                        Cabinet_ProcessFaultReset(Context);
                        Cabinet_ProcessAutoParallel(Context);
                    }
                    // 就地
                    else
                    {
                        FaultAutoRecoveryContext_t *fault_ctx = &Context->fault_recovery_ctx;
                        if (fault_ctx->u16npr_old_code != NPR_FaultCode)
                        {
                            // 故障发生
                            if (fault_ctx->u16npr_old_code == 0 && NPR_FaultCode != 0)
                            {
                                // 新故障
                                fault_ctx->fault_status = true;
                            }
                            // 更新旧故障码记录
                            fault_ctx->u16npr_old_code = NPR_FaultCode;
                        }
                    }
                    // 根据当前状态处理状态转换
                    Cabinet_UpdateCabinetState(Context);
                }
                break;
            case DEMAGNETIZE_WAITING:
                {
                    // 消磁等待期间不进行状态转换
                    Cabinet_ProcessDemagnetizeWait(Context);
                }
                return;
            case DEMAGNETIZE_DONE:
                {
                    // TODO:读取按钮读取
                    // 根据记录状态处理状态转换
                    Cabinet_ContinueAction(Context);
                }
                break;
            case DEMAGNETIZE_FAILED:
                {
                    // 发出警告，逻辑转换失败，拨回开关
                    Cabinet_SetAlarm(Context, ALARM_FAULT, "Demagnetize failed");
                    // 根据状态进行回调
                    Cabinet_ErrBranch(Context);
                    // 消磁状态回到未触发
                    Context->demagnetize_state = DEMAGNETIZE_IDLE;
                    Context->target_state = CABINET_STATE_INVALID;
                }
                break;
            default:break;
        }
    }
    // 清除报警清报警字
    if ((AlarmWord2.DataBit.Bit0 == 1) ||
        ((AlarmWord2.DataInt>>6)&0x3F) ||
        ((AlarmWord1.DataInt>>13)&0x3) ||
        (AlarmWord1.DataBit.Bit15 == 1)
       )
    {
        // 计时周期
        g_cabinet_period --;
        if (g_cabinet_period == 0)
        {
            AdapterStatus_t adapter_state = CAN_Adapter_GetAdapterStatus();
            AlarmWord2.DataBit.Bit0 = 0;
            AlarmWord2.DataInt &= ~(0x3F << 6);
            AlarmWord1.DataInt &= ~(0x3 << 13);
            if (adapter_state.sync_online_status == true)
            {
                AlarmWord1.DataBit.Bit15 = 0;
            }
            g_cabinet_period = 6000;
        }
    }
}

static inline void
Cabinet_SetCabinetReset(CabinetContext_t* Context)
{
    CommSectionToSync_t tmp_sync_state;
    // 退过激
    CAN_Adapter_SetAvoidOverdrive(0);
    // 清空单转并状态
    CAN_Adapter_ClearPowerStatus();
    // 清空检修有电转无电信号
    CAN_Adapter_SetMaintenStatus(0);
    // 清空故障自启中的二次重启标志
    allow_convert_single = false;
    // 故障计数
    g_cabinet_fault_count = 0;
    // 上次故障字
    g_cabinet_fault_code = 0;
    // 故障计数 计时
    g_cabinet_fault_code_count = 0;
    // 自动第二次重启成功与否计时
    g_cabinet_auto_second_reboot_count = 0;
    // 485的一键解列标志
    g_cabinet_grid = 0;
    g_cabinet_grid_count = 0;
    // 恢复同步柜信号丢失重启标志
    allow_sync_signal_lost_recovery = true;
    // 清空同步柜请求状态
    tmp_sync_state = CAN_Adapter_GetCommSectionToSync();
    tmp_sync_state.section_status.bit.grid_connection_request = 0;
    CAN_Adapter_SetCommSectionToSync(tmp_sync_state);
    Cabinet_ResetFromEmergency(Context);
    Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
    Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
    Context->flt_degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
    Context->panel_degauss_1_flag = false;          // 1号面板消磁标志
    Context->panel_degauss_2_flag = false;          // 2号面板消磁标志
    Context->check_degauss_1_flag = false;          // 1号检修消磁标志
    Context->check_degauss_2_flag = false;          // 2号检修消磁标志
    Context->switch_control(DO_ID_A3QR3, SWITCH_OFF);
    Context->switch_control(DO_ID_A3QR8, SWITCH_OFF);
    // 设置区段柜状态
    Context->state = CABINET_STATE_STANDBY;
    Context->target_state = CABINET_STATE_INVALID;
    // 设置就地/远控消磁状态
    Context->demagnetize_state = DEMAGNETIZE_IDLE;
    Context->demagnetize_counter = 0;
    Context->demagnetize_start_time = 0;
    Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_START;

    // 初始化开关反馈等待状态
    Context->switch_feedback_wait_state = SWITCH_FEEDBACK_IDLE;
    Context->switch_feedback_start_time = 0;
    Context->switch_feedback_id = 0;
    Context->switch_feedback_target_state = SWITCH_OFF;
    Context->switch_feedback_stable_count = 0;

    // 故障自恢复
    gAutoRequestParallelCount = 0;
    Context->fault_recovery_state = AUTO_RECOVERY_IDLE;
    Context->fault_timer_start = 0;
    Context->fault_timer_duration = 0;
    Context->fault_code = 0;
    Context->parallel_request_sent = false;
    Context->parallel_request_start = 0;
    Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
    Context->recovery_degauss_start_time = 0;
    Context->recovery_degauss_delay_ms = 0;
    // 复位故障
    NPR_FaultCode = 0;
    AlarmWord1.DataInt = 0;
    AlarmWord2.DataInt = 0;
    AlarmWord3.DataInt = 0;
    FaultWord1.DataInt = 0;
    FaultWord2.DataInt = 0;
    FaultWord3.DataInt = 0;

    // 清除急停和故障标志，使能状态转换流程
    Context->fault_recovery_ctx.state_before_fault = CABINET_STATE_INVALID;
    Context->fault_recovery_ctx.u16npr_old_code = 0;
    Context->fault_recovery_ctx.last_fault_code = 0;
    Context->fault_recovery_ctx.last_fault_timestamp = 0;
    Context->fault_recovery_ctx.fault_status = true;

    // 读取面板、柜体开关状态
    Cabinet_ReadAllSwitchStatus(Context);
}

static inline void
Cabinet_ReadAllSwitchStatus(CabinetContext_t* Context)
{
    // 读取面板状态
    Context->switch_list.manual_switch = (SwitchState_t)Context->switch_feed(DI_ID_LOCALREMOTE);
    Context->switch_list.emergency_stop_switch = (SwitchState_t)Context->switch_feed(DI_ID_EMERGENCY_STOP);
    // 读取内部开关状态
    Context->switch_list.A3QS1_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS1);
    Context->switch_list.A3K17_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3K17);
    Context->switch_list.A3QS2_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS2);
    Context->switch_list.A3QS3_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS3);
    Context->switch_list.A3QF1_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QF1);
    Context->switch_list.A3QF2_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QF2);
    Context->switch_list.A3QF3_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QF3);
    Context->switch_list.A3QF8_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QF8);
    Context->switch_list.A3QR1_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QR1);
    Context->switch_list.A3QR2_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QR2);

    Context->switch_list.A3QS4_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS4);
    Context->switch_list.A3K19_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3K19);
    Context->switch_list.A3QS5_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS5);
    Context->switch_list.A3QS6_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS6);

    Context->switch_list.A3QS7_1_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS7_1);
    Context->switch_list.A3QS7_2_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS7_2);
    Context->switch_list.A3QS8_1_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS8_1);
    Context->switch_list.A3QS8_2_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS8_2);
    Context->switch_list.A3QS9_1_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS9_1);
    Context->switch_list.A3QS9_2_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS9_2);
    Context->switch_list.A3QS10_1_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS10_1);
    Context->switch_list.A3QS10_2_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS10_2);
    Context->switch_list.A3QS11_1_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS11_1);
    Context->switch_list.A3QS11_2_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS11_2);
    Context->switch_list.A3QS12_1_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS12_1);
    Context->switch_list.A3QS12_2_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS12_2);
    Context->switch_list.A3QS13_1_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS13_1);
    Context->switch_list.A3QS13_2_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS13_2);
    Context->switch_list.A3QS14_1_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS14_1);
    Context->switch_list.A3QS14_2_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS14_2);
    Context->switch_list.A3QS15_1_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS15_1);
    Context->switch_list.A3QS15_2_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS15_2);
    Context->switch_list.A3QS16_1_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS16_1);
    Context->switch_list.A3QS16_2_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS16_2);
    Context->switch_list.A3QS17_1_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS17_1);
    Context->switch_list.A3QS17_2_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS17_2);
    Context->switch_list.A3QS18_1_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS18_1);
    Context->switch_list.A3QS18_2_switch = (SwitchState_t)Context->switch_feed(DI_ID_A3QS18_2);
}

static inline bool
Cabinet_SwitchIsMatchMode(CabinetContext_t* Context)
{
    // 柜内开关
    if ((Context->switch_list.A3QS1_switch == SWITCH_OFF) &&
        (Context->switch_list.A3QS4_switch == SWITCH_OFF))
    {
        return false;
    }

    // 面板按钮与柜子状态
    switch (Context->state)
    {
        case CABINET_STATE_STANDBY:
            {
                if ((Context->switch_list.A3QF1_switch == SWITCH_OFF) && (Context->switch_list.A3QF2_switch == SWITCH_OFF))
                {
                    return true;
                }
            }
            break;
        case CABINET_STATE_SINGLE:
            {
                if ((Context->switch_list.A3QF1_switch == SWITCH_ON) && (Context->switch_list.A3QF2_switch == SWITCH_OFF))
                {
                    return true;
                }
            }
            break;
        case CABINET_STATE_PARALLEL:
            {
                if ((Context->switch_list.A3QF1_switch == SWITCH_OFF) && (Context->switch_list.A3QF2_switch == SWITCH_ON))
                {
                    return true;
                }
            }
            break;
        case CABINET_STATE_BACKUP:
            {
                if ((Context->switch_list.A3QF1_switch == SWITCH_ON) && (Context->switch_list.A3QF2_switch == SWITCH_ON))
                {
                    return true;
                }
            }
            break;
        default:break;
    }
    return false;
}

static inline bool
Cabinet_SwitchIsMatchShortMode(CabinetContext_t* Context)
{
    // QS1刀闸
    bool a3qs1_on = (Context->switch_list.A3QS1_switch == SWITCH_ON);
    bool a3k17_on = (Context->switch_list.A3K17_switch == SWITCH_ON);
    // QS4刀闸
    bool a3qs4_on = (Context->switch_list.A3QS4_switch == SWITCH_ON);
    bool a3k19_on = (Context->switch_list.A3K19_switch == SWITCH_ON);

    if (a3qs1_on && a3k17_on)
    {
        return false;
    }
    if (a3qs4_on && a3k19_on)
    {
        return false;
    }

    return true;
}

// 获取当前状态
CabinetState_t
Cabinet_GetState(const CabinetContext_t* Context)
{
    return Context ? Context->state : CABINET_STATE_STANDBY;
}

// 更新区段柜状态
static void
Cabinet_UpdateCabinetState(CabinetContext_t* Context)
{
    CabinetState_t target_state;
    SwitchState_t single_switch,single_off_switch;
    SwitchState_t parallel_switch,parallel_off_switch;

    if ((Context->switch_feedback_wait_state == SWITCH_FEEDBACK_IDLE) &&
        (Context->target_state == CABINET_STATE_INVALID))
    {
        // 手动模式
        if (Context->switch_list.manual_switch == SWITCH_OFF)
        {
        	uint16_t tmp_state = 0;
            CommSectionToSync_t tmp_sync_state;

            // 取消退过激
            CAN_Adapter_SetAvoidOverdrive(0);
            // 清空单转并状态
            CAN_Adapter_ClearPowerStatus();
            // 清空同步柜请求状态
            tmp_sync_state = CAN_Adapter_GetCommSectionToSync();
            tmp_sync_state.section_status.bit.grid_connection_request = 0;
            CAN_Adapter_SetCommSectionToSync(tmp_sync_state);
            // 485的一键解列标志
            g_cabinet_grid = 0;
            g_cabinet_grid_count = 0;
            // 恢复同步柜信号丢失重启标志
            allow_sync_signal_lost_recovery = true;
            // 清空远控IO状态
            (void)Context->switch_feed(DI_ID_REM_SINGLE_START);
            (void)Context->switch_feed(DI_ID_REM_SINGLE_END);
            (void)Context->switch_feed(DI_ID_REM_PARALLEL_START);
            (void)Context->switch_feed(DI_ID_REM_PARALLEL_END);
            (void)Context->switch_feed(DI_ID_REM_SHORT1_START);
            (void)Context->switch_feed(DI_ID_REM_SHORT2_START);
            (void)UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_SINGLE);
            (void)UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_PARALLEL);
            (void)UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_SHORT);
            (void)UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_SHORT2);
            (void)UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_RESET);
            (void)UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_GRID);
            (void)UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_CAP1);
            (void)UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_CAP2);
            (void)UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_CAP3);
            (void)UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_CAP4);
            (void)UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_CAP5);
            (void)UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_CAP6);
            (void)UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_CAP7);
            (void)UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_CAP8);
            gAutoRequestParallelCount = 0;
            Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_START;
            Context->fault_recovery_state = AUTO_RECOVERY_IDLE;
            Context->fault_timer_start = 0;
            Context->fault_timer_duration = 0;
            Context->parallel_request_sent = false;
            Context->parallel_request_start = 0;
            Context->recovery_degauss_start_time = 0;
            Context->recovery_degauss_delay_ms = 0;
            // 故障计数
            g_cabinet_fault_count = 0;
            // 上次故障字
            g_cabinet_fault_code = 0;
            // 故障计数 计时
            g_cabinet_fault_code_count = 0;

            // 清除急停和故障标志，使能状态转换流程
            Context->fault_recovery_ctx.state_before_fault = CABINET_STATE_INVALID;
            Context->fault_recovery_ctx.last_fault_code = 0;

            if (NPR_FaultCode != 0)
            {
                return;
            }

            // 读取旋钮状态
            single_switch = (SwitchState_t)Context->switch_feed(DI_ID_SINGLE);
            parallel_switch = (SwitchState_t)Context->switch_feed(DI_ID_BUS1);

            if ((Context->state == CABINET_STATE_SINGLE) || (Context->state == CABINET_STATE_BACKUP))
            {
                // 读取电源柜状态
                Context->power_status = CAN_Adapter_GetPowerStatus();
                if ((Context->power_status.run_state == POWER_STANDBY) ||
                        (Context->power_status.run_state == POWER_FAULT))
                {
                    single_switch = SWITCH_ON;
                }
            }
            // 如果没有发生状态转换
            if (!((Context->state != Context->target_state)  &&
                 (Context->target_state != CABINET_STATE_INVALID)))
            {
                if ((single_switch == SWITCH_OFF) && (parallel_switch == SWITCH_OFF))
                {
                    return;
                }
                if (single_switch == SWITCH_ON)
                {
                    tmp_state = Context->switch_list.single_switch;
                    Context->switch_last.single_switch = (SwitchState_t)!tmp_state;
                    Context->switch_last.bus1_switch = Context->switch_list.bus1_switch;
                }
                if (parallel_switch == SWITCH_ON)
                {
                    tmp_state = Context->switch_list.bus1_switch;
                    Context->switch_last.single_switch = Context->switch_list.single_switch;
                    Context->switch_last.bus1_switch = (SwitchState_t)!tmp_state;
                }
            }
            // 根据开关状态确定目标状态
            if ((Context->switch_last.single_switch == SWITCH_OFF) && (Context->switch_last.bus1_switch == SWITCH_OFF))
            {
                target_state = CABINET_STATE_STANDBY;
                if (Context->state == CABINET_STATE_PARALLEL)
                {
                    // 退过激
                    CAN_Adapter_SetAvoidOverdrive(1);
                }
            }
            else if ((Context->switch_last.single_switch == SWITCH_ON) && (Context->switch_last.bus1_switch == SWITCH_OFF))
            {
                target_state = CABINET_STATE_SINGLE;
            }
            else if ((Context->switch_last.single_switch == SWITCH_OFF) && (Context->switch_last.bus1_switch == SWITCH_ON))
            {
                target_state = CABINET_STATE_PARALLEL;
            }
            else
            {
                target_state = CABINET_STATE_BACKUP;
            }

            // 状态没有变化
            if (target_state == Context->state)
            {
                Context->target_state = CABINET_STATE_INVALID;
                return;
            }

            // 保存目标状态
            Context->target_state = target_state;
            Context->switch_last.single_switch = SWITCH_OFF;
            Context->switch_last.bus1_switch = SWITCH_OFF;
        }
        // 自动模式
        else
        {
        	uint16_t tmp_single_switch,tmp_parallel_switch;

            if (NPR_FaultCode != 0)
            {
                return;
            }
            // 清空旋钮状态
            (void)Context->switch_feed(DI_ID_SINGLE);
            (void)Context->switch_feed(DI_ID_BUS1);

            // 如果没有发生状态转换
            if (!((Context->state != Context->target_state)  &&
                 (Context->target_state != CABINET_STATE_INVALID)))
            {
                // 供电监控:读取旋钮状态
                tmp_single_switch = UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_SINGLE);
                tmp_parallel_switch = UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_PARALLEL);

                if ((Context->state == CABINET_STATE_SINGLE) || (Context->state == CABINET_STATE_BACKUP))
                {
                    // 读取电源柜状态
                    Context->power_status = CAN_Adapter_GetPowerStatus();
                    if ((Context->power_status.run_state == POWER_STANDBY) ||
                            (Context->power_status.run_state == POWER_FAULT))
                    {
                        tmp_single_switch = 2;
                    }
                }

                if (tmp_single_switch == 1)
                {
                    Context->switch_last.single_switch = SWITCH_ON;
                }
                else if (tmp_single_switch == 2)
                {
                    Context->switch_last.single_switch = SWITCH_OFF;
                }
                else
                {
                    Context->switch_last.single_switch = Context->switch_list.single_switch;
                }

                if (tmp_parallel_switch == 1)
                {
                    Context->switch_last.bus1_switch = SWITCH_ON;
                }
                else if (tmp_parallel_switch == 2)
                {
                    Context->switch_last.bus1_switch = SWITCH_OFF;
                }
                else
                {
                    Context->switch_last.bus1_switch = Context->switch_list.bus1_switch;
                }
            }

            if ((Context->switch_last.single_switch == Context->switch_list.single_switch) &&
                (Context->switch_last.bus1_switch == Context->switch_list.bus1_switch))
            {
                // DCS-干节点:读取旋钮状态
                single_switch = (SwitchState_t)Context->switch_feed(DI_ID_REM_SINGLE_START);
                single_off_switch = (SwitchState_t)Context->switch_feed(DI_ID_REM_SINGLE_END);
                parallel_switch = (SwitchState_t)Context->switch_feed(DI_ID_REM_PARALLEL_START);
                parallel_off_switch = (SwitchState_t)Context->switch_feed(DI_ID_REM_PARALLEL_END);

                // 如果没有发生状态转换
                if (!((Context->state != Context->target_state)  &&
                            (Context->target_state != CABINET_STATE_INVALID)))
                {
                    if ((single_switch == SWITCH_OFF) && (single_off_switch == SWITCH_OFF) && (parallel_switch == SWITCH_OFF) && (parallel_off_switch == SWITCH_OFF))
                    {
                        return;
                    }
                    if (single_switch == SWITCH_ON)
                    {
                        Context->switch_last.single_switch = SWITCH_ON;
                    }
                    if (single_off_switch == SWITCH_ON)
                    {
                        Context->switch_last.single_switch = SWITCH_OFF;
                    }
                    if (parallel_switch == SWITCH_ON)
                    {
                        Context->switch_last.bus1_switch = SWITCH_ON;
                    }
                    if (parallel_off_switch == SWITCH_ON)
                    {
                        Context->switch_last.bus1_switch = SWITCH_OFF;
                    }
                }
            }

            // 根据开关状态确定目标状态
            if ((Context->switch_last.single_switch == SWITCH_OFF) && (Context->switch_last.bus1_switch == SWITCH_OFF))
            {
                target_state = CABINET_STATE_STANDBY;
                if (Context->state == CABINET_STATE_PARALLEL)
                {
                    // 退过激
                    CAN_Adapter_SetAvoidOverdrive(1);
                }
            }
            else if ((Context->switch_last.single_switch == SWITCH_ON) && (Context->switch_last.bus1_switch == SWITCH_OFF))
            {
                target_state = CABINET_STATE_SINGLE;
            }
            else if ((Context->switch_last.single_switch == SWITCH_OFF) && (Context->switch_last.bus1_switch == SWITCH_ON))
            {
                target_state = CABINET_STATE_PARALLEL;
            }
            else
            {
                target_state = CABINET_STATE_BACKUP;
            }
            // 状态没有变化
            if (target_state == Context->state)
            {
                Context->target_state = CABINET_STATE_INVALID;
                return;
            }

            // 保存目标状态
            Context->target_state = target_state;
            Context->switch_last.single_switch = SWITCH_OFF;
            Context->switch_last.bus1_switch = SWITCH_OFF;
        }
    }
    else if (Context->switch_feedback_wait_state == SWITCH_FEEDBACK_TIMEOUT)
    {
        // 重置等待状态
        Context->switch_feedback_wait_state = SWITCH_FEEDBACK_IDLE;
        Context->switch_feedback_start_time = 0;
        Context->switch_feedback_id = 0;
        Context->switch_feedback_target_state = SWITCH_OFF;
        Context->switch_feedback_stable_count = 0;
    }

    // 状态转换处理
    switch (Context->state)
    {
        case CABINET_STATE_STANDBY:
            {
                // ① 待机->单机
                if (Context->target_state == CABINET_STATE_SINGLE)
                {
                    // 开关反馈等待期间，不进行柜体开关状态匹配
                    if (Context->switch_feedback_wait_state == SWITCH_FEEDBACK_IDLE)
                    {
                        // 柜内开关是否匹配柜体模式
                        Cabinet_ReadAllSwitchStatus(Context);
                        if (!Cabinet_SwitchIsMatchMode(Context))
                        {
                            // 发出警告
                            Cabinet_SetAlarm(Context, ALARM_CABINET_SWITCH_MISMATCH, "all switch status abnormal");
                            Context->demagnetize_state = DEMAGNETIZE_FAILED;
                            return;
                        }
                    }
                    // 读取电源柜状态
                    Context->power_status = CAN_Adapter_GetPowerStatus();
                    if (!((Context->power_status.run_state == POWER_SINGLE_RUNNING) ||
                                (Context->power_status.run_state == POWER_PARALLEL_RUNNING)))
                    {
                        // 发出警告
                        Cabinet_SetAlarm(Context, ALARM_PWR_STATE_MISMATCH, "power status abnormal");
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                        return;
                    }
                    if (Cabinet_HasCycle(Context))
                    {
                        // 发出警告
                        Cabinet_SetAlarm(Context, ALARM_HASCYCLE, "cabinet has cycle");
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                        return;
                    }

                    (void)Cabinet_ExecuteLogicDegaussStart(Context, SECTION_CONNECT_CIRCUIT_DEGAUSS_TIME);
                }
                // ② 待机->并机
                else if (Context->target_state == CABINET_STATE_PARALLEL)
                {
                    // 开关反馈等待期间，不进行柜体开关状态匹配
                    if (Context->switch_feedback_wait_state == SWITCH_FEEDBACK_IDLE)
                    {
                        // 柜内开关是否匹配柜体模式
                        Cabinet_ReadAllSwitchStatus(Context);
                        if (!Cabinet_SwitchIsMatchMode(Context))
                        {
                            // 发出警告
                            Cabinet_SetAlarm(Context, ALARM_CABINET_SWITCH_MISMATCH, "all switch status abnormal");
                            Context->demagnetize_state = DEMAGNETIZE_FAILED;
                            return;
                        }
                    }
                    // 判断是否满足并机系数
                    if (!Cabinet_IsSatisfyPowerParallel(Context))
                    {
                        // 发出警告
                        Cabinet_SetAlarm(Context, ALARM_PARA_FACTOR_MISMATHC, "Not meeting the parallel operation coefficient");
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                        return;
                    }
                    // 判断柜内是否有回路
                    if (Cabinet_HasCycle(Context))
                    {
                        // 发出警告
                        Cabinet_SetAlarm(Context, ALARM_HASCYCLE, "cabinet has cycle");
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                        return;
                    }
                    // 消磁
                    (void)Cabinet_ExecuteLogicDegaussStart(Context, SECTION_CONNECT_CIRCUIT_DEGAUSS_TIME);
                }
                else
                {
                    Context->target_state = CABINET_STATE_INVALID;
                }
            }
            break;

        case CABINET_STATE_SINGLE:
            {
                // ⑤ 单机->待机
                if (Context->target_state == CABINET_STATE_STANDBY)
                {
                    ExecuteResult_t result;

                    // 开关反馈等待期间，不进行柜体开关状态匹配
                    if (Context->switch_feedback_wait_state == SWITCH_FEEDBACK_IDLE)
                    {
                        // 柜内开关是否匹配柜体模式
                        Cabinet_ReadAllSwitchStatus(Context);
                        if (!Cabinet_SwitchIsMatchMode(Context))
                        {
                            // 发出警告
                            Cabinet_SetAlarm(Context, ALARM_CABINET_SWITCH_MISMATCH, "all switch status abnormal");
                            Context->demagnetize_state = DEMAGNETIZE_FAILED;
                            return;
                        }
                    }
                    result = Cabinet_ExecuteStandbyProcedure(Context);
                    if (result == RESULT_SUCCESS)
                    {
                        // 是否有回路
                        if (Cabinet_HasCycle(Context))
                        {
                            // 发出警告
                            Cabinet_SetAlarm(Context, ALARM_HASCYCLE, "cabinet has cycle");
                            Context->demagnetize_state = DEMAGNETIZE_FAILED;
                            return;
                        }
                        (void)Cabinet_ExecuteLogicDegaussStart(Context,(uint32_t)HMI_Dgss_Time * 1000L);
                    }
                    else if (result == RESULT_WAIT)
                    {
                        ;
                    }
                    else
                    {
                        // 发出警告
                        Cabinet_SetAlarm(Context, ALARM_NONE, "exectue failed");
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                    }
                }
                // ⑥ 单机->备机
                else if (Context->target_state == CABINET_STATE_BACKUP)
                {
                    ExecuteResult_t result;

                    // 开关反馈等待期间，不进行柜体开关状态匹配
                    if (Context->switch_feedback_wait_state == SWITCH_FEEDBACK_IDLE)
                    {
                        // 柜内开关是否匹配柜体模式
                        Cabinet_ReadAllSwitchStatus(Context);
                        if (!Cabinet_SwitchIsMatchMode(Context))
                        {
                            // 发出警告
                            Cabinet_SetAlarm(Context, ALARM_CABINET_SWITCH_MISMATCH, "all switch status abnormal");
                            Context->demagnetize_state = DEMAGNETIZE_FAILED;
                            return;
                        }
                    }
                    // 读取电源柜状态
                    Context->power_status = CAN_Adapter_GetPowerStatus();
                    if (Context->power_status.run_state != POWER_PARALLEL_RUNNING)
                    {
                        // 发出警告
                        Cabinet_SetAlarm(Context, ALARM_PWR_STATE_MISMATCH, "power status abnormal");
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                        return;
                    }
                    // 判断是否满足并机系数
                    /*if (!Cabinet_IsSatisfyPowerParallel(Context))*/
                    /*{*/
                        /*// 发出警告*/
                        /*Cabinet_SetAlarm(Context, ALARM_PARA_FACTOR_MISMATHC, "Not meeting the parallel operation coefficient");*/
                        /*// 根据状态进行回调*/
                        /*Cabinet_ErrBranch(Context);*/
                        /*return;*/
                    /*}*/
                    result = Cabinet_ExecuteBackupProcedure(Context);
                    if (result == RESULT_SUCCESS)
                    {
                        // 设置旋钮状态
                        Context->switch_list.single_switch = SWITCH_ON;
                        Context->switch_list.bus1_switch = SWITCH_ON;
                        // 设置区段柜状态
                        Context->state = CABINET_STATE_BACKUP;
                        Context->target_state = CABINET_STATE_INVALID;
                    }
                    else if (result == RESULT_WAIT)
                    {
                        ;
                    }
                    else
                    {
                        // 发出警告
                        Cabinet_SetAlarm(Context, ALARM_NONE, "start power failed");
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                    }
                }
                else
                {
                    Context->target_state = CABINET_STATE_INVALID;
                }
            }
            break;
        case CABINET_STATE_PARALLEL:
            {
                // ⑦ 并机->待机
                if (Context->target_state == CABINET_STATE_STANDBY)
                {
                    ExecuteResult_t result;

                    // 开关反馈等待期间，不进行柜体开关状态匹配
                    if (Context->switch_feedback_wait_state == SWITCH_FEEDBACK_IDLE)
                    {
                        // 柜内开关是否匹配柜体模式
                        Cabinet_ReadAllSwitchStatus(Context);
                        if (!Cabinet_SwitchIsMatchMode(Context))
                        {
                            // 发出警告
                            Cabinet_SetAlarm(Context, ALARM_CABINET_SWITCH_MISMATCH, "all switch status abnormal");
                            Context->demagnetize_state = DEMAGNETIZE_FAILED;
                            return;
                        }
                    }
                    result = Cabinet_ExecuteStandbyProcedure(Context);
                    if (result == RESULT_SUCCESS)
                    {
                        // 消磁
                        (void)Cabinet_ExecuteLogicDegaussStart(Context, (uint32_t)HMI_Dgss_Time * 1000L);
                    }
                    else if (result == RESULT_WAIT)
                    {
                        ;
                    }
                    else
                    {
                        // 发出警告
                        Cabinet_SetAlarm(Context, ALARM_NONE, "exectue failed");
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                    }
                }
                // ⑧ 并机->备机
                else if (Context->target_state == CABINET_STATE_BACKUP)
                {
                    ExecuteResult_t result;

                    // 开关反馈等待期间，不进行柜体开关状态匹配
                    if (Context->switch_feedback_wait_state == SWITCH_FEEDBACK_IDLE)
                    {
                        // 柜内开关是否匹配柜体模式
                        Cabinet_ReadAllSwitchStatus(Context);
                        if (!Cabinet_SwitchIsMatchMode(Context))
                        {
                            // 发出警告
                            Cabinet_SetAlarm(Context, ALARM_CABINET_SWITCH_MISMATCH, "all switch status abnormal");
                            Context->demagnetize_state = DEMAGNETIZE_FAILED;
                            return;
                        }
                    }
                    // 读取电源柜状态
                    Context->power_status = CAN_Adapter_GetPowerStatus();
                    if (!(Context->power_status.run_state == POWER_PARALLEL_RUNNING))
                    {
                        // 发出警告
                        Cabinet_SetAlarm(Context, ALARM_PWR_STATE_MISMATCH, "power status abnormal");
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                        return;
                    }
                    result = Cabinet_ExecuteBackupProcedure(Context);
                    if (result == RESULT_SUCCESS)
                    {
                        // 设置旋钮状态
                        Context->switch_list.single_switch = SWITCH_ON;
                        Context->switch_list.bus1_switch = SWITCH_ON;
                        // 设置区段柜状态
                        Context->state = CABINET_STATE_BACKUP;
                        Context->target_state = CABINET_STATE_INVALID;
                    }
                    else if (result == RESULT_WAIT)
                    {
                        ;
                    }
                    else
                    {
                        // 发出警告
                        Cabinet_SetAlarm(Context, ALARM_NONE, "exectue failed");
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                    }
                }
                else
                {
                    Context->target_state = CABINET_STATE_INVALID;
                }
            }
            break;
        case CABINET_STATE_BACKUP:
            {
                // ③ 备机->单机
                if (Context->target_state == CABINET_STATE_SINGLE)
                {
                    ExecuteResult_t result;

                    // 开关反馈等待期间，不进行柜体开关状态匹配
                    if (Context->switch_feedback_wait_state == SWITCH_FEEDBACK_IDLE)
                    {
                        // 柜内开关是否匹配柜体模式
                        Cabinet_ReadAllSwitchStatus(Context);
                        if (!Cabinet_SwitchIsMatchMode(Context))
                        {
                            // 发出警告
                            Cabinet_SetAlarm(Context, ALARM_CABINET_SWITCH_MISMATCH, "all switch status abnormal");
                            Context->demagnetize_state = DEMAGNETIZE_FAILED;
                            return;
                        }
                    }
                    result = Cabinet_ExecuteSingleProcedure(Context);
                    if (result == RESULT_SUCCESS)
                    {
                        // 设置旋钮状态
                        Context->switch_list.single_switch = SWITCH_ON;
                        Context->switch_list.bus1_switch = SWITCH_OFF;
                        // 设置区段柜状态
                        Context->state = CABINET_STATE_SINGLE;
                        Context->target_state = CABINET_STATE_INVALID;
                    }
                    else if (result == RESULT_WAIT)
                    {
                        ;
                    }
                    else
                    {
                        // 发出警告
                        Cabinet_SetAlarm(Context, ALARM_NONE, "exectue failed");
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                    }
                }
                // ④ 备机->并机
                else if (Context->target_state == CABINET_STATE_PARALLEL)
                {
                    ExecuteResult_t result;

                    // 开关反馈等待期间，不进行柜体开关状态匹配
                    if (Context->switch_feedback_wait_state == SWITCH_FEEDBACK_IDLE)
                    {
                        // 柜内开关是否匹配柜体模式
                        Cabinet_ReadAllSwitchStatus(Context);
                        if (!Cabinet_SwitchIsMatchMode(Context))
                        {
                            // 发出警告
                            Cabinet_SetAlarm(Context, ALARM_CABINET_SWITCH_MISMATCH, "all switch status abnormal");
                            Context->demagnetize_state = DEMAGNETIZE_FAILED;
                            return;
                        }
                    }
                    result = Cabinet_ExecuteParallelProcedure(Context);
                    if (result == RESULT_SUCCESS)
                    {
                        // 设置旋钮状态
                        Context->switch_list.single_switch = SWITCH_OFF;
                        Context->switch_list.bus1_switch = SWITCH_ON;
                        // 设置区段柜状态
                        Context->state = CABINET_STATE_PARALLEL;
                        Context->target_state = CABINET_STATE_INVALID;
                    }
                    else if (result == RESULT_WAIT)
                    {
                        ;
                    }
                    else
                    {
                        // 发出警告
                        Cabinet_SetAlarm(Context, ALARM_NONE, "exectue failed");
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                    }
                }
                else
                {
                    Context->target_state = CABINET_STATE_INVALID;
                }
            }
            break;
        default:break;
    }
}

// 延续区段柜状态
static void
Cabinet_ContinueAction(CabinetContext_t* Context)
{
    ExecuteResult_t result;
    uint16_t demag_result;

    // 急停则不执行任何转换
    if (Context->emergency_stop_status == true)
    {
        return;
    }

    // 状态转换处理
    switch (Context->state)
    {
        case CABINET_STATE_STANDBY:
            {
                // ① 待机->单机
                if (Context->target_state == CABINET_STATE_SINGLE)
                {
                    demag_result = Cabinet_ExecuteLogicDegaussEnd(Context);
                    if (demag_result == RESULT_SUCCESS)
                    {
                        ;
                    }
                    else if (demag_result == RESULT_WAIT)
                    {
                        return;
                    }
                    else
                    {
                        Cabinet_SetAlarm(Context, ALARM_QR3_STATE_ERR, "degauss failed");
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                        return;
                    }

                    // 判断电源单机还是并机
                    Context->power_status = CAN_Adapter_GetPowerStatus();
                    if (Context->power_status.run_state == POWER_SINGLE_RUNNING)
                    {
                        ;
                    }
                    else if (Context->power_status.run_state == POWER_PARALLEL_RUNNING)
                    {
                        // 判断并机系数是否满足
                        if (Cabinet_IsSatisfyPowerParallel(Context))
                        {
                            ;
                        }
                        else
                        {
                            Cabinet_SetAlarm(Context, ALARM_PARA_FACTOR_MISMATHC, "Not satisfied parallel factor");
                            Context->demagnetize_state = DEMAGNETIZE_FAILED;
                            return;
                        }
                    }
                    else
                    {
                        Cabinet_SetAlarm(Context, ALARM_PWR_STATE_MISMATCH, "The power is not running");
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                        return;
                    }

                    result = Cabinet_ExecuteSingleProcedure(Context);
                    if (result == RESULT_SUCCESS)
                    {
                        // 设置旋钮状态
                        Context->switch_list.single_switch = SWITCH_ON;
                        Context->switch_list.bus1_switch = SWITCH_OFF;
                        // 设置区段柜状态
                        Context->state = CABINET_STATE_SINGLE;
                        Context->target_state = CABINET_STATE_INVALID;
                        Context->demagnetize_state = DEMAGNETIZE_IDLE;
                    }
                    else if (result == RESULT_WAIT)
                    {
                    	return;
                    }
                    else
                    {
                        Cabinet_SetAlarm(Context, ALARM_NONE, "Single procedure failed");
                        // 重置
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                    }
                }
                // ② 待机->并机
                else if (Context->target_state == CABINET_STATE_PARALLEL)
                {
                    demag_result = Cabinet_ExecuteLogicDegaussEnd(Context);
                    if (demag_result == RESULT_SUCCESS)
                    {
                        ;
                    }
                    else if (demag_result == RESULT_WAIT)
                    {
                        return;
                    }
                    else
                    {
                        Cabinet_SetAlarm(Context, ALARM_QR3_STATE_ERR, "degauss failed");
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                        return;
                    }

                    // 闭合并机回路
                    result = Cabinet_ExecuteParallelProcedure(Context);
                    if (result == RESULT_SUCCESS)
                    {
                        // 设置旋钮状态
                        Context->switch_list.single_switch = SWITCH_OFF;
                        Context->switch_list.bus1_switch = SWITCH_ON;
                        // 设置区段柜状态
                        Context->state = CABINET_STATE_PARALLEL;
                        Context->target_state = CABINET_STATE_INVALID;

                        // 重置状态
                        Context->demagnetize_state = DEMAGNETIZE_IDLE;
                    }
                    else if (result == RESULT_WAIT)
                    {
                    	return;
                    }
                    else
                    {
                        Cabinet_SetAlarm(Context, ALARM_NONE, "Failed to close the parallel circuit");
                        Context->demagnetize_state = DEMAGNETIZE_FAILED;
                    }
                }
                else
                {
                    Context->target_state = CABINET_STATE_INVALID;
                }
            }
            break;
        case CABINET_STATE_SINGLE:
            {
                // ⑤ 单机->待机
                if (Context->target_state == CABINET_STATE_STANDBY)
                {
                    demag_result = Cabinet_ExecuteLogicDegaussEnd(Context);
                    if (demag_result == RESULT_SUCCESS)
                    {
						// 设置旋钮状态
						Context->switch_list.single_switch = SWITCH_OFF;
						Context->switch_list.bus1_switch = SWITCH_OFF;
						// 设置区段柜状态
						Context->demagnetize_state = DEMAGNETIZE_IDLE;
						Context->state = CABINET_STATE_STANDBY;
						Context->target_state = CABINET_STATE_INVALID;

                    }
                    else if (demag_result == RESULT_WAIT)
                    {
                        return;
                    }
                    else
                    {
                        // 消磁命令执行失败
                        Cabinet_SetAlarm(Context, ALARM_QR3_STATE_ERR, "Demagnetize command failed");
                        Context->target_state = CABINET_STATE_INVALID;
                        Context->demagnetize_state = DEMAGNETIZE_IDLE;
                        return;
                    }
                }
                else
                {
                    Context->target_state = CABINET_STATE_INVALID;
                }
            }
            break;
        case CABINET_STATE_PARALLEL:
            {
                // ⑦ 并机->待机
                if (Context->target_state == CABINET_STATE_STANDBY)
                {
                    demag_result = Cabinet_ExecuteLogicDegaussEnd(Context);
                    if (demag_result == RESULT_SUCCESS)
                    {
						if (CAN_Adapter_GetAvoidOverdrive())
						{
							// 退过激
							CAN_Adapter_SetAvoidOverdrive(0);
						}
						// 设置旋钮状态
						Context->switch_list.single_switch = SWITCH_OFF;
						Context->switch_list.bus1_switch = SWITCH_OFF;
						// 设置区段柜状态
						Context->demagnetize_state = DEMAGNETIZE_IDLE;
						Context->state = CABINET_STATE_STANDBY;
						Context->target_state = CABINET_STATE_INVALID;
						return;

                    }
                    else if (demag_result == RESULT_WAIT)
                    {
                        return;
                    }
                    else
                    {
                        // 消磁命令执行失败
                        Cabinet_SetAlarm(Context, ALARM_QR3_STATE_ERR, "Demagnetize command failed");
                        Context->demagnetize_state = DEMAGNETIZE_IDLE;
                        Context->target_state = CABINET_STATE_INVALID;
                        return;
                    }
                }
                else
                {
                    Context->target_state = CABINET_STATE_INVALID;
                }
            }
            break;
        default:
            // 其他状态转换暂未实现
            break;
    }
}

// 急停结束
static ExecuteResult_t
Cabinet_ResetFromEmergency(CabinetContext_t* Context)
{
    // 断开所有开关
    if (Context->switch_control)
    {
        (void)Context->switch_control(DO_ID_A3QF1, SWITCH_OFF);
        (void)Context->switch_control(DO_ID_A3QR1, SWITCH_OFF);
        (void)Context->switch_control(DO_ID_A3QF2, SWITCH_OFF);
        (void)Context->switch_control(DO_ID_A3QR2, SWITCH_OFF);
        (void)Context->switch_control(DO_ID_A3QR3, SWITCH_OFF);
        (void)Context->switch_control(DO_ID_RESET, SWITCH_ON);
    }
    Cabinet_SetAlarm(Context, ALARM_CABINET_SWITCH_MISMATCH, "not catch");
    // 系统状态设置为待机
    Context->state = CABINET_STATE_STANDBY;
    Context->target_state = CABINET_STATE_INVALID;
    Context->emergency_stop_status = false;

    Context->switch_list.single_switch = SWITCH_OFF;
    Context->switch_list.bus1_switch = SWITCH_OFF;

    return RESULT_SUCCESS;
}

// 返回到待机状态
static ExecuteResult_t
Cabinet_BackToStandby(CabinetContext_t* Context)
{
    // 断开所有开关
    if (Context->switch_control)
    {
        (void)Context->switch_control(DO_ID_A3QF1, SWITCH_OFF);
        (void)Context->switch_control(DO_ID_A3QR1, SWITCH_OFF);
        (void)Context->switch_control(DO_ID_A3QF2, SWITCH_OFF);
        (void)Context->switch_control(DO_ID_A3QR2, SWITCH_OFF);
    }

    Context->state = CABINET_STATE_STANDBY;
    Context->target_state = CABINET_STATE_INVALID;
    // 设置旋钮状态
    Context->switch_list.single_switch = SWITCH_OFF;
    Context->switch_list.bus1_switch = SWITCH_OFF;

    return RESULT_SUCCESS;
}

// 返回到单机状态
static ExecuteResult_t
Cabinet_BackToSingle(CabinetContext_t* Context)
{
    // 开启并机相关开关
    if (Context->switch_control)
    {
        (void)Context->switch_control(DO_ID_A3QF1, SWITCH_ON);
        (void)Context->switch_control(DO_ID_A3QR1, SWITCH_ON);
        (void)Context->switch_control(DO_ID_A3QF2, SWITCH_OFF);
        (void)Context->switch_control(DO_ID_A3QR2, SWITCH_OFF);
    }

    Context->state = CABINET_STATE_SINGLE;
    Context->target_state = CABINET_STATE_INVALID;
    // 设置旋钮状态
    Context->switch_list.single_switch = SWITCH_ON;
    Context->switch_list.bus1_switch = SWITCH_OFF;

    return RESULT_SUCCESS;
}

// 返回到并机状态
static ExecuteResult_t
Cabinet_BackToParallel(CabinetContext_t* Context)
{
    // 开启并机相关开关
    if (Context->switch_control)
    {
        (void)Context->switch_control(DO_ID_A3QF1, SWITCH_OFF);
        (void)Context->switch_control(DO_ID_A3QR1, SWITCH_OFF);
        (void)Context->switch_control(DO_ID_A3QF2, SWITCH_ON);
        (void)Context->switch_control(DO_ID_A3QR2, SWITCH_ON);
    }

    Context->state = CABINET_STATE_PARALLEL;
    Context->target_state = CABINET_STATE_INVALID;
    // 设置旋钮状态
    Context->switch_list.single_switch = SWITCH_OFF;
    Context->switch_list.bus1_switch = SWITCH_ON;

    return RESULT_SUCCESS;
}

// 返回到备用状态
static ExecuteResult_t
Cabinet_BackToBackup(CabinetContext_t* Context)
{
    // 开启备用相关开关
    if (Context->switch_control)
    {
        (void)Context->switch_control(DO_ID_A3QF1, SWITCH_ON);
        (void)Context->switch_control(DO_ID_A3QR1, SWITCH_ON);
        (void)Context->switch_control(DO_ID_A3QF2, SWITCH_ON);
        (void)Context->switch_control(DO_ID_A3QR2, SWITCH_ON);
    }

    Context->state = CABINET_STATE_BACKUP;
    Context->target_state = CABINET_STATE_INVALID;
    // 设置旋钮状态
    Context->switch_list.single_switch = SWITCH_ON;
    Context->switch_list.bus1_switch = SWITCH_ON;

    return RESULT_SUCCESS;
}

static ExecuteResult_t
Cabinet_ErrBranch(CabinetContext_t* Context)
{
    // 清空旋钮状态
    (void)Context->switch_feed(DI_ID_SINGLE);
    (void)Context->switch_feed(DI_ID_BUS1);
    (void)Context->switch_feed(DI_ID_SHORT1);
    (void)Context->switch_feed(DI_ID_SHORT2);
    // 恢复消磁断开
    Context->switch_control(DO_ID_A3QR3, SWITCH_OFF);
    Context->switch_control(DO_ID_A3QR8, SWITCH_OFF);
    // 状态转换处理
    switch (Context->state)
    {
        case CABINET_STATE_STANDBY:
        {
            return Cabinet_BackToStandby(Context);
        }
        case CABINET_STATE_SINGLE:
        {
        	return Cabinet_BackToSingle(Context);
        }
        case CABINET_STATE_PARALLEL:
        {
        	return Cabinet_BackToParallel(Context);
        }
        case CABINET_STATE_BACKUP:
        {
        	return Cabinet_BackToBackup(Context);
        }
        default:
            break;
    }
    return RESULT_FAILED;
}

// 处理消磁等待
static void
Cabinet_ProcessDemagnetizeWait(CabinetContext_t* Context)
{
    // 使用时间戳相减方式进行计时
    uint32_t current_time = hal_timer_get_timestamp();
    
    if ((Context->demagnetize_state == DEMAGNETIZE_WAITING) &&
        (Context->demagnetize_counter > 0))
    {
        // 检查是否到达消磁延时时间
        if ((current_time - Context->demagnetize_start_time) >= Context->demagnetize_counter)
        {
            // 消磁完成（超时）
            Context->demagnetize_state = DEMAGNETIZE_DONE;
        }
    }
}

static void
Cabinet_UpdateCommSectionToPowerStatus(CabinetContext_t* Context)
{
    CommSectionToPower_t status;
    status = CAN_Adapter_GetCommSectionToPower();
    if ((Context->switch_list.A3QF1_switch == SWITCH_ON) &&
        (Context->switch_list.A3QR1_switch == SWITCH_ON) &&
        (Context->switch_list.A3QF2_switch == SWITCH_OFF) &&
        (Context->switch_list.A3QR2_switch == SWITCH_OFF))
    {
        status.section_status.bit.WorkSta = 1;
    }
    else if ((Context->switch_list.A3QF1_switch == SWITCH_OFF) &&
        (Context->switch_list.A3QR1_switch == SWITCH_OFF) &&
        (Context->switch_list.A3QF2_switch == SWITCH_ON) &&
        (Context->switch_list.A3QR2_switch == SWITCH_ON))
    {
        status.section_status.bit.WorkSta = 2;
    }
    else if ((Context->switch_list.A3QF1_switch == SWITCH_ON) &&
        (Context->switch_list.A3QR1_switch == SWITCH_ON) &&
        (Context->switch_list.A3QF2_switch == SWITCH_ON) &&
        (Context->switch_list.A3QR2_switch == SWITCH_ON))
    {
        status.section_status.bit.WorkSta = 3;
    }
    else if ((Context->switch_list.A3QF1_switch == SWITCH_OFF) &&
        (Context->switch_list.A3QR1_switch == SWITCH_OFF) &&
        (Context->switch_list.A3QF2_switch == SWITCH_OFF) &&
        (Context->switch_list.A3QR2_switch == SWITCH_OFF))
    {
        status.section_status.bit.WorkSta = 0;
    }
    if (NPR_FaultCode)
    {
        status.section_status.bit.FaultSta = 1;
    }
    else
    {
        status.section_status.bit.FaultSta = 0;
    }


    CAN_Adapter_SetCommSectionToPower(status);

}

static void
Cabinet_UpdateCommSectionToSyncStatus(CabinetContext_t* Context)
{
    CommSectionToSync_t status;
    status = CAN_Adapter_GetCommSectionToSync();

    if ((Context->switch_list.A3QF1_switch == SWITCH_ON) &&
        (Context->switch_list.A3QR1_switch == SWITCH_ON))
    {
        status.section_status.bit.single_circuit = 1;
    }
    else
    {
        status.section_status.bit.single_circuit = 0;
    }

    if ((Context->switch_list.A3QF2_switch == SWITCH_ON) &&
        (Context->switch_list.A3QR2_switch == SWITCH_ON))
    {
        status.section_status.bit.parallel_circuit = 1;
    }
    else
    {
        status.section_status.bit.parallel_circuit = 0;
    }

    if (Context->switch_list.A3K17_switch == SWITCH_ON)
    {
        status.section_status.bit.A3QS1_2 = 1;
    }
    else
    {
        status.section_status.bit.A3QS1_2 = 0;
    }

    CAN_Adapter_SetCommSectionToSync(status);

}

static void
Cabinet_UpdateCommSectionToHMIStatus(CabinetContext_t* Context)
{
    static uint16_t hmiRstCount = 0;
    static uint16_t hmiSingleCount = 0;
    static uint16_t hmiParallelCount = 0;
    static uint16_t hmiDgssCount = 0;
    static uint16_t hmiDgssCount2 = 0;
    static uint16_t hmiRemSingStartCount = 0;
    static uint16_t hmiRemSingEndCount = 0;
    static uint16_t hmiRemParaStartCount = 0;
    static uint16_t hmiRemParaEndCount = 0;
    static uint16_t hmiRemDgssStartCount = 0;
    static uint16_t hmiRemDgss2StartCount = 0;
    AdapterStatus_t adapter_status;
    CommSectionToSync_t section_to_sync_status;

    section_to_sync_status = CAN_Adapter_GetCommSectionToSync();
    if (NPR_FaultCode != 0)
    {
        section_to_sync_status.section_status.bit.fault_signal = 1;
    }
    else
    {
        section_to_sync_status.section_status.bit.fault_signal = 0;
    }
    CAN_Adapter_SetCommSectionToSync(section_to_sync_status);

    SwitchWord1.DataBit.DO_PANEL_SING_LED_CTRL = IOOutput1.DataBit.Bit0;
    SwitchWord1.DataBit.DO_PANEL_PARA_LED_CTRL = IOOutput1.DataBit.Bit4;
    SwitchWord1.DataBit.DO_PANEL_DGSS1_LED_CTRL = IOOutput1.DataBit.Bit1;
    SwitchWord1.DataBit.DO_PANEL_DGSS2_LED_CTRL = IOOutput1.DataBit.Bit13;
    SwitchWord1.DataBit.DO_A3QF1 = SwitchWord1.DataBit.DO_A3QF1;
    SwitchWord1.DataBit.DO_A3QF2 = SwitchWord1.DataBit.DO_A3QF2;
    SwitchWord1.DataBit.DO_A3QR8 = IOOutput1.DataBit.Bit7;
    SwitchWord1.DataBit.DO_A3QR3 = IOOutput1.DataBit.Bit8;
    SwitchWord1.DataBit.DO_A3QR4 = IOOutput1.DataBit.Bit9;
    SwitchWord1.DataBit.DO_A3QR5 = IOOutput1.DataBit.Bit10;
    SwitchWord1.DataBit.DO_A3QR6 = IOOutput1.DataBit.Bit11;
    SwitchWord1.DataBit.DO_A3QR7 = IOOutput1.DataBit.Bit12;
    SwitchWord1.DataBit.DO_RUNLED = IOOutput1.DataBit.Bit14;
    SwitchWord1.DataBit.DO_FLTLED = IOOutput1.DataBit.Bit15;

    SwitchWord2.DataBit.DI_ID_LOCALREMOTE = IOInput1.DataBit.Bit0;
    SwitchWord2.DataBit.DI_ID_EMERGENCY_STOP = IOInput1.DataBit.Bit1;
    SwitchWord2.DataBit.DI_ID_A3QF1 = IOInput1.DataBit.Bit3;
    SwitchWord2.DataBit.DI_ID_A3QF2 = IOInput1.DataBit.Bit4;
    SwitchWord2.DataBit.DI_ID_A3QS1 = IOInput1.DataBit.Bit5;
    SwitchWord2.DataBit.DI_ID_A3K17 = IOInput1.DataBit.Bit6;
    SwitchWord2.DataBit.DI_ID_A3QS2 = IOInput1.DataBit.Bit7;
    SwitchWord2.DataBit.DI_ID_UPS = IOInput1.DataBit.Bit8;
    SwitchWord2.DataBit.DI_ID_MAINS_ELECT = IOInput1.DataBit.Bit9;
    SwitchWord2.DataBit.DI_ID_KM1 = IOInput1.DataBit.Bit10;
    SwitchWord2.DataBit.DI_ID_RESET = Flag_HMIRstRef;
    SwitchWord2.DataBit.DI_ID_PANEL_SINGLE = Flag_HMISingCtrl;
    SwitchWord2.DataBit.DI_ID_PANEL_PARALLEL = Flag_HMIParaCtrl;
    SwitchWord2.DataBit.DI_ID_PANEL_SHORT1 = Flag_HMIDgssCtrl;
    SwitchWord2.DataBit.DI_ID_IMPACT_VEHICLE = IOInput1.DataBit.Bit14;
    SwitchWord2.DataBit.DI_ID_COMPENSATION_VEHICLE = IOInput1.DataBit.Bit15;

    SwitchWord3.DataBit.EX1_DO_A3QR9 = IOOutput2.DataBit.Bit0;
    SwitchWord3.DataBit.EX1_DO_A3QR10 = IOOutput2.DataBit.Bit1;
    SwitchWord3.DataBit.EX1_DO_A3QR11 = IOOutput2.DataBit.Bit2;
    SwitchWord3.DataBit.EX1_DO_A3QR12 = IOOutput2.DataBit.Bit3;
    SwitchWord3.DataBit.EX1_DO_A3QR1 = IOOutput2.DataBit.Bit6;
    SwitchWord3.DataBit.EX1_DO_A3QR2 = IOOutput2.DataBit.Bit7;
    SwitchWord3.DataBit.MISC_DI_A3QR4 = Cap_Ctrl_Word.DataBit.Bit0;
    SwitchWord3.DataBit.MISC_DI_A3QR5 = Cap_Ctrl_Word.DataBit.Bit1;
    SwitchWord3.DataBit.MISC_DI_A3QR6 = Cap_Ctrl_Word.DataBit.Bit2;
    SwitchWord3.DataBit.MISC_DI_A3QR7 = Cap_Ctrl_Word.DataBit.Bit3;
    SwitchWord3.DataBit.MISC_DI_A3QR9 = Cap_Ctrl_Word.DataBit.Bit7;
    SwitchWord3.DataBit.MISC_DI_A3QR10 = Cap_Ctrl_Word.DataBit.Bit8;
    SwitchWord3.DataBit.MISC_DI_A3QR11 = Cap_Ctrl_Word.DataBit.Bit9;
    SwitchWord3.DataBit.MISC_DI_A3QR12 = Cap_Ctrl_Word.DataBit.Bit10;

    SwitchWord4.DataBit.EX1_DI_REMOTE_SING_START = Flag_HMI_RemSingStart;
    SwitchWord4.DataBit.EX1_DI_REMOTE_SING_STOP = Flag_HMI_RemSingEnd;
    SwitchWord4.DataBit.EX1_DI_REMOTE_PARA_START = Flag_HMI_RemParaStart;
    SwitchWord4.DataBit.EX1_DI_REMOTE_PARA_STOP = Flag_HMI_RemParaEnd;
    SwitchWord4.DataBit.EX1_DI_REMOTE_DGSS1_START = Flag_HMI_RemDgssStart;
    SwitchWord4.DataBit.EX1_DI_REMOTE_DGSS2_START = Flag_HMI_RemDgss2Start;
    SwitchWord4.DataBit.EX1_DI_A3QR1 = IOInput2.DataBit.Bit6;
    SwitchWord4.DataBit.EX1_DI_A3QR2 = IOInput2.DataBit.Bit7;
    SwitchWord4.DataBit.EX1_DI_A3QS3 = IOInput2.DataBit.Bit8;
    SwitchWord4.DataBit.EX1_DI_KM2 = IOInput2.DataBit.Bit9;
    SwitchWord4.DataBit.DI_ID_PANEL_SHORT2 = Flag_HMIDgss2Ctrl;

    SwitchWord5.DataBit.EX2_DI_A3QS5 = IOInput3.DataBit.Bit0;
    SwitchWord5.DataBit.EX2_DI_A3QS6 = IOInput3.DataBit.Bit1;
    SwitchWord5.DataBit.EX2_DI_A3QS4 = IOInput3.DataBit.Bit2;
    SwitchWord5.DataBit.EX2_DI_A3K19 = IOInput3.DataBit.Bit3;
    SwitchWord5.DataBit.EX2_DI_A3QS7_1 = IOInput3.DataBit.Bit4;
    SwitchWord5.DataBit.EX2_DI_A3QS7_2 = IOInput3.DataBit.Bit5;
    SwitchWord5.DataBit.EX2_DI_A3QS8_1 = IOInput3.DataBit.Bit6;
    SwitchWord5.DataBit.EX2_DI_A3QS8_2 = IOInput3.DataBit.Bit7;
    SwitchWord5.DataBit.EX2_DI_A3QS9_1 = IOInput3.DataBit.Bit8;
    SwitchWord5.DataBit.EX2_DI_A3QS9_2 = IOInput3.DataBit.Bit9;
    SwitchWord5.DataBit.EX2_DI_A3QS10_1 = IOInput3.DataBit.Bit10;
    SwitchWord5.DataBit.EX2_DI_A3QS10_2 = IOInput3.DataBit.Bit11;
    SwitchWord5.DataBit.EX2_DI_A3QS11_1 = IOInput3.DataBit.Bit12;
    SwitchWord5.DataBit.EX2_DI_A3QS11_2 = IOInput3.DataBit.Bit13;
    SwitchWord5.DataBit.EX2_DI_A3QS12_1 = IOInput3.DataBit.Bit14;
    SwitchWord5.DataBit.EX2_DI_A3QS12_2 = IOInput3.DataBit.Bit15;

    SwitchWord6.DataBit.EX2_DI_A3QS13_1 = IOInput4.DataBit.Bit1;
    SwitchWord6.DataBit.EX2_DI_A3QS13_2 = IOInput4.DataBit.Bit2;
    SwitchWord6.DataBit.EX2_DI_A3QS14_1 = IOInput4.DataBit.Bit3;
    SwitchWord6.DataBit.EX2_DI_A3QS14_2 = IOInput4.DataBit.Bit4;
    SwitchWord6.DataBit.EX2_DI_A3QS15_1 = IOInput4.DataBit.Bit5;
    SwitchWord6.DataBit.EX2_DI_A3QS15_2 = IOInput4.DataBit.Bit6;
    SwitchWord6.DataBit.EX2_DI_A3QS16_1 = IOInput4.DataBit.Bit7;
    SwitchWord6.DataBit.EX2_DI_A3QS16_2 = IOInput4.DataBit.Bit8;
    SwitchWord6.DataBit.EX2_DI_A3QS17_1 = IOInput4.DataBit.Bit9;
    SwitchWord6.DataBit.EX2_DI_A3QS17_2 = IOInput4.DataBit.Bit10;
    SwitchWord6.DataBit.EX2_DI_A3QS18_1 = IOInput4.DataBit.Bit11;
    SwitchWord6.DataBit.EX2_DI_A3QS18_2 = IOInput4.DataBit.Bit12;

    adapter_status = CAN_Adapter_GetAdapterStatus();
    MainSta2Word.DataBit.ComPwr  = adapter_status.power_online_status;
    MainSta2Word.DataBit.ComSync = adapter_status.sync_online_status;

    // 清除HMI面板按钮保持信号
    if (Flag_HMIRstRef)
    {
        hmiRstCount ++;
        if (hmiRstCount > 1000)
        {
            Flag_HMIRstRef=0;
            hmiRstCount = 0;
        }
    }
    else
    {
        hmiRstCount = 0;
    }
    if (Flag_HMISingCtrl)
    {
        hmiSingleCount ++;
        if (hmiSingleCount > 1000)
        {
            Flag_HMISingCtrl=0;
            hmiSingleCount = 0;
        }
    }
    else
    {
        hmiSingleCount = 0;
    }
    if (Flag_HMIParaCtrl)
    {
        hmiParallelCount ++;
        if (hmiParallelCount > 1000)
        {
            Flag_HMIParaCtrl=0;
            hmiParallelCount = 0;
        }
    }
    else
    {
        hmiParallelCount = 0;
    }
    if (Flag_HMIDgssCtrl)
    {
        hmiDgssCount ++;
        if (hmiDgssCount > 1000)
        {
            Flag_HMIDgssCtrl=0;
            hmiDgssCount = 0;
        }
    }
    else
    {
        hmiDgssCount = 0;
    }
    if (Flag_HMIDgss2Ctrl)
    {
        hmiDgssCount2 ++;
        if (hmiDgssCount2 > 1000)
        {
            Flag_HMIDgss2Ctrl=0;
            hmiDgssCount2 = 0;
        }
    }
    else
    {
        hmiDgssCount2 = 0;
    }

    // 清除HMI的DCS保持信号
    if (Flag_HMI_RemSingStart)
    {
        hmiRemSingStartCount ++;
        if (hmiRemSingStartCount > 1000)
        {
            Flag_HMI_RemSingStart=0;
            hmiRemSingStartCount = 0;
        }
    }
    else
    {
        hmiRemSingStartCount = 0;
    }
    if (Flag_HMI_RemSingEnd)
    {
        hmiRemSingEndCount ++;
        if (hmiRemSingEndCount > 1000)
        {
            Flag_HMI_RemSingEnd=0;
            hmiRemSingEndCount = 0;
        }
    }
    else
    {
        hmiRemSingEndCount = 0;
    }
    if (Flag_HMI_RemParaStart)
    {
        hmiRemParaStartCount ++;
        if (hmiRemParaStartCount > 1000)
        {
            Flag_HMI_RemParaStart=0;
            hmiRemParaStartCount = 0;
        }
    }
    else
    {
        hmiRemParaStartCount = 0;
    }
    if (Flag_HMI_RemParaEnd)
    {
        hmiRemParaEndCount ++;
        if (hmiRemParaEndCount > 1000)
        {
            Flag_HMI_RemParaEnd=0;
            hmiRemParaEndCount = 0;
        }
    }
    else
    {
        hmiRemParaEndCount = 0;
    }
    if (Flag_HMI_RemDgssStart)
    {
        hmiRemDgssStartCount ++;
        if (hmiRemDgssStartCount > 1000)
        {
            Flag_HMI_RemDgssStart=0;
            hmiRemDgssStartCount = 0;
        }
    }
    else
    {
        hmiRemDgssStartCount = 0;
    }
    if (Flag_HMI_RemDgss2Start)
    {
        hmiRemDgss2StartCount ++;
        if (hmiRemDgss2StartCount > 1000)
        {
            Flag_HMI_RemDgss2Start=0;
            hmiRemDgss2StartCount = 0;
        }
    }
    else
    {
        hmiRemDgss2StartCount = 0;
    }
}

static ExecuteResult_t
Cabinet_ExecuteKnifeSwitchProcedure(CabinetContext_t* Context)
{
    ExecuteResult_t res = RESULT_SUCCESS;
    uint16_t tmp_reset_switch;
    uint16_t tmp_cap_switch[8];
    uint16_t status3 = Cabinet_GetComPowerToSectionStatus();
    AdapterStatus_t adapter_status = CAN_Adapter_GetAdapterStatus();

    // 如果发生状态转换
    if ((Context->state != Context->target_state)  &&
        (Context->target_state != CABINET_STATE_INVALID))
    {
        // 取消按钮状态
        (void)Context->switch_feed(DI_ID_SINGLE);
        (void)Context->switch_feed(DI_ID_BUS1);
    }
    // 复位
    Context->switch_list.reset_switch = (SwitchState_t)Context->switch_feed(DI_ID_RESET);
    if (Context->switch_list.reset_switch == SWITCH_ON)
    {
        // TODO:急停
        if ((Context->emergency_stop_status == true) | (NPR_FaultCode != 0))
        {
            // 复位
            Cabinet_SetCabinetReset(Context);
        }
    }
    // 远端复位
    if (Context->switch_list.manual_switch == SWITCH_ON)
    {
        tmp_reset_switch = UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_RESET);
        if (tmp_reset_switch == 1)
        {
            // TODO:急停
            if ((Context->emergency_stop_status == true) | (NPR_FaultCode != 0))
            {
                // 复位
                Cabinet_SetCabinetReset(Context);
            }
        }
    }
    // 远端控制补充电容
    if (Context->switch_list.manual_switch == SWITCH_ON)
    {
        tmp_cap_switch[0] = UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_CAP1);
        if (tmp_cap_switch[0] == 1)
        {
            Cap_Ctrl_Word.DataBit.Bit0 = !Cap_Ctrl_Word.DataBit.Bit0;
            if (Cap_Ctrl_Word.DataBit.Bit0 == 1)
            {
                Context->switch_control(DO_ID_A3QR4, SWITCH_ON);
            }
            else
            {
                Context->switch_control(DO_ID_A3QR4, SWITCH_OFF);
            }
        }

        tmp_cap_switch[1] = UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_CAP2);
        if (tmp_cap_switch[1] == 1)
        {
            Cap_Ctrl_Word.DataBit.Bit1 = !Cap_Ctrl_Word.DataBit.Bit1;
            if (Cap_Ctrl_Word.DataBit.Bit1 == 1)
            {
                Context->switch_control(DO_ID_A3QR5, SWITCH_ON);
            }
            else
            {
                Context->switch_control(DO_ID_A3QR5, SWITCH_OFF);
            }
        }

        tmp_cap_switch[2] = UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_CAP3);
        if (tmp_cap_switch[2] == 1)
        {
            Cap_Ctrl_Word.DataBit.Bit2 = !Cap_Ctrl_Word.DataBit.Bit2;
            if (Cap_Ctrl_Word.DataBit.Bit2 == 1)
            {
                Context->switch_control(DO_ID_A3QR6, SWITCH_ON);
            }
            else
            {
                Context->switch_control(DO_ID_A3QR6, SWITCH_OFF);
            }
        }

        tmp_cap_switch[3] = UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_CAP4);
        if (tmp_cap_switch[3] == 1)
        {
            Cap_Ctrl_Word.DataBit.Bit3 = !Cap_Ctrl_Word.DataBit.Bit3;
            if (Cap_Ctrl_Word.DataBit.Bit3 == 1)
            {
                Context->switch_control(DO_ID_A3QR7, SWITCH_ON);
            }
            else
            {
                Context->switch_control(DO_ID_A3QR7, SWITCH_OFF);
            }
        }

        tmp_cap_switch[4] = UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_CAP5);
        if (tmp_cap_switch[4] == 1)
        {
            Cap_Ctrl_Word.DataBit.Bit7 = !Cap_Ctrl_Word.DataBit.Bit7;
            if (Cap_Ctrl_Word.DataBit.Bit7 == 1)
            {
                Context->switch_control(DO_ID_A3QR9, SWITCH_ON);
            }
            else
            {
                Context->switch_control(DO_ID_A3QR9, SWITCH_OFF);
            }
        }

        tmp_cap_switch[5] = UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_CAP6);
        if (tmp_cap_switch[5] == 1)
        {
            Cap_Ctrl_Word.DataBit.Bit8 = !Cap_Ctrl_Word.DataBit.Bit8;
            if (Cap_Ctrl_Word.DataBit.Bit8 == 1)
            {
                Context->switch_control(DO_ID_A3QR10, SWITCH_ON);
            }
            else
            {
                Context->switch_control(DO_ID_A3QR10, SWITCH_OFF);
            }
        }

        tmp_cap_switch[6] = UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_CAP7);
        if (tmp_cap_switch[6] == 1)
        {
            Cap_Ctrl_Word.DataBit.Bit9 = !Cap_Ctrl_Word.DataBit.Bit9;
            if (Cap_Ctrl_Word.DataBit.Bit9 == 1)
            {
                Context->switch_control(DO_ID_A3QR11, SWITCH_ON);
            }
            else
            {
                Context->switch_control(DO_ID_A3QR11, SWITCH_OFF);
            }
        }

        tmp_cap_switch[7] = UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_CAP8);
        if (tmp_cap_switch[7] == 1)
        {
            Cap_Ctrl_Word.DataBit.Bit10 = !Cap_Ctrl_Word.DataBit.Bit10;
            if (Cap_Ctrl_Word.DataBit.Bit10 == 1)
            {
                Context->switch_control(DO_ID_A3QR12, SWITCH_ON);
            }
            else
            {
                Context->switch_control(DO_ID_A3QR12, SWITCH_OFF);
            }
        }
    }

    // 屏幕复位
    if(Cap_Ctrl_Word_Old.DataInt != Cap_Ctrl_Word.DataInt)
    {
        if ((Cap_Ctrl_Word.DataBit.Bit6 == 0) && (Cap_Ctrl_Word_Old.DataBit.Bit6 == 1))
        {
            // TODO:急停
            if ((Context->emergency_stop_status == true) | (NPR_FaultCode != 0))
            {
                // 复位
                Cabinet_SetCabinetReset(Context);
            }
        }
        Cap_Ctrl_Word_Old.DataInt = Cap_Ctrl_Word.DataInt;
    }

    // 使用自动重启时间判断
    if (g_cabinet_grid != 1)
    {
        if (Context->switch_list.manual_switch == SWITCH_ON)
        {
            // 如果没有发生状态转换
            if (!((Context->state != Context->target_state)  &&
                        (Context->target_state != CABINET_STATE_INVALID)))
            {
                g_cabinet_grid = UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_GRID);
            }
        }
        g_cabinet_grid_count = 0;
    }
    else
    {
        if (Cabinet_OneclickDisconnect(Context) == RESULT_SUCCESS)
        {
            g_cabinet_grid = 0;
        }
        // 一键解列指令超过60s 清空
        if (g_cabinet_grid_count > 60000)
        {
            g_cabinet_grid_count = 0;
            g_cabinet_grid = 0;
            AlarmWord2.DataBit.Bit7 = 0;
        }
        else
        {
            g_cabinet_grid_count ++;
        }
    }

    // 同步柜信号断开故障
    if ((MainStusWord.DataBit.LocRem == 1) &&
        (NPR_FaultCode == 0) &&
        ((MainSta2Word.DataBit.ParaQF2 == 1) && (MainSta2Word.DataBit.ParaQR2 == 1))
       )
    {
        if ((((status3>>11)&1) == 1) &&
            (adapter_status.sync_online_status == false)
           )
        {
            NPR_FaultCode = 33;
            FaultWord_Map(1);//FaultWord2.DataBit0
        }
    }

    // 同步柜信号断开报警
    if (adapter_status.sync_online_status == false)
    {
        Cabinet_SetAlarm(Context, ALARM_SYNC_LOST_SIGNAL, "sync lost signal");
    }

    // 检修消磁
    if ((Context->switch_list.A3K17_switch == SWITCH_ON) ||
        (Context->switch_list.A3K19_switch == SWITCH_ON))
    {
        CommSyncToSection_t status = CAN_Adapter_GetCommSyncToSectionStatus();
        AdapterStatus_t adapter_status = CAN_Adapter_GetAdapterStatus();
        u16 tmp_mainten_status = CAN_Adapter_GetMaintenStatus();
        if ((status.sync_status.bit.mainten_has_power == 0) &&
            (adapter_status.sync_online_status == true) &&
            (tmp_mainten_status == 1))
        {
            if ((Context->switch_list.A3QS1_switch == SWITCH_OFF) &&
                (Context->switch_list.A3K17_switch == SWITCH_ON))
            {
                Context->check_degauss_1_flag = true;
            }
            if ((Context->switch_list.A3QS4_switch == SWITCH_OFF) &&
                (Context->switch_list.A3K19_switch == SWITCH_ON))
            {
                Context->check_degauss_2_flag = true;
            }
            CAN_Adapter_SetMaintenStatus(0);
        }
    }
    else if (((Context->switch_list.A3QS1_switch == SWITCH_OFF) &&
              (Context->switch_list.A3K17_switch == SWITCH_OFF)) &&
             ((Context->switch_list.A3QS4_switch == SWITCH_OFF) &&
              (Context->switch_list.A3K19_switch == SWITCH_OFF))
            )
    {
        // 清空检修有电转无电信号
        CAN_Adapter_SetMaintenStatus(0);
    }

    // 单机反馈控制K1
    if ((Context->switch_list.A3QF1_switch == SWITCH_ON) && (Context->switch_list.A3QR1_switch == SWITCH_ON))
    {
        Context->switch_control(DO_ID_REMOTE_SINGLE_CTRL_FEED, SWITCH_ON);
    }
    else
    {
        Context->switch_control(DO_ID_REMOTE_SINGLE_CTRL_FEED, SWITCH_OFF);
    }

    // 并机反馈控制K5
    if ((Context->switch_list.A3QF2_switch == SWITCH_ON) && (Context->switch_list.A3QR2_switch == SWITCH_ON))
    {
        Context->switch_control(DO_ID_REMOTE_PARALEL_CTRL_FEED, SWITCH_ON);
    }
    else
    {
        Context->switch_control(DO_ID_REMOTE_PARALEL_CTRL_FEED, SWITCH_OFF);
    }

    // 消磁反馈控制K2
    if (Context->switch_last.A3QF3_switch != Context->switch_list.A3QF3_switch)
    {
        if (Context->switch_list.A3QF3_switch == SWITCH_ON)
        {
            Context->switch_control(DO_ID_K2, SWITCH_ON);
        }
        else
        {
            Context->switch_control(DO_ID_K2, SWITCH_OFF);
        }
        Context->switch_last.A3QF3_switch = Context->switch_list.A3QF3_switch;
    }

    // 消磁反馈控制K14
    if (Context->switch_last.A3QF8_switch != Context->switch_list.A3QF8_switch)
    {
        if (Context->switch_list.A3QF8_switch == SWITCH_ON)
        {
            Context->switch_control(DO_ID_K14, SWITCH_ON);
        }
        else
        {
            Context->switch_control(DO_ID_K14, SWITCH_OFF);
        }
        Context->switch_last.A3QF8_switch = Context->switch_list.A3QF8_switch;
    }

    // HMI控制投切电容
    if (Context->switch_list.manual_switch == SWITCH_OFF)
    {
        if (Cap_Ctrl_Word.DataBit.Bit0 == 1)
        {
            Cap_Ctrl_Word.DataBit.Bit0 = 1;
            Context->switch_control(DO_ID_A3QR4, SWITCH_ON);
        }
        else
        {
            Cap_Ctrl_Word.DataBit.Bit0 = 0;
            Context->switch_control(DO_ID_A3QR4, SWITCH_OFF);
        }

        if (Cap_Ctrl_Word.DataBit.Bit1 == 1)
        {
            Cap_Ctrl_Word.DataBit.Bit1 = 1;
            Context->switch_control(DO_ID_A3QR5, SWITCH_ON);
        }
        else
        {
            Cap_Ctrl_Word.DataBit.Bit1 = 0;
            Context->switch_control(DO_ID_A3QR5, SWITCH_OFF);
        }

        if (Cap_Ctrl_Word.DataBit.Bit2 == 1)
        {
            Cap_Ctrl_Word.DataBit.Bit2 = 1;
            Context->switch_control(DO_ID_A3QR6, SWITCH_ON);
        }
        else
        {
            Cap_Ctrl_Word.DataBit.Bit2 = 0;
            Context->switch_control(DO_ID_A3QR6, SWITCH_OFF);
        }

        if (Cap_Ctrl_Word.DataBit.Bit3 == 1)
        {
            Cap_Ctrl_Word.DataBit.Bit3 = 1;
            Context->switch_control(DO_ID_A3QR7, SWITCH_ON);
        }
        else
        {
            Cap_Ctrl_Word.DataBit.Bit3 = 0;
            Context->switch_control(DO_ID_A3QR7, SWITCH_OFF);
        }

        if (Cap_Ctrl_Word.DataBit.Bit7 == 1)
        {
            Cap_Ctrl_Word.DataBit.Bit7 = 1;
            Context->switch_control(DO_ID_A3QR9, SWITCH_ON);
        }
        else
        {
            Cap_Ctrl_Word.DataBit.Bit7 = 0;
            Context->switch_control(DO_ID_A3QR9, SWITCH_OFF);
        }

        if (Cap_Ctrl_Word.DataBit.Bit8 == 1)
        {
            Cap_Ctrl_Word.DataBit.Bit8 = 1;
            Context->switch_control(DO_ID_A3QR10, SWITCH_ON);
        }
        else
        {
            Cap_Ctrl_Word.DataBit.Bit8 = 0;
            Context->switch_control(DO_ID_A3QR10, SWITCH_OFF);
        }

        if (Cap_Ctrl_Word.DataBit.Bit9 == 1)
        {
            Cap_Ctrl_Word.DataBit.Bit9 = 1;
            Context->switch_control(DO_ID_A3QR11, SWITCH_ON);
        }
        else
        {
            Cap_Ctrl_Word.DataBit.Bit9 = 0;
            Context->switch_control(DO_ID_A3QR11, SWITCH_OFF);
        }

        if (Cap_Ctrl_Word.DataBit.Bit10 == 1)
        {
            Cap_Ctrl_Word.DataBit.Bit10 = 1;
            Context->switch_control(DO_ID_A3QR12, SWITCH_ON);
        }
        else
        {
            Cap_Ctrl_Word.DataBit.Bit10 = 0;
            Context->switch_control(DO_ID_A3QR12, SWITCH_OFF);
        }

        // 投切QR1、QR2
        if (HMI_Test_Mode == 1)
        {
            if (Context->state == CABINET_STATE_STANDBY)
            {
                if (Cap_Ctrl_Word.DataBit.Bit11 == 1)
                {
                    Cap_Ctrl_Word.DataBit.Bit11 = 1;
                    Context->switch_control(DO_ID_A3QR1, SWITCH_ON);
                }
                else
                {
                    Cap_Ctrl_Word.DataBit.Bit11 = 0;
                    Context->switch_control(DO_ID_A3QR1, SWITCH_OFF);
                }

                if (Cap_Ctrl_Word.DataBit.Bit12 == 1)
                {
                    Cap_Ctrl_Word.DataBit.Bit12 = 1;
                    Context->switch_control(DO_ID_A3QR2, SWITCH_ON);
                }
                else
                {
                    Cap_Ctrl_Word.DataBit.Bit12 = 0;
                    Context->switch_control(DO_ID_A3QR2, SWITCH_OFF);
                }
            }
            else if (Context->state != CABINET_STATE_STANDBY)
            {
                // 单机、并机状态下，不允许设置测试模式
                HMI_Test_Mode = 0;
            }
        }

    }

    // 刀闸QSx异常
    if ((((Context->switch_list.A3QS1_switch == SWITCH_OFF) && (Context->switch_list.A3QS4_switch == SWITCH_OFF)) &&
         ((Context->state == CABINET_STATE_SINGLE) || (Context->state == CABINET_STATE_PARALLEL))) ||
        (Context->switch_list.A3QS2_switch == SWITCH_OFF) ||
        (Context->switch_list.A3QS3_switch == SWITCH_OFF)
       )
    {
        Cabinet_SetAlarm(Context, ALARM_QSx_STATE_ERR, "A3QSx status error");
    }
    return res;
}

static void
Cabinet_ExecuteFaultAutoReset(CabinetContext_t* Context)
{
    FaultAutoRecoveryContext_t *fault_ctx = &Context->fault_recovery_ctx;

    if (fault_ctx->u16npr_old_code != NPR_FaultCode)
    {
        // 故障发生
        if (fault_ctx->u16npr_old_code == 0 && NPR_FaultCode != 0)
        {
			// 新故障
			fault_ctx->fault_status = true;
            if (NPR_FaultCode == 25 || NPR_FaultCode == 29)
            {
                fault_ctx->last_fault_timestamp = hal_timer_get_timestamp();
            }
        }

        // 故障清除
        if (NPR_FaultCode == 0 && fault_ctx->u16npr_old_code != 0)
        {
            uint16_t cleared_fault = fault_ctx->u16npr_old_code;
            uint32_t now = hal_timer_get_timestamp();
            bool allow_recovery = false;

            // 水流量故障，等待1820s
            if (cleared_fault == 25 || cleared_fault == 29)
            {
                if ((now - fault_ctx->last_fault_timestamp) <= (Auto_Restarttime_Flow * 1000))
                {
                    allow_recovery = true;
                }
                else
                {
                    allow_recovery = false;
                }
            }
            else
            {
                // 不同故障
                if (cleared_fault != fault_ctx->last_fault_code)
                {
                    allow_recovery = true;
                }
                else
                {
                    // 同一故障，是否超时
                    if ((now - fault_ctx->last_fault_timestamp) >= FAULT_RETRY_INTERVAL_MS)
                    {
                        allow_recovery = true;
                    }
                    else
                    {
                        allow_recovery = false;
                    }
                }
            }

            // 检查故障码是否在允许自动恢复的范围内
            if ((allow_recovery) && (!allow_convert_single) &&
                    (((cleared_fault >= 17) && (cleared_fault <= 22)) ||
                     (cleared_fault == 25) || (cleared_fault == 29)   ||
                     (cleared_fault == 27) ||
                     ((cleared_fault >= 31) && (cleared_fault <= 33))
                    )
               )
            {
                if (((cleared_fault >= 17) && (cleared_fault <= 22)) ||
                    (cleared_fault == 27)
                   )
                {
                    fault_ctx->last_fault_code = cleared_fault;
                    fault_ctx->last_fault_timestamp = hal_timer_get_timestamp();
                    // 恢复阶段
                    if (Context->fault_recovery_ctx.state_before_fault == CABINET_STATE_SINGLE)
                    {
                        Context->fault_recovery_state = AUTO_RECOVERY_PWR_RESTART_JUDGMENT_PROCESS;
                        allow_convert_single = false;
                    }
                    else if (Context->fault_recovery_ctx.state_before_fault == CABINET_STATE_PARALLEL)
                    {
                        Context->fault_recovery_state = AUTO_RECOVERY_REQUEST_PARALLEL;
                        // 只有故障前是并机，才执行第二次恢复
                        allow_convert_single = true;
                    }
                    else
                    {
                        Context->fault_recovery_state = AUTO_RECOVERY_IDLE;
                        allow_convert_single = false;
                    }
                    Context->fault_timer_start = hal_timer_get_timestamp();
                    Context->fault_timer_duration = Auto_Restarttime_Self * 1000;
                }
                else if ((cleared_fault == 25) || (cleared_fault == 29))
                {
                    allow_convert_single = false;
                    fault_ctx->last_fault_code = cleared_fault;
                    fault_ctx->last_fault_timestamp = hal_timer_get_timestamp();
                    // 恢复阶段
                    if ((Context->fault_recovery_ctx.state_before_fault == CABINET_STATE_SINGLE) ||
                        (Context->fault_recovery_ctx.state_before_fault == CABINET_STATE_PARALLEL))
                    {
                        Context->fault_recovery_state = AUTO_RECOVERY_PWR_RESTART_JUDGMENT_PROCESS;
                    }
                    else
                    {
                        Context->fault_recovery_state = AUTO_RECOVERY_IDLE;
                    }
                    Context->fault_timer_start = hal_timer_get_timestamp();
                    Context->fault_timer_duration = Auto_Restarttime_Self * 1000;
                }
                // 单机回路有开关断开故障
                else if (cleared_fault == 31)
                {
                    fault_ctx->last_fault_code = cleared_fault;
                    fault_ctx->last_fault_timestamp = hal_timer_get_timestamp();
                    // 恢复阶段
                    if (Context->fault_recovery_ctx.state_before_fault == CABINET_STATE_SINGLE)
                    {
                        Context->fault_recovery_state = AUTO_RECOVERY_PWR_RESTART_JUDGMENT_PROCESS;
                        allow_convert_single = false;
                    }
                    else
                    {
                        Context->fault_recovery_state = AUTO_RECOVERY_IDLE;
                        allow_convert_single = false;
                    }
                    Context->fault_timer_start = hal_timer_get_timestamp();
                    Context->fault_timer_duration = Auto_Restarttime_Self * 1000;
                }
                // 并机回路有开关断开故障
                else if (cleared_fault == 32)
                {
                    fault_ctx->last_fault_code = cleared_fault;
                    fault_ctx->last_fault_timestamp = hal_timer_get_timestamp();
                    // 恢复阶段
                    if (Context->fault_recovery_ctx.state_before_fault == CABINET_STATE_PARALLEL)
                    {
                        Context->fault_recovery_state = AUTO_RECOVERY_REQUEST_PARALLEL;
                        // 只有故障前是并机，才执行第二次恢复
                        allow_convert_single = true;
                    }
                    else
                    {
                        Context->fault_recovery_state = AUTO_RECOVERY_IDLE;
                        allow_convert_single = false;
                    }
                    Context->fault_timer_start = hal_timer_get_timestamp();
                    Context->fault_timer_duration = Auto_Restarttime_Self * 1000;
                }
                // 同步柜信号丢失故障
                else if (cleared_fault == 33)
                {
                    fault_ctx->last_fault_code = cleared_fault;
                    fault_ctx->last_fault_timestamp = hal_timer_get_timestamp();
                    // 恢复阶段
                    if (Context->fault_recovery_ctx.state_before_fault == CABINET_STATE_PARALLEL)
                    {
                        Context->fault_recovery_state = AUTO_RECOVERY_PWR_RESTART_JUDGMENT_PROCESS;
                        allow_convert_single = false;
                        Context->fault_timer_start = hal_timer_get_timestamp();
                        Context->fault_timer_duration = Auto_Restarttime_Self * 1000;
                    }
                }
            }
            else if ((allow_recovery == 0) &&
                     (allow_convert_single == 0) &&
                     ((cleared_fault != 25) && (cleared_fault != 29))
                    )
            {
                NPR_FaultCode = cleared_fault;
            }
            // 第二次恢复，转单机
            else if ((allow_convert_single) &&
                     (((cleared_fault >= 17) && (cleared_fault <= 22)) ||
                      (cleared_fault == 27) ||
                      (cleared_fault == 32)
                     )
                    )
            {
                // 清空单转并状态
                CAN_Adapter_ClearPowerStatus();
                allow_convert_single = false;
    			fault_ctx->last_fault_code = cleared_fault;
                fault_ctx->last_fault_timestamp = hal_timer_get_timestamp();
                // 恢复单机阶段
                Context->fault_recovery_state = AUTO_RECOVERY_CONNECT_SINGLE_CIRCUIT_DEGAUSS;
                Context->fault_timer_start = hal_timer_get_timestamp();
                Context->fault_timer_duration = Auto_Restarttime_Self * 1000;
            }
        }

        // 更新旧故障码记录
        fault_ctx->u16npr_old_code = NPR_FaultCode;
    }
    // 故障自启的第二次重启标志 计时
    if (allow_convert_single)
    {
        if ((Context->state == CABINET_STATE_SINGLE) ||
            (Context->state == CABINET_STATE_PARALLEL))
        {
            // 并机状态超过60s后，清空故障自启的第二次重启标志
            if (g_cabinet_auto_second_reboot_count > (60000))
            {
                g_cabinet_auto_second_reboot_count = 0;
                allow_convert_single = false;
            }
            else
            {
                g_cabinet_auto_second_reboot_count ++;
            }
        }
        else
        {
            g_cabinet_auto_second_reboot_count = 0;
        }
    }
    else
    {
        g_cabinet_auto_second_reboot_count = 0;
    }
    // 故障自启的错误计数 超时情况
    if (g_cabinet_fault_count)
    {
        if ((Context->state == CABINET_STATE_SINGLE) ||
            (Context->state == CABINET_STATE_PARALLEL))
        {
            // 运行状态超过60s后，清空错误计数标志
            if (g_cabinet_fault_code_count > (60000))
            {
                g_cabinet_fault_code_count = 0;
                g_cabinet_fault_count = 0;
                g_cabinet_fault_code = 0;
            }
            else
            {
                g_cabinet_fault_code_count ++;
            }
        }
        else
        {
            g_cabinet_fault_code_count = 0;
        }
    }
    else
    {
        g_cabinet_fault_code_count = 0;
    }
}

// 面板急停功能
static ExecuteResult_t
Cabinet_ExecuteEmergencyProcedure(CabinetContext_t* Context)
{
    ExecuteResult_t res;
    // 读取急停反馈
    Context->switch_list.emergency_stop_switch = (SwitchState_t)Context->switch_feed(DI_ID_EMERGENCY_STOP);
    // 默认读取的FPGA的IO值为1时，认为急停触发（IO_scan()可以加取反）
    if (Context->switch_list.emergency_stop_switch == SWITCH_ON)
    {
        // 设置急停状态
        Context->emergency_stop_status = true;
        Context->target_state = CABINET_STATE_INVALID;

        // 判断单机回路
        if ((Context->switch_list.A3QF1_switch == SWITCH_ON) || (Context->switch_list.A3QR1_switch == SWITCH_ON))
        {
            Context->switch_control(DO_ID_A3QR1, SWITCH_OFF);
            Context->switch_control(DO_ID_A3QF1, SWITCH_OFF);
            // 等待开关反馈
            res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF1, SWITCH_OFF, 3500, 20, 500);
            // 防止急停后，再面板消磁 switch_feedback_wait_state状态干扰
            Context->switch_feedback_wait_state = SWITCH_FEEDBACK_IDLE;
            if (res == RESULT_SUCCESS)
            {
                ;
            }
            else if (res == RESULT_WAIT)
            {
                return res;
            }
            else
            {
                Cabinet_SetAlarm(Context, ALARM_QF1_STATE_ERR, "Failed to disconnect A3QF1");
                return RESULT_FAILED;
            }
        }
        // 判断并机回路状态
        if ((Context->switch_list.A3QF2_switch == SWITCH_ON) || (Context->switch_list.A3QR2_switch == SWITCH_ON))
        {
            Context->switch_control(DO_ID_A3QR2, SWITCH_OFF);
            Context->switch_control(DO_ID_A3QF2, SWITCH_OFF);
            // 等待开关反馈
            res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF2, SWITCH_OFF, 3500, 20, 500);
            // 防止急停后，再面板消磁 switch_feedback_wait_state状态干扰
            Context->switch_feedback_wait_state = SWITCH_FEEDBACK_IDLE;
            if (res == RESULT_SUCCESS)
            {
                ;
            }
            else if (res == RESULT_WAIT)
            {
                return res;
            }
            else
            {
                Cabinet_SetAlarm(Context, ALARM_QF2_STATE_ERR, "Failed to disconnect A3QF2");
                return RESULT_FAILED;
            }
        }
        // 置故障位
        NPR_FaultCode = 26;
        Context->fault_recovery_ctx.fault_status = false;
        FaultWord1.DataBit.Bit9 = 1;
        Context->state = CABINET_STATE_STANDBY;
        Context->target_state = CABINET_STATE_INVALID;
    }
    // 工作回路，急停连锁消磁
    if (Context->switch_last.emergency_stop_switch != Context->switch_list.emergency_stop_switch)
    {
        if ((Context->switch_list.emergency_stop_switch == SWITCH_ON) &&
            (Context->switch_last.emergency_stop_switch == SWITCH_OFF))
        {
            // 急停后消磁
            if ((Context->switch_list.A3QS1_switch == SWITCH_ON) &&
                (Context->switch_list.A3K17_switch == SWITCH_OFF))
            {
                Context->panel_degauss_1_flag = true;
            }
            if ((Context->switch_list.A3QS4_switch == SWITCH_ON) &&
                (Context->switch_list.A3K19_switch == SWITCH_OFF))
            {
                Context->panel_degauss_2_flag = true;
            }
        }
        Context->switch_last.emergency_stop_switch = Context->switch_list.emergency_stop_switch;
    }
    return RESULT_SUCCESS;
}

static ExecuteResult_t
Cabinet_Execute10sDegauss1Procedure(CabinetContext_t* Context)
{
    ExecuteResult_t res = RESULT_WAIT;
    // 子状态消磁
    switch (Context->degauss1_10s_state.degauss_sub_state)
    {
        case AUTO_RECOVERY_SUB_DEGAUSS_START:
            {
                if ((Context->switch_list.A3QS1_switch == SWITCH_ON) &&
                    (Context->switch_list.A3K17_switch == SWITCH_OFF))
                {
                    static uint16_t hascycle_count = 0;
                    if (Cabinet_HasCycle(Context))
                    {
                        hascycle_count ++;
                        if (hascycle_count > 5)
                        {
                            // 发出警告
                            Cabinet_SetAlarm(Context, ALARM_HASCYCLE, "cabinet has cycle");
                            Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_FAILED;
                            return RESULT_FAILED;
                        }
                    }
                    else
                    {
                        hascycle_count = 0;
                    }
                }

                // 自复位消磁
                Context->switch_control(DO_ID_A3QR3, SWITCH_ON);
                // 等待开关反馈
                res = Cabinet_WaitForQF3Feedback(Context, SWITCH_ON, 3500, 20, 500);
                if (res == RESULT_SUCCESS)
                {
                    Context->degauss1_10s_state.degauss_delay_ms = ((uint32_t)HMI_Dgss_Time * 1000L);
                    Context->degauss1_10s_state.degauss_start_time = hal_timer_get_timestamp();
                    Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_WAIT;
                    res = RESULT_WAIT;
                }
                else if (res == RESULT_WAIT)
                {
                   ;
                }
                else
                {
                    // 消磁命令执行失败
                    Cabinet_SetAlarm(Context, ALARM_QR3_STATE_ERR, "Recovery degauss command failed");
                    Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_FAILED;
                    res = RESULT_FAILED;
                }
            }
            break;
        case AUTO_RECOVERY_SUB_DEGAUSS_WAIT:
            {
                // 等待消磁
                uint32_t now = hal_timer_get_timestamp();
                if (now - Context->degauss1_10s_state.degauss_start_time >= Context->degauss1_10s_state.degauss_delay_ms)
                {
                    Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_DONE;
                }
                res = RESULT_WAIT;
            }
            break;
        case AUTO_RECOVERY_SUB_DEGAUSS_DONE:
            {
                // 断开消磁
                Context->switch_control(DO_ID_A3QR3, SWITCH_OFF);
                // 等待开关反馈
                res = Cabinet_WaitForQF3Feedback(Context, SWITCH_OFF, 3500, 20, 500);
                if (res == RESULT_SUCCESS)
                {
                    Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                }
                else if (res == RESULT_WAIT)
                {
                    ;
                }
                else
                {
                    Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_FAILED;
                    res = RESULT_FAILED;
                }
            }
            break;
        case AUTO_RECOVERY_SUB_DEGAUSS_FAILED:
            {
                // 失败
                Context->switch_control(DO_ID_A3QR3, SWITCH_OFF);
                Cabinet_SetAlarm(Context, ALARM_QR3_STATE_ERR, "degauss failed");
                Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                res = RESULT_FAILED;
            }
            break;
        default:
            {
                Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_START;
                res = RESULT_INVALID_STATE;
            }
            break;
    }
    return res;
}

static ExecuteResult_t
Cabinet_Execute10sDegauss2Procedure(CabinetContext_t* Context)
{
    ExecuteResult_t res = RESULT_WAIT;
    // 子状态消磁
    switch (Context->degauss2_10s_state.degauss_sub_state)
    {
        case AUTO_RECOVERY_SUB_DEGAUSS_START:
            {
                if ((Context->switch_list.A3QS4_switch == SWITCH_ON) &&
                    (Context->switch_list.A3K19_switch == SWITCH_OFF))
                {
                    static uint16_t hascycle_count = 0;
                    if (Cabinet_HasCycle(Context))
                    {
                        hascycle_count ++;
                        if (hascycle_count > 5)
                        {
                            // 发出警告
                            Cabinet_SetAlarm(Context, ALARM_HASCYCLE, "cabinet has cycle");
                            Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_FAILED;
                            return RESULT_FAILED;
                        }
                    }
                    else
                    {
                        hascycle_count = 0;
                    }
                }

                // 自复位消磁
                Context->switch_control(DO_ID_A3QR8, SWITCH_ON);
                // 等待开关反馈
                res = Cabinet_WaitForQF8Feedback(Context, SWITCH_ON, 3500, 20, 500);
                if (res == RESULT_SUCCESS)
                {
                    Context->degauss2_10s_state.degauss_delay_ms = ((uint32_t)HMI_Dgss_Time * 1000L);
                    Context->degauss2_10s_state.degauss_start_time = hal_timer_get_timestamp();
                    Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_WAIT;
                    res = RESULT_WAIT;
                }
                else if (res == RESULT_WAIT)
                {
                   ;
                }
                else
                {
                    // 消磁命令执行失败
                    Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_FAILED;
                    res = RESULT_FAILED;
                }
            }
            break;
        case AUTO_RECOVERY_SUB_DEGAUSS_WAIT:
            {
                // 等待消磁
                uint32_t now = hal_timer_get_timestamp();
                if (now - Context->degauss2_10s_state.degauss_start_time >= Context->degauss2_10s_state.degauss_delay_ms)
                {
                    Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_DONE;
                }
                res = RESULT_WAIT;
            }
            break;
        case AUTO_RECOVERY_SUB_DEGAUSS_DONE:
            {
                // 断开消磁
                Context->switch_control(DO_ID_A3QR8, SWITCH_OFF);
                // 等待开关反馈
                res = Cabinet_WaitForQF8Feedback(Context, SWITCH_OFF, 3500, 20, 500);
                if (res == RESULT_SUCCESS)
                {
                    Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                }
                else if (res == RESULT_WAIT)
                {
                    ;
                }
                else
                {
                    Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_FAILED;
                    res = RESULT_FAILED;
                }
            }
            break;
        case AUTO_RECOVERY_SUB_DEGAUSS_FAILED:
            {
                // 失败
                Context->switch_control(DO_ID_A3QR8, SWITCH_OFF);
                Cabinet_SetAlarm(Context, ALARM_QR8_STATE_ERR, "Recovery degauss command failed");
                Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                res = RESULT_FAILED;
            }
            break;
        default:
            {
                Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_START;
                res = RESULT_INVALID_STATE;
            }
            break;
    }
    return res;
}

static ExecuteResult_t
Cabinet_ExecuteEmergencyStopDegaussProcedure(CabinetContext_t* Context)
{
    static uint16_t fltCount = 0;
    static uint16_t delay_count = 0;
	ExecuteResult_t res;
    // 检修回路接通则故障消磁不执行
    if ((Context->switch_list.A3K17_switch == SWITCH_ON) &&
        (Context->switch_list.A3K19_switch == SWITCH_ON))
    {
        return RESULT_INVALID_STATE;
    }
    if ((NPR_FaultCode != 0) && (Context->fault_recovery_ctx.fault_status == true))
    {
        if (fltCount < 50)
        {
            fltCount ++;
            return RESULT_WAIT;
        }
        fltCount = 0;
        // 进入消磁前保存故障前的状态
        Context->fault_recovery_ctx.state_before_fault = Context->state;
        // 设置急停状态
        Context->emergency_stop_status = true;
        Context->target_state = CABINET_STATE_INVALID;

        // 判断单机回路
        if ((Context->switch_list.A3QF1_switch == SWITCH_ON) || (Context->switch_list.A3QR1_switch == SWITCH_ON))
        {
            Context->switch_control(DO_ID_A3QR1, SWITCH_OFF);
            Context->switch_control(DO_ID_A3QF1, SWITCH_OFF);
            // 等待开关反馈
            res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF1, SWITCH_OFF, 3500, 20, 500);
            // 防止急停后，再面板消磁 switch_feedback_wait_state状态干扰
            Context->switch_feedback_wait_state = SWITCH_FEEDBACK_IDLE;
            if (res == RESULT_SUCCESS)
            {
                ;
            }
            else if (res == RESULT_WAIT)
            {
                return res;
            }
            else
            {
                Cabinet_SetAlarm(Context, ALARM_NONE, "Failed to disconnect A3QF1");
                return RESULT_FAILED;
            }
        }
        // 判断并机回路状态
        if ((Context->switch_list.A3QF2_switch == SWITCH_ON) || (Context->switch_list.A3QR2_switch == SWITCH_ON))
        {
            Context->switch_control(DO_ID_A3QR2, SWITCH_OFF);
            Context->switch_control(DO_ID_A3QF2, SWITCH_OFF);
            if (Context->state == CABINET_STATE_PARALLEL)
            {
                // 退过激
                CAN_Adapter_SetAvoidOverdrive(1);
            }
            // 等待开关反馈
            res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF2, SWITCH_OFF, 3500, 20, 500);
            // 防止急停后，再面板消磁 switch_feedback_wait_state状态干扰
            Context->switch_feedback_wait_state = SWITCH_FEEDBACK_IDLE;
            if (res == RESULT_SUCCESS)
            {
                ;
            }
            else if (res == RESULT_WAIT)
            {
                return res;
            }
            else
            {
                Cabinet_SetAlarm(Context, ALARM_NONE, "Failed to disconnect A3QF2");
                return RESULT_FAILED;
            }
        }

        Cabinet_ExecuteFaultAutoReset(Context);
        // 清空状态
        Context->switch_list.single_switch = SWITCH_OFF;
        Context->switch_list.bus1_switch = SWITCH_OFF;

        Context->state = CABINET_STATE_STANDBY;
        Context->target_state = CABINET_STATE_INVALID;
        Context->flt_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_START;
        Context->fault_recovery_ctx.fault_status = false;
        delay_count = 0;
    }

	// 子状态消磁
	switch (Context->flt_degauss_sub_state)
	{
		case AUTO_RECOVERY_SUB_DEGAUSS_START:
			{
                static uint16_t hascycle_count = 0;

                // 延时500ms,再消磁
                if (delay_count < 500)
                {
                    delay_count ++;
                    return RESULT_WAIT;
                }
                if (Cabinet_HasCycle(Context))
                {
                    hascycle_count ++;
                    if (hascycle_count > 5)
                    {
                        // 发出警告
                        Cabinet_SetAlarm(Context, ALARM_HASCYCLE, "cabinet has cycle");
                        Context->flt_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_FAILED;
                        return RESULT_FAILED;
                    }
                }
                else
                {
                    hascycle_count = 0;
                }

				// 自复位消磁
				ExecuteResult_t degauss_res = Cabinet_ExecuteDegaussActionStart(Context, (uint32_t)HMI_Dgss_Time * 1000L);
				if (degauss_res == RESULT_SUCCESS)
				{
					Context->flt_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_WAIT;
				}
				else if (degauss_res == RESULT_FAILED)
				{
					Context->flt_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_FAILED;
				}
			}
			break;
		case AUTO_RECOVERY_SUB_DEGAUSS_WAIT:
			{
				// 等待消磁
				uint32_t now = hal_timer_get_timestamp();
				if (now - Context->recovery_degauss_start_time >= Context->recovery_degauss_delay_ms)
				{
					Context->flt_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_DONE;
				}
			}
			break;
		case AUTO_RECOVERY_SUB_DEGAUSS_DONE:
			{
				res = Cabinet_ExecuteDegaussActionEnd(Context);
				if (res == RESULT_SUCCESS)
				{
                    // 取消退过激
                    CAN_Adapter_SetAvoidOverdrive(0);
                    Context->recovery_degauss_delay_ms = 0;
                    Context->recovery_degauss_start_time = 0;
                    Context->flt_degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
			        Context->emergency_stop_status = false;
                    // 远控时才允许复位
                    if (Context->switch_list.manual_switch == SWITCH_ON)
                    {
                        if (g_cabinet_fault_code == NPR_FaultCode)
                        {
                            g_cabinet_fault_count ++;
                            if (g_cabinet_fault_count > 2)
                            {
                                g_cabinet_fault_count = 2;
                            }
                        }
                        else
                        {
                            if (g_cabinet_fault_count > 0)
                            {
                                g_cabinet_fault_count --;
                            }
                        }
                        // 记录故障标志
                        g_cabinet_fault_code = NPR_FaultCode;
                        //
                        if (((Context->fault_recovery_ctx.state_before_fault == CABINET_STATE_SINGLE) && (g_cabinet_fault_count<1)) ||
                                ((Context->fault_recovery_ctx.state_before_fault == CABINET_STATE_PARALLEL) && (g_cabinet_fault_count<2)))
                        {
                            uint16_t sync_status = Cabinet_GetComPowerToSectionStatus();
                            AdapterStatus_t sync_adapter_status = CAN_Adapter_GetAdapterStatus();

                            if (((NPR_FaultCode >= 17) && (NPR_FaultCode <= 22)) ||
                                (NPR_FaultCode == 27) ||
                                (NPR_FaultCode == 31) ||
                                (NPR_FaultCode == 32) ||
                                ((NPR_FaultCode == 33) && ((((sync_status>>11)&1) == 0) ||
                                                           (sync_adapter_status.sync_online_status == true)
                                                          ))
                               )
                            {
                                NPR_FaultCode = 0;
                                MainSta2Word.DataBit.SingQF1 = 0;
                                MainSta2Word.DataBit.SingQR1 = 0;
                                MainSta2Word.DataBit.ParaQF2 = 0;
                                MainSta2Word.DataBit.ParaQR2 = 0;
                                FaultWord_Clear(17);
                                FaultWord_Clear(19);
                                FaultWord_Clear(18);
                                FaultWord_Clear(20);
                                FaultWord_Clear(21);
                                FaultWord_Clear(22);
                                FaultWord_Clear(1); //清空NPR_FaultCode=33
                                AlarmWord_Clear(16);//清空告警码16
                                FaultWord_Clear(27);
                                FaultWord_Clear(31);
                                FaultWord_Clear(32);
                            }
                        }
                    }
				}
				else if (res == RESULT_WAIT)
				{
					return res;
				}
				else
				{
					Context->flt_degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
					return res;
				}

				Context->flt_degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
			}
			break;
		case AUTO_RECOVERY_SUB_DEGAUSS_FAILED:
			{
				// 失败
				Context->flt_degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
		        Context->emergency_stop_status = false;
                delay_count = 0;
			}
			break;
		default:
			{
				Context->flt_degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                delay_count = 0;
			}
			break;
	}
    return RESULT_EMERGENCY_STOP;
}

static ExecuteResult_t
Cabinet_PanelDegauss1Procedure(CabinetContext_t* Context)
{
    ExecuteResult_t demag_result;

    // 手动模式
    if (Context->switch_list.manual_switch == SWITCH_OFF)
    {
        if (Context->panel_degauss_1_flag == false)
        {
            Context->switch_last.short_switch = (SwitchState_t)Context->switch_feed(DI_ID_SHORT1);
            if (Context->switch_last.short_switch == SWITCH_ON)
            {
                Context->panel_degauss_1_flag = true;
            }
        }
    }
    // 自动模式
    else if (Context->switch_list.manual_switch == SWITCH_ON)
    {
        if (Context->panel_degauss_1_flag == false)
        {
            Context->switch_last.short_switch = (SwitchState_t)
            ((Context->switch_feed(DI_ID_REM_SHORT1_START)) ||
             ((UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_SHORT)==1)?1:0));
            if (Context->switch_last.short_switch == SWITCH_ON)
            {
                Context->panel_degauss_1_flag = true;
            }
        }
    }

    if (Context->panel_degauss_1_flag == true)
    {
        // 检修回路
        if ((Context->switch_list.A3QS1_switch == SWITCH_OFF) &&
            (Context->switch_list.A3K17_switch == SWITCH_ON))
        {
            CommSyncToSection_t status = CAN_Adapter_GetCommSyncToSectionStatus();
            AdapterStatus_t adapter_status = CAN_Adapter_GetAdapterStatus();
            //同步柜判断有电则退出;同步柜通信断了则退出
            if ((status.sync_status.bit.mainten_has_power != 0) ||
                (adapter_status.sync_online_status == false))
            {
                // 发出警告
                Cabinet_SetAlarm(Context, ALARM_HASCYCLE, "Current is on");
                // 根据状态进行回调
                Context->switch_control(DO_ID_SHORT_SET, SWITCH_OFF);
                Context->panel_degauss_1_flag = false;
                Context->switch_last.short_switch = SWITCH_OFF;
                Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                // 断开消磁
                Context->switch_control(DO_ID_A3QR3, SWITCH_OFF);
                return RESULT_FAILED;
            }
        }
        // 工作回路
        if ((Context->switch_list.A3QS1_switch == SWITCH_ON) &&
            (Context->switch_list.A3K17_switch == SWITCH_OFF))
        {
            // 判断是否发生状态转换
            if (((Context->state != Context->target_state)  && (Context->target_state != CABINET_STATE_INVALID)) ||
                (Context->state != CABINET_STATE_STANDBY))
            {
                Cabinet_SetAlarm(Context, ALARM_HASCYCLE, "has cycle,execution of panel demagnetization failed");
                // 根据状态进行回调
                Context->switch_control(DO_ID_SHORT_SET, SWITCH_OFF);
                Context->panel_degauss_1_flag = false;
                Context->switch_last.short_switch = SWITCH_OFF;
                Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                // 断开消磁
                Context->switch_control(DO_ID_A3QR3, SWITCH_OFF);
                return RESULT_FAILED;
            }
        }

        if (!Cabinet_SwitchIsMatchShortMode(Context))
        {
            // 发出警告
            Cabinet_SetAlarm(Context, ALARM_CABINET_SWITCH_MISMATCH, "all switch status abnormal");
            // 根据状态进行回调
            Context->switch_control(DO_ID_SHORT_SET, SWITCH_OFF);
            Context->panel_degauss_1_flag = false;
            Context->switch_last.short_switch = SWITCH_OFF;
            Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
            // 断开消磁
            Context->switch_control(DO_ID_A3QR3, SWITCH_OFF);
            return RESULT_FAILED;
        }

        demag_result = Cabinet_Execute10sDegauss1Procedure(Context);
        if ((demag_result == RESULT_SUCCESS) || (demag_result == RESULT_FAILED))
        {
            Context->panel_degauss_1_flag = false;
            if (demag_result == RESULT_FAILED)
            {
                // 发出警告
                Cabinet_SetAlarm(Context, ALARM_QR3_STATE_ERR, "QR3 ctrl failed");
                // 根据状态进行回调
                Context->switch_control(DO_ID_SHORT_SET, SWITCH_OFF);
                Context->panel_degauss_1_flag = false;
                Context->switch_last.short_switch = SWITCH_OFF;
                Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                // 断开消磁
                Context->switch_control(DO_ID_A3QR3, SWITCH_OFF);
                return RESULT_FAILED;
            }
        }
    }
    return RESULT_SUCCESS;
}

static ExecuteResult_t
Cabinet_PanelDegauss2Procedure(CabinetContext_t* Context)
{
    ExecuteResult_t demag_result;

    // 手动模式
    if (Context->switch_list.manual_switch == SWITCH_OFF)
    {
        if (Context->panel_degauss_2_flag == false)
        {
            Context->switch_last.short2_switch = (SwitchState_t)Context->switch_feed(DI_ID_SHORT2);
            if (Context->switch_last.short2_switch == SWITCH_ON)
            {
                Context->panel_degauss_2_flag = true;
            }
        }
    }
    // 自动模式
    else if (Context->switch_list.manual_switch == SWITCH_ON)
    {
        if (Context->panel_degauss_2_flag == false)
        {
            Context->switch_last.short2_switch = (SwitchState_t)
            ((Context->switch_feed(DI_ID_REM_SHORT2_START)) ||
             ((UART485_Adapter_GetRemoteSwitchCtrlStatus(UART485_ID_REM_SHORT2)==1)?1:0));
            if (Context->switch_last.short2_switch == SWITCH_ON)
            {
                Context->panel_degauss_2_flag = true;
            }
        }
    }

    if (Context->panel_degauss_2_flag == true)
    {
        // 检修回路
        if ((Context->switch_list.A3QS4_switch == SWITCH_OFF) &&
            (Context->switch_list.A3K19_switch == SWITCH_ON))
        {
            // 同步柜判断有电则退出
        	CommSyncToSection_t status = CAN_Adapter_GetCommSyncToSectionStatus();
			AdapterStatus_t adapter_status = CAN_Adapter_GetAdapterStatus();
			//同步柜判断有电则退出;同步柜通信断了则退出
			if ((status.sync_status.bit.mainten_has_power != 0) ||
				(adapter_status.sync_online_status == false))
			{
                // 发出警告
                Cabinet_SetAlarm(Context, ALARM_HASCYCLE, "Current is on");
                // 根据状态进行回调
                Context->switch_control(DO_ID_SHORT2_SET, SWITCH_OFF);
                Context->panel_degauss_2_flag = false;
                Context->switch_last.short2_switch = SWITCH_OFF;
                Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                // 断开消磁
                Context->switch_control(DO_ID_A3QR8, SWITCH_OFF);
                return RESULT_FAILED;
            }
        }
        // 工作回路
        if ((Context->switch_list.A3QS4_switch == SWITCH_ON) &&
            (Context->switch_list.A3K19_switch == SWITCH_OFF))
        {
            // 判断是否发生状态转换
            if (((Context->state != Context->target_state)  && (Context->target_state != CABINET_STATE_INVALID)) ||
                (Context->state != CABINET_STATE_STANDBY))
            {
                Cabinet_SetAlarm(Context, ALARM_HASCYCLE, "has cycle,execution of panel demagnetization failed");
                // 根据状态进行回调
                Context->switch_control(DO_ID_SHORT2_SET, SWITCH_OFF);
                Context->panel_degauss_2_flag = false;
                Context->switch_last.short2_switch = SWITCH_OFF;
                Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                // 断开消磁
                Context->switch_control(DO_ID_A3QR8, SWITCH_OFF);
                return RESULT_FAILED;
            }
        }

        if (!Cabinet_SwitchIsMatchShortMode(Context))
        {
            // 发出警告
            Cabinet_SetAlarm(Context, ALARM_CABINET_SWITCH_MISMATCH, "all switch status abnormal");
            // 根据状态进行回调
            Context->switch_control(DO_ID_SHORT2_SET, SWITCH_OFF);
            Context->panel_degauss_2_flag = false;
            Context->switch_last.short2_switch = SWITCH_OFF;
            Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
            // 断开消磁
            Context->switch_control(DO_ID_A3QR8, SWITCH_OFF);
            return RESULT_FAILED;
        }

        demag_result = Cabinet_Execute10sDegauss2Procedure(Context);
        if ((demag_result == RESULT_SUCCESS) || (demag_result == RESULT_FAILED))
        {
            Context->panel_degauss_2_flag = false;
            if (demag_result == RESULT_FAILED)
            {
                // 发出警告
                Cabinet_SetAlarm(Context, ALARM_QR8_STATE_ERR, "QR8 ctrl failed");
                // 根据状态进行回调
                Context->switch_control(DO_ID_SHORT2_SET, SWITCH_OFF);
                Context->panel_degauss_2_flag = false;
                Context->switch_last.short2_switch = SWITCH_OFF;
                Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                // 断开消磁
                Context->switch_control(DO_ID_A3QR8, SWITCH_OFF);
                return RESULT_FAILED;
            }
        }
    }
    return RESULT_SUCCESS;
}

static ExecuteResult_t
Cabinet_CheckLpDegauss1Procedure(CabinetContext_t* Context)
{
    ExecuteResult_t demag_result;

    if (Context->check_degauss_1_flag == true)
    {
        // 检修回路
        if ((Context->switch_list.A3QS1_switch == SWITCH_OFF) &&
            (Context->switch_list.A3K17_switch == SWITCH_ON))
        {
            CommSyncToSection_t status = CAN_Adapter_GetCommSyncToSectionStatus();
            AdapterStatus_t adapter_status = CAN_Adapter_GetAdapterStatus();
            //同步柜判断有电则退出;同步柜通信断了则退出
            if ((status.sync_status.bit.mainten_has_power != 0) ||
                (adapter_status.sync_online_status == false))
            {
                // 发出警告
                Cabinet_SetAlarm(Context, ALARM_HASCYCLE, "Current is on");
                // 根据状态进行回调
                Context->switch_control(DO_ID_SHORT_SET, SWITCH_OFF);
                Context->check_degauss_1_flag = false;
                Context->switch_last.short_switch = SWITCH_OFF;
                Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                // 断开消磁
                Context->switch_control(DO_ID_A3QR3, SWITCH_OFF);
                return RESULT_FAILED;
            }
        }

        if (!Cabinet_SwitchIsMatchShortMode(Context))
        {
            // 发出警告
            Cabinet_SetAlarm(Context, ALARM_CABINET_SWITCH_MISMATCH, "all switch status abnormal");
            // 根据状态进行回调
            Context->switch_control(DO_ID_SHORT_SET, SWITCH_OFF);
            Context->check_degauss_1_flag = false;
            Context->switch_last.short_switch = SWITCH_OFF;
            Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
            // 断开消磁
            Context->switch_control(DO_ID_A3QR3, SWITCH_OFF);
            return RESULT_FAILED;
        }

        demag_result = Cabinet_Execute10sDegauss1Procedure(Context);
        if ((demag_result == RESULT_SUCCESS) || (demag_result == RESULT_FAILED))
        {
            Context->check_degauss_1_flag = false;
            if (demag_result == RESULT_FAILED)
            {
                // 发出警告
                Cabinet_SetAlarm(Context, ALARM_QR3_STATE_ERR, "QR3 ctrl failed");
                // 根据状态进行回调
                Context->switch_control(DO_ID_SHORT_SET, SWITCH_OFF);
                Context->check_degauss_1_flag = false;
                Context->switch_last.short_switch = SWITCH_OFF;
                Context->degauss1_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                // 断开消磁
                Context->switch_control(DO_ID_A3QR3, SWITCH_OFF);
                return RESULT_FAILED;
            }
        }
    }
    return RESULT_SUCCESS;
}

static ExecuteResult_t
Cabinet_CheckLpDegauss2Procedure(CabinetContext_t* Context)
{
    ExecuteResult_t demag_result;

    if (Context->check_degauss_2_flag == true)
    {
        // 检修回路
        if ((Context->switch_list.A3QS4_switch == SWITCH_OFF) &&
            (Context->switch_list.A3K19_switch == SWITCH_ON))
        {
            // 同步柜判断有电则退出
        	CommSyncToSection_t status = CAN_Adapter_GetCommSyncToSectionStatus();
			AdapterStatus_t adapter_status = CAN_Adapter_GetAdapterStatus();
			//同步柜判断有电则退出;同步柜通信断了则退出
			if ((status.sync_status.bit.mainten_has_power != 0) ||
				(adapter_status.sync_online_status == false))
			{
                // 发出警告
                Cabinet_SetAlarm(Context, ALARM_HASCYCLE, "Current is on");
                // 根据状态进行回调
                Context->switch_control(DO_ID_SHORT2_SET, SWITCH_OFF);
                Context->check_degauss_2_flag = false;
                Context->switch_last.short2_switch = SWITCH_OFF;
                Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                // 断开消磁
                Context->switch_control(DO_ID_A3QR8, SWITCH_OFF);
                return RESULT_FAILED;
            }
        }
        // 工作回路
        if ((Context->switch_list.A3QS4_switch == SWITCH_ON) &&
            (Context->switch_list.A3K19_switch == SWITCH_OFF))
        {
            // 判断是否发生状态转换
            if (((Context->state != Context->target_state)  && (Context->target_state != CABINET_STATE_INVALID)) ||
                (Context->state != CABINET_STATE_STANDBY))
            {
                Cabinet_SetAlarm(Context, ALARM_HASCYCLE, "has cycle,execution of panel demagnetization failed");
                // 根据状态进行回调
                Context->switch_control(DO_ID_SHORT2_SET, SWITCH_OFF);
                Context->check_degauss_2_flag = false;
                Context->switch_last.short2_switch = SWITCH_OFF;
                Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                // 断开消磁
                Context->switch_control(DO_ID_A3QR8, SWITCH_OFF);
                return RESULT_FAILED;
            }
        }

        if (!Cabinet_SwitchIsMatchShortMode(Context))
        {
            // 发出警告
            Cabinet_SetAlarm(Context, ALARM_CABINET_SWITCH_MISMATCH, "all switch status abnormal");
            // 根据状态进行回调
            Context->switch_control(DO_ID_SHORT2_SET, SWITCH_OFF);
            Context->check_degauss_2_flag = false;
            Context->switch_last.short2_switch = SWITCH_OFF;
            Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
            // 断开消磁
            Context->switch_control(DO_ID_A3QR8, SWITCH_OFF);
            return RESULT_FAILED;
        }

        demag_result = Cabinet_Execute10sDegauss2Procedure(Context);
        if ((demag_result == RESULT_SUCCESS) || (demag_result == RESULT_FAILED))
        {
            Context->check_degauss_2_flag = false;
            if (demag_result == RESULT_FAILED)
            {
                // 发出警告
                Cabinet_SetAlarm(Context, ALARM_QR8_STATE_ERR, "QR8 ctrl failed");
                // 根据状态进行回调
                Context->switch_control(DO_ID_SHORT2_SET, SWITCH_OFF);
                Context->check_degauss_2_flag = false;
                Context->switch_last.short2_switch = SWITCH_OFF;
                Context->degauss2_10s_state.degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                // 断开消磁
                Context->switch_control(DO_ID_A3QR8, SWITCH_OFF);
                return RESULT_FAILED;
            }
        }
    }
    return RESULT_SUCCESS;
}

static inline ExecuteResult_t
Cabinet_ExecuteDegaussActionStart(CabinetContext_t* Context, uint32_t DelayMs)
{
    static bool qr3_started = false;
    static bool qr8_started = false;
    ExecuteResult_t demag_result;
    bool need_qr3 = (Context->switch_list.A3QS1_switch == SWITCH_ON) &&
                    (Context->switch_list.A3K17_switch == SWITCH_OFF);
    bool need_qr8 = (Context->switch_list.A3QS4_switch == SWITCH_ON) &&
                    (Context->switch_list.A3K19_switch == SWITCH_OFF);

    // 至少有一路需要消磁
    if (!need_qr3 && !need_qr8)
    {
        Context->recovery_degauss_delay_ms = 0;
        Context->recovery_degauss_start_time = 0;
        Cabinet_SetAlarm(Context, ALARM_QSx_STATE_ERR, "A3QSx switch state error");
        Cabinet_ErrBranch(Context);
        qr3_started = false;
        qr8_started = false;
        return RESULT_FAILED;
    }

    // 1号消磁
    if (need_qr3 && !qr3_started)
    {
        Context->switch_control(DO_ID_A3QR3, SWITCH_ON);
        demag_result = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF3, SWITCH_ON, 3500, 20, 500);
        if (demag_result == RESULT_WAIT)
        {
            return demag_result;
        }
        else if (demag_result != RESULT_SUCCESS)
        {
            Context->recovery_degauss_delay_ms = 0;
            Context->recovery_degauss_start_time = 0;
            Context->switch_control(DO_ID_A3QR3, SWITCH_OFF);
            Cabinet_SetAlarm(Context, ALARM_QR3_STATE_ERR, "QR3 switch feedback failed");
            Cabinet_ErrBranch(Context);
            qr3_started = false;
            qr8_started = false;
            return RESULT_FAILED;
        }
        qr3_started = true;
    }

    // 2号消磁
    if (need_qr8 && !qr8_started)
    {
        Context->switch_control(DO_ID_A3QR8, SWITCH_ON);
        demag_result = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF8, SWITCH_ON, 3500, 20, 500);
        if (demag_result == RESULT_WAIT)
        {
            return demag_result;
        }
        else if (demag_result != RESULT_SUCCESS)
        {
            Context->recovery_degauss_delay_ms = 0;
            Context->recovery_degauss_start_time = 0;
            Context->switch_control(DO_ID_A3QR8, SWITCH_OFF);
            Cabinet_SetAlarm(Context, ALARM_QR8_STATE_ERR, "QR8 switch feedback failed");
            Cabinet_ErrBranch(Context);
            qr3_started = false;
            qr8_started = false;
            return RESULT_FAILED;
        }
        qr8_started = true;
    }

    // 开启计时
    Context->recovery_degauss_delay_ms = DelayMs;
    Context->recovery_degauss_start_time = hal_timer_get_timestamp();
    qr3_started = false;
    qr8_started = false;
    return RESULT_SUCCESS;
}

static inline ExecuteResult_t
Cabinet_ExecuteDegaussActionEnd(CabinetContext_t* Context)
{
    static bool qr3_started = false;
    static bool qr8_started = false;
    ExecuteResult_t demag_result;
    bool need_qr3 = (Context->switch_list.A3QS1_switch == SWITCH_ON) &&
                    (Context->switch_list.A3K17_switch == SWITCH_OFF);
    bool need_qr8 = (Context->switch_list.A3QS4_switch == SWITCH_ON) &&
                    (Context->switch_list.A3K19_switch == SWITCH_OFF);

    // 至少有一路需要断开消磁
    if (!need_qr3 && !need_qr8)
    {
        Cabinet_SetAlarm(Context, ALARM_QSx_STATE_ERR, "A3QSx switch state error");
        Cabinet_ErrBranch(Context);
        qr3_started = false;
        qr8_started = false;
        return RESULT_FAILED;
    }

    // 1号消磁QR3断开
    if (need_qr3 && !qr3_started)
    {
        Context->switch_control(DO_ID_A3QR3, SWITCH_OFF);
        demag_result = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF3, SWITCH_OFF, 3500, 20, 500);
        if (demag_result == RESULT_WAIT)
        {
            return demag_result;
        }
        else if (demag_result != RESULT_SUCCESS)
        {
            Cabinet_SetAlarm(Context, ALARM_QR3_STATE_ERR, "QR3 switch deassert feedback failed");
            Cabinet_ErrBranch(Context);
            qr3_started = false;
            qr8_started = false;
            return RESULT_FAILED;
        }
        qr3_started = true;
    }

    // 2号消磁QR8断开
    if (need_qr8 && !qr8_started)
    {
        Context->switch_control(DO_ID_A3QR8, SWITCH_OFF);
        demag_result = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF8, SWITCH_OFF, 3500, 20, 500);
        if (demag_result == RESULT_WAIT)
        {
            return demag_result;
        }
        else if (demag_result != RESULT_SUCCESS)
        {
            Cabinet_SetAlarm(Context, ALARM_QR8_STATE_ERR, "QR8 switch deassert feedback failed");
            Cabinet_ErrBranch(Context);
            qr3_started = false;
            qr8_started = false;
            return RESULT_FAILED;
        }
        qr8_started = true;
    }

    qr3_started = false;
    qr8_started = false;
    return RESULT_SUCCESS;
}

static ExecuteResult_t
Cabinet_ExecuteLogicDegaussStart(CabinetContext_t* Context, uint32_t DelayMs)
{
    static bool qr3_started = false;
    static bool qr8_started = false;
    ExecuteResult_t demag_result;
    bool need_qr3 = (Context->switch_list.A3QS1_switch == SWITCH_ON) &&
                    (Context->switch_list.A3K17_switch == SWITCH_OFF);
    bool need_qr8 = (Context->switch_list.A3QS4_switch == SWITCH_ON) &&
                    (Context->switch_list.A3K19_switch == SWITCH_OFF);

    // 至少有一路需要消磁
    if (!need_qr3 && !need_qr8)
    {
        Context->demagnetize_state = DEMAGNETIZE_FAILED;
        Cabinet_SetAlarm(Context, ALARM_QSx_STATE_ERR, "A3QSx switch state error");
        Cabinet_ErrBranch(Context);
        qr3_started = false;
        qr8_started = false;
        return RESULT_FAILED;
    }

    // 1号消磁
    if (need_qr3 && !qr3_started)
    {
        Context->switch_control(DO_ID_A3QR3, SWITCH_ON);
        demag_result = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF3, SWITCH_ON, 3500, 20, 500);
        if (demag_result == RESULT_WAIT)
        {
            return demag_result;
        }
        else if (demag_result != RESULT_SUCCESS)
        {
            Context->demagnetize_state = DEMAGNETIZE_FAILED;
            Context->switch_control(DO_ID_A3QR3, SWITCH_OFF);
            Cabinet_SetAlarm(Context, ALARM_QR3_STATE_ERR, "QR3 switch feedback failed");
            Cabinet_ErrBranch(Context);
            qr3_started = false;
            qr8_started = false;
            return RESULT_FAILED;
        }
        qr3_started = true;
    }

    // 2号消磁
    if (need_qr8 && !qr8_started)
    {
        Context->switch_control(DO_ID_A3QR8, SWITCH_ON);
        demag_result = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF8, SWITCH_ON, 3500, 20, 500);
        if (demag_result == RESULT_WAIT)
        {
            return demag_result;
        }
        else if (demag_result != RESULT_SUCCESS)
        {
            Context->demagnetize_state = DEMAGNETIZE_FAILED;
            Context->switch_control(DO_ID_A3QR8, SWITCH_OFF);
            Cabinet_SetAlarm(Context, ALARM_QR8_STATE_ERR, "QR8 switch feedback failed");
            Cabinet_ErrBranch(Context);
            qr3_started = false;
            qr8_started = false;
            return RESULT_FAILED;
        }
        qr8_started = true;
    }

    // 消磁等待
    Context->demagnetize_state = DEMAGNETIZE_WAITING;
    Context->demagnetize_counter = DelayMs;
    Context->demagnetize_start_time = hal_timer_get_timestamp();
    qr3_started = false;
    qr8_started = false;
    return RESULT_SUCCESS;
}

static ExecuteResult_t
Cabinet_ExecuteLogicDegaussEnd(CabinetContext_t* Context)
{
    static bool qr3_started = false;
    static bool qr8_started = false;
    ExecuteResult_t demag_result;
    bool need_qr3 = (Context->switch_list.A3QS1_switch == SWITCH_ON) &&
                    (Context->switch_list.A3K17_switch == SWITCH_OFF);
    bool need_qr8 = (Context->switch_list.A3QS4_switch == SWITCH_ON) &&
                    (Context->switch_list.A3K19_switch == SWITCH_OFF);

    // 至少有一路需要断开消磁
    if (!need_qr3 && !need_qr8)
    {
        Context->demagnetize_state = DEMAGNETIZE_FAILED;
        Cabinet_SetAlarm(Context, ALARM_QSx_STATE_ERR, "A3QSx switch state error");
        Cabinet_ErrBranch(Context);
        qr3_started = false;
        qr8_started = false;
        return RESULT_FAILED;
    }

    // 1号消磁QR3断开
    if (need_qr3 && !qr3_started)
    {
        Context->switch_control(DO_ID_A3QR3, SWITCH_OFF);
        demag_result = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF3, SWITCH_OFF, 3500, 20, 500);
        if (demag_result == RESULT_WAIT)
        {
            return demag_result;
        }
        else if (demag_result != RESULT_SUCCESS)
        {
            Context->demagnetize_state = DEMAGNETIZE_FAILED;
            Cabinet_SetAlarm(Context, ALARM_QR3_STATE_ERR, "QR3 switch deassert feedback failed");
            Cabinet_ErrBranch(Context);
            qr3_started = false;
            qr8_started = false;
            return RESULT_FAILED;
        }
        qr3_started = true;
    }

    // 2号消磁QR8断开
    if (need_qr8 && !qr8_started)
    {
        Context->switch_control(DO_ID_A3QR8, SWITCH_OFF);
        demag_result = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF8, SWITCH_OFF, 3500, 20, 500);
        if (demag_result == RESULT_WAIT)
        {
            return demag_result;
        }
        else if (demag_result != RESULT_SUCCESS)
        {
            Context->demagnetize_state = DEMAGNETIZE_FAILED;
            Cabinet_SetAlarm(Context, ALARM_QR8_STATE_ERR, "QR8 switch deassert feedback failed");
            Cabinet_ErrBranch(Context);
            qr3_started = false;
            qr8_started = false;
            return RESULT_FAILED;
        }
        qr8_started = true;
    }

    qr3_started = false;
    qr8_started = false;
    return RESULT_SUCCESS;
}

// 执行待机流程
static ExecuteResult_t
Cabinet_ExecuteStandbyProcedure(CabinetContext_t* Context)
{
    ExecuteResult_t res;
    uint16_t current;

    // 单机时
    if (Context->state == CABINET_STATE_SINGLE)
    {
        // 断开 A3QR1、A3QF1
        if (Context->switch_control)
        {
            Context->switch_control(DO_ID_A3QR1, SWITCH_OFF);
            Context->switch_control(DO_ID_A3QF1, SWITCH_OFF);
            FltFlg_Start_Silicon = 1;
            // 等待开关反馈
            res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF1, SWITCH_OFF, 3500, 20, 500);
            if (res == RESULT_SUCCESS)
            {
                ;
            }
            else if (res == RESULT_WAIT)
            {
                return res;
            }
            else
            {
                Cabinet_SetAlarm(Context, ALARM_QF1_STATE_ERR, "Failed to close A3QF1");
                return RESULT_FAILED;
            }
        }
    }
    // 并机时
    else if (Context->state == CABINET_STATE_PARALLEL)
    {
        // 断开 A3QR2、A3QF2
        if (Context->switch_control)
        {
            Context->switch_control(DO_ID_A3QR2, SWITCH_OFF);
            Context->switch_control(DO_ID_A3QF2, SWITCH_OFF);
            FltFlg_Start_Silicon = 1;
            // 等待开关反馈
            res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF2, SWITCH_OFF, 3500, 20, 500);
            if (res == RESULT_SUCCESS)
            {
                ;
            }
            else if (res == RESULT_WAIT)
            {
                return res;
            }
            else
            {
                Cabinet_SetAlarm(Context, ALARM_QF2_STATE_ERR, "Failed to close A3QF2");
                return RESULT_FAILED;
            }
        }
    }
    return RESULT_SUCCESS;
}

// 执行单机流程
static ExecuteResult_t
Cabinet_ExecuteSingleProcedure(CabinetContext_t* Context)
{
    ExecuteResult_t res;
    uint16_t voltage = 0;

    // 待机时
    if (Context->state == CABINET_STATE_STANDBY)
    {
        // 闭合 A3QF1
        if (Context->switch_control)
        {
            Context->switch_control(DO_ID_A3QF1, SWITCH_ON);
            // 等待开关反馈
            res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF1, SWITCH_ON, 3500, 20, 500);
            if (res == RESULT_SUCCESS)
            {
                ;
            }
            else if (res == RESULT_WAIT)
            {
                return res;
            }
            else
            {
                Cabinet_SetAlarm(Context, ALARM_QF1_STATE_ERR, "Failed to connect A3QF1");
                return RESULT_FAILED;
            }
        }

        // U<36V
        /*voltage = Context->voltage_read(VOLTAGE_U7_PHASE_A);*/
        /*if (voltage >= 36.0)*/
        /*{*/
            /*return RESULT_FAILED;*/
        /*}*/

        // 闭合 A3QR1
        if (Context->switch_control)
        {
            uint16_t voltage;
            Context->switch_control(DO_ID_A3QR1, SWITCH_ON);
            // U>50V
            /*voltage = Context->voltage_read(VOLTAGE_U7_PHASE_A);*/
            /*if (voltage < 50.0)*/
            /*{*/
                /*return RESULT_FAILED;*/
            /*}*/
        }
    }
    // 备用时
    else if (Context->state == CABINET_STATE_BACKUP)
    {
        // 断开 A3QR2
        if (Context->switch_control)
        {
            Context->switch_control(DO_ID_A3QR2, SWITCH_OFF);
        }

        // 断开 A3QF2
        if (Context->switch_control)
        {
            Context->switch_control(DO_ID_A3QF2, SWITCH_OFF);
            // 等待开关反馈
            res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF2, SWITCH_OFF, 3500, 20, 500);
            if (res == RESULT_SUCCESS)
            {
                ;
            }
            else if (res == RESULT_WAIT)
            {
                return res;
            }
            else
            {
                Cabinet_SetAlarm(Context, ALARM_QF2_STATE_ERR, "Failed to close A3QF2");
                return RESULT_FAILED;
            }
        }
    }

    return RESULT_SUCCESS;
}

// 执行并机流程
static ExecuteResult_t
Cabinet_ExecuteParallelProcedure(CabinetContext_t* Context)
{
    ExecuteResult_t res;
    uint16_t voltage;

    // 待机时
    if (Context->state == CABINET_STATE_STANDBY)
    {
        // 闭合 A3QF2
        if (Context->switch_control)
        {
            Context->switch_control(DO_ID_A3QF2, SWITCH_ON);
            // 等待开关反馈
            res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF2, SWITCH_ON, 3500, 20, 500);
            if (res == RESULT_SUCCESS)
            {
                ;
            }
            else if (res == RESULT_WAIT)
            {
                return res;
            }
            else
            {
                Cabinet_SetAlarm(Context, ALARM_QF2_STATE_ERR, "Failed to close A3QF2");
                return RESULT_FAILED;
            }
        }

        // U<36V
        /*voltage = Context->voltage_read(VOLTAGE_U7_PHASE_A);*/
        /*if (voltage >= 36.0)*/
        /*{*/
            /*return RESULT_FAILED;*/
        /*}*/

        // 闭合 A3QR2
        if (Context->switch_control)
        {
            uint16_t voltage;
            Context->switch_control(DO_ID_A3QR2, SWITCH_ON);
            // U>50V
            /*voltage = Context->voltage_read(VOLTAGE_U7_PHASE_A);*/
            /*if (voltage < 50.0)*/
            /*{*/
                /*return RESULT_FAILED;*/
            /*}*/
        }
    }

    // 备机时
    if (Context->state == CABINET_STATE_BACKUP)
    {
        // 断开 A3QR1
        if (Context->switch_control)
        {
            Context->switch_control(DO_ID_A3QR1, SWITCH_OFF);
        }

        // 断开 A3QF1
        if (Context->switch_control)
        {
            Context->switch_control(DO_ID_A3QF1, SWITCH_OFF);
            // 等待开关反馈
            res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF1, SWITCH_OFF, 3500, 20, 500);
            if (res == RESULT_SUCCESS)
            {
                ;
            }
            else if (res == RESULT_WAIT)
            {
                return res;
            }
            else
            {
                Cabinet_SetAlarm(Context, ALARM_QF1_STATE_ERR, "Failed to close A3QF1");
                return RESULT_FAILED;
            }
        }
    }
    return RESULT_SUCCESS;
}

// 执行备机流程
static ExecuteResult_t
Cabinet_ExecuteBackupProcedure(CabinetContext_t* Context)
{
    ExecuteResult_t res;
    uint16_t voltage;

    // 单机时
    if (Context->state == CABINET_STATE_SINGLE)
    {
        // 闭合 A3QF2
        if (Context->switch_control)
        {
            Context->switch_control(DO_ID_A3QF2, SWITCH_ON);
            // 等待开关反馈
            res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF2, SWITCH_ON, 3500, 20, 500);
            if (res == RESULT_SUCCESS)
            {
                ;
            }
            else if (res == RESULT_WAIT)
            {
                return res;
            }
            else
            {
                Cabinet_SetAlarm(Context, ALARM_QF2_STATE_ERR, "Failed to close A3QF2");
                return RESULT_FAILED;
            }
        }

        // U<36V
        /*voltage = Context->voltage_read(VOLTAGE_U7_PHASE_A);*/
        /*if (voltage >= 36.0)*/
        /*{*/
            /*return RESULT_FAILED;*/
        /*}*/

        // 闭合 A3QR2
        if (Context->switch_control)
        {
            uint16_t voltage;
            Context->switch_control(DO_ID_A3QR2, SWITCH_ON);
            // U>50V
            /*voltage = Context->voltage_read(VOLTAGE_U7_PHASE_A);*/
            /*if (voltage < 50.0)*/
            /*{*/
                /*return RESULT_FAILED;*/
            /*}*/
        }
    }

    // 并机时
    if (Context->state == CABINET_STATE_PARALLEL)
    {
        // 闭合 A3QF1
        if (Context->switch_control)
        {
            Context->switch_control(DO_ID_A3QF1, SWITCH_ON);
            // 等待开关反馈
            res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF1, SWITCH_ON, 3500, 20, 500);
            if (res == RESULT_SUCCESS)
            {
                ;
            }
            else if (res == RESULT_WAIT)
            {
                return res;
            }
            else
            {
                Cabinet_SetAlarm(Context, ALARM_QF1_STATE_ERR, "Failed to close A3QF1");
                return RESULT_FAILED;
            }
        }

        // U<36V
        /*voltage = Context->voltage_read(VOLTAGE_U7_PHASE_A);*/
        /*if (voltage >= 36.0)*/
        /*{*/
            /*return RESULT_FAILED;*/
        /*}*/

        // 闭合 A3QR1
        if (Context->switch_control)
        {
            uint16_t voltage;
            Context->switch_control(DO_ID_A3QR1, SWITCH_ON);
            // U>50V
            /*voltage = Context->voltage_read(VOLTAGE_U7_PHASE_A);*/
            /*if (voltage < 50.0)*/
            /*{*/
                /*return RESULT_FAILED;*/
            /*}*/
        }
    }
    return RESULT_SUCCESS;
}

static bool
Cabinet_HasCycle(CabinetContext_t* Context)
{
    uint16_t res = 0;
    res = Context->switch_feed(DI_ID_A3QF1);
    res |= Context->switch_feed(DI_ID_A3QR1);
    res |= Context->switch_feed(DI_ID_A3QF2);
    res |= Context->switch_feed(DI_ID_A3QR2);
    // 无回路
    if (res == 0)
    {
        return false;
    }
    return true;
}

// 设置报警
static void
Cabinet_SetAlarm(CabinetContext_t* Context, AlarmType_t Type, const char* Message)
{
    if (Context && Context->alarm_callback)
    {
        Context->alarm_callback(Type, Message);
    }
    if (Context->switch_feedback_wait_state == SWITCH_FEEDBACK_TIMEOUT)
    {
        // 恢复
        Context->switch_feedback_wait_state = SWITCH_FEEDBACK_IDLE;
        Context->switch_feedback_start_time = 0;
        Context->switch_feedback_id = 0;
        Context->switch_feedback_target_state = SWITCH_OFF;
        Context->switch_feedback_stable_count = 0;
    }
}
static bool
Cabinet_IsSatisfyPowerParallel(CabinetContext_t* Context)
{
    CommSyncToSection_t status;
    status = CAN_Adapter_GetCommSyncToSectionStatus();

    return status.sync_status.bit.is_parallel_factor_satisfy;
}

// 等待开关反馈稳定
static ExecuteResult_t
Cabinet_WaitForSwitchFeedback(CabinetContext_t* Context, uint16_t SwitchId, SwitchState_t TargetState, uint32_t TimeoutMs, uint32_t StableTime, uint32_t DelayMs)
{
    uint32_t current_time;
    uint16_t current_feedback = 0;
    uint32_t check_elapsed = 0;

    // 获取当前时间
    current_time = hal_timer_get_timestamp();
    // 是否等待不同的开关
    if ((Context->switch_feedback_wait_state != SWITCH_FEEDBACK_IDLE) &&
        (Context->switch_feedback_id != SwitchId))
    {
        return RESULT_SUCCESS;
    }

    // 空闲
    if (Context->switch_feedback_wait_state == SWITCH_FEEDBACK_IDLE)
    {
        Context->switch_feedback_id = SwitchId;
        Context->switch_feedback_target_state = TargetState;
        Context->switch_feedback_start_time = current_time;
        Context->switch_feedback_stable_count = 0;
        Context->switch_feedback_wait_state = SWITCH_FEEDBACK_WAITING;
        return RESULT_WAIT;
    }
    // 等待传播延迟
    if (Context->switch_feedback_wait_state == SWITCH_FEEDBACK_WAITING)
    {
        // 传播延迟
        if ((current_time - Context->switch_feedback_start_time) < DelayMs)
        {
            return RESULT_WAIT;
        }
        Context->switch_feedback_wait_state = SWITCH_FEEDBACK_CHECKING;
        return RESULT_WAIT;
    }
    // 检查反馈
    if (Context->switch_feedback_wait_state == SWITCH_FEEDBACK_CHECKING)
    {
        // 计算已检查时间（从延迟结束后开始算）
        check_elapsed = current_time - (Context->switch_feedback_start_time + DelayMs);

        // 是否超时
        if (check_elapsed >= TimeoutMs)
        {
            // 超时失败
            Context->switch_feedback_wait_state = SWITCH_FEEDBACK_TIMEOUT;
            Context->switch_feedback_start_time = 0;
            Context->switch_feedback_stable_count = 0;
            Context->switch_feedback_id = 0;
            Context->switch_feedback_target_state = SWITCH_OFF;
            return RESULT_FAILED;
        }

        // 检查反馈
        current_feedback = Context->switch_feed(SwitchId);
        if ((SwitchState_t)current_feedback == TargetState)
        {
            // 反馈正确，计数增加
            if (Context->switch_feedback_stable_count < StableTime)
            {
                Context->switch_feedback_stable_count++;
            }

            // 是否已达到稳定计数
            if (Context->switch_feedback_stable_count >= StableTime)
            {
                // 稳定成功
                Context->switch_feedback_wait_state = SWITCH_FEEDBACK_IDLE;
                Context->switch_feedback_start_time = 0;
                Context->switch_feedback_stable_count = 0;
                Context->switch_feedback_id = 0;
                Context->switch_feedback_target_state = SWITCH_OFF;
                return RESULT_SUCCESS;
            }
            return RESULT_WAIT;
        }
        else
        {
        	IO_Scan();
            // 反馈不正确，计数减少
            if (Context->switch_feedback_stable_count > 0)
            {
                Context->switch_feedback_stable_count--;
            }
            return RESULT_WAIT;
        }
    }
    if (Context->switch_feedback_wait_state == SWITCH_FEEDBACK_TIMEOUT)
    {
        // 重置等待状态
        Context->switch_feedback_wait_state = SWITCH_FEEDBACK_IDLE;
        Context->switch_feedback_start_time = 0;
        Context->switch_feedback_id = 0;
        Context->switch_feedback_target_state = SWITCH_OFF;
        Context->switch_feedback_stable_count = 0;
        return RESULT_FAILED;
    }

    // 默认失败
    Context->switch_feedback_wait_state = SWITCH_FEEDBACK_IDLE;
    Context->switch_feedback_stable_count = 0;
    return RESULT_FAILED;
}

// A3QF3开关反馈
static ExecuteResult_t
Cabinet_WaitForQF3Feedback(CabinetContext_t* Context, SwitchState_t TargetState,
                            uint32_t TimeoutMs, uint32_t StableTime, uint32_t DelayMs)
{
    static SwitchFeedbackWaitState_t wait_state = SWITCH_FEEDBACK_IDLE;
    static uint32_t start_time = 0;
    static uint32_t stable_count = 0;
    uint32_t current_time = hal_timer_get_timestamp();
    uint16_t current_feedback;

    switch (wait_state)
    {
        case SWITCH_FEEDBACK_IDLE:
            {
                // 初始化
                start_time = current_time;
                stable_count = 0;
                wait_state = SWITCH_FEEDBACK_WAITING;
                return RESULT_WAIT;
            }
        case SWITCH_FEEDBACK_WAITING:
            {
                // 等待传播延迟
                if ((current_time - start_time) < DelayMs)
                {
                    return RESULT_WAIT;
                }
                wait_state = SWITCH_FEEDBACK_CHECKING;
                return RESULT_WAIT;
            }
        case SWITCH_FEEDBACK_CHECKING:
            {
                uint32_t check_elapsed = current_time - (start_time + DelayMs);
                // 超时检查
                if (check_elapsed >= TimeoutMs)
                {
                    wait_state = SWITCH_FEEDBACK_IDLE;
                    start_time = 0;
                    stable_count = 0;
                    return RESULT_FAILED;
                }
                // 读取A3QF3反馈
                current_feedback = Context->switch_feed(DI_ID_A3QF3);
                if ((SwitchState_t)current_feedback == TargetState)
                {
                    // 反馈正确，增加稳定计数
                    if (stable_count < StableTime)
                    {
                        stable_count++;
                    }
                    if (stable_count >= StableTime)
                    {
                        // 稳定成功
                        wait_state = SWITCH_FEEDBACK_IDLE;
                        start_time = 0;
                        stable_count = 0;
                        return RESULT_SUCCESS;
                    }
                    return RESULT_WAIT;
                }
                else
                {
                    // 反馈不正确，减少计数
                    IO_Scan();
                    if (stable_count > 0)
                    {
                        stable_count--;
                    }
                    return RESULT_WAIT;
                }
            }
        case SWITCH_FEEDBACK_TIMEOUT:
            {
                // 超时状态，重置
                wait_state = SWITCH_FEEDBACK_IDLE;
                start_time = 0;
                stable_count = 0;
                return RESULT_FAILED;
            }
        default:
            {
                // 异常状态，复位
                wait_state = SWITCH_FEEDBACK_IDLE;
                start_time = 0;
                stable_count = 0;
                return RESULT_FAILED;
            }
    }
}
// A3QF8开关反馈
static ExecuteResult_t
Cabinet_WaitForQF8Feedback(CabinetContext_t* Context, SwitchState_t TargetState,
                            uint32_t TimeoutMs, uint32_t StableTime, uint32_t DelayMs)
{
    static SwitchFeedbackWaitState_t wait_state = SWITCH_FEEDBACK_IDLE;
    static uint32_t start_time = 0;
    static uint32_t stable_count = 0;
    uint32_t current_time = hal_timer_get_timestamp();
    uint16_t current_feedback;

    switch (wait_state)
    {
        case SWITCH_FEEDBACK_IDLE:
            {
                // 初始化
                start_time = current_time;
                stable_count = 0;
                wait_state = SWITCH_FEEDBACK_WAITING;
                return RESULT_WAIT;
            }
        case SWITCH_FEEDBACK_WAITING:
            {
                // 等待传播延迟
                if ((current_time - start_time) < DelayMs)
                {
                    return RESULT_WAIT;
                }
                wait_state = SWITCH_FEEDBACK_CHECKING;
                return RESULT_WAIT;
            }
        case SWITCH_FEEDBACK_CHECKING:
            {
                uint32_t check_elapsed = current_time - (start_time + DelayMs);
                // 超时检查
                if (check_elapsed >= TimeoutMs)
                {
                    wait_state = SWITCH_FEEDBACK_IDLE;
                    start_time = 0;
                    stable_count = 0;
                    return RESULT_FAILED;
                }
                // 读取A3QF8反馈
                current_feedback = Context->switch_feed(DI_ID_A3QF8);
                if ((SwitchState_t)current_feedback == TargetState)
                {
                    // 反馈正确，增加稳定计数
                    if (stable_count < StableTime)
                    {
                        stable_count++;
                    }
                    if (stable_count >= StableTime)
                    {
                        // 稳定成功
                        wait_state = SWITCH_FEEDBACK_IDLE;
                        start_time = 0;
                        stable_count = 0;
                        return RESULT_SUCCESS;
                    }
                    return RESULT_WAIT;
                }
                else
                {
                    // 反馈不正确，减少计数
                    IO_Scan();
                    if (stable_count > 0)
                    {
                        stable_count--;
                    }
                    return RESULT_WAIT;
                }
            }
        case SWITCH_FEEDBACK_TIMEOUT:
            {
                // 超时状态，重置
                wait_state = SWITCH_FEEDBACK_IDLE;
                start_time = 0;
                stable_count = 0;
                return RESULT_FAILED;
            }
        default:
            {
                // 异常状态，复位
                wait_state = SWITCH_FEEDBACK_IDLE;
                start_time = 0;
                stable_count = 0;
                return RESULT_FAILED;
            }
    }
}

// 主函数检查按钮反馈超时处理
static uint16_t
Cabinet_CheckFeedbackTimeout(CabinetContext_t* Context, uint32_t TimeoutMs)
{
    uint32_t now, elapsed;

    if (Context->switch_feedback_wait_state != SWITCH_FEEDBACK_WAITING &&
        Context->switch_feedback_wait_state != SWITCH_FEEDBACK_CHECKING)
    {
        return 0;
    }

    now = hal_timer_get_timestamp();
    elapsed = now - Context->switch_feedback_start_time;
    if (elapsed >= TimeoutMs)
    {
        Context->switch_feedback_wait_state   = SWITCH_FEEDBACK_IDLE;
        Context->switch_feedback_start_time   = 0;
        Context->switch_feedback_stable_count = 0;
        Context->switch_feedback_id           = 0;
        Context->switch_feedback_target_state = SWITCH_OFF;
        return 1;
    }
    return 0;
}

// 发送并网请求（需实现CAN发送）
static void
Cabinet_SendParallelRequest(CabinetContext_t* Context)
{
    // TODO: 通过CAN发送并网请求给同步柜
    CAN_Adapter_SendParallelRequest();
    (void)Context;
}

static void
Cabinet_SyncSignalLostRecoveryProcess(CabinetContext_t* Context)
{
    static long syncSignalLostCount = 0;

    if ((NPR_FaultCode == 33) && (Context->switch_list.manual_switch == SWITCH_ON))
    {
        if (allow_sync_signal_lost_recovery)
        {
            // 运行状态超过200s后，清空错误计数标志
            if (syncSignalLostCount > (Auto_Restarttime_Self*1000) )
            {
                syncSignalLostCount = 0;
                allow_sync_signal_lost_recovery = false;
            }
            else
            {
                syncSignalLostCount ++;
                Context->power_status = CAN_Adapter_GetPowerStatus();
                if (Context->power_status.run_state == POWER_SINGLE_RUNNING)
                {
                    syncSignalLostCount = 0;
                    NPR_FaultCode = 0;
                    MainSta2Word.DataBit.SingQF1 = 0;
                    MainSta2Word.DataBit.SingQR1 = 0;
                    MainSta2Word.DataBit.ParaQF2 = 0;
                    MainSta2Word.DataBit.ParaQR2 = 0;
                    FaultWord_Clear(1); //清空NPR_FaultCode=33
                    // 清除急停和故障标志，使能状态转换流程
                    Context->fault_recovery_ctx.state_before_fault = CABINET_STATE_INVALID;
                    Context->fault_recovery_ctx.u16npr_old_code = 0;
                    Context->fault_recovery_ctx.last_fault_code = 0;
                    Context->fault_recovery_ctx.last_fault_timestamp = 0;
                    Context->fault_recovery_ctx.fault_status = true;

                    Context->fault_recovery_state = AUTO_RECOVERY_PWR_RESTART_JUDGMENT_PROCESS;
                    allow_convert_single = false;
                    Context->fault_timer_start = hal_timer_get_timestamp();
                    Context->fault_timer_duration = Auto_Restarttime_Self * 1000;
                }
            }
        }
        else
        {
            syncSignalLostCount = 0;
        }
    }
    else
    {
        syncSignalLostCount = 0;
    }
}

static ExecuteResult_t
Cabinet_ConnectSingleCircuit(CabinetContext_t* Context)
{
	ExecuteResult_t res;
    // 闭合 A3QF1
    if (Context->switch_control)
    {
        Context->switch_control(DO_ID_A3QF1, SWITCH_ON);
        // 等待开关反馈
        res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF1, SWITCH_ON, 3500, 20, 500);
        if (res == RESULT_SUCCESS)
        {
            ;
        }
        else if (res == RESULT_WAIT)
        {
            return res;
        }
        else
        {
            Cabinet_SetAlarm(Context, ALARM_QF1_STATE_ERR, "Failed to connect A3QF1");
            return RESULT_FAILED;
        }
    }

    // U<36V
    /*voltage = Context->voltage_read(VOLTAGE_U7_PHASE_A);*/
    /*if (voltage >= 36.0)*/
    /*{*/
    /*return RESULT_FAILED;*/
    /*}*/

    // 闭合 A3QR1
    if (Context->switch_control)
    {
        uint16_t voltage;
        Context->switch_control(DO_ID_A3QR1, SWITCH_ON);
        // U>50V
        /*voltage = Context->voltage_read(VOLTAGE_U7_PHASE_A);*/
        /*if (voltage < 50.0)*/
        /*{*/
        /*return RESULT_FAILED;*/
        /*}*/
    }
    return res;
}

static ExecuteResult_t
Cabinet_ConnectParallelCircuit(CabinetContext_t* Context)
{
    ExecuteResult_t res;
    uint16_t voltage;
    // 闭合 A3QF2
    if (Context->switch_control)
    {
        Context->switch_control(DO_ID_A3QF2, SWITCH_ON);
        // 等待开关反馈
        res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF2, SWITCH_ON, 3500, 20, 500);
        if (res == RESULT_SUCCESS)
        {
            ;
        }
        else if (res == RESULT_WAIT)
        {
            return res;
        }
        else
        {
            Cabinet_SetAlarm(Context, ALARM_QF2_STATE_ERR, "Failed to close A3QF2");
            return RESULT_FAILED;
        }
    }

    // U<36V
    /*voltage = Context->voltage_read(VOLTAGE_U7_PHASE_A);*/
    /*if (voltage >= 36.0)*/
    /*{*/
    /*return RESULT_FAILED;*/
    /*}*/

    // 闭合 A3QR2
    if (Context->switch_control)
    {
        uint16_t voltage;
        Context->switch_control(DO_ID_A3QR2, SWITCH_ON);
        // U>50V
        /*voltage = Context->voltage_read(VOLTAGE_U7_PHASE_A);*/
        /*if (voltage < 50.0)*/
        /*{*/
        /*return RESULT_FAILED;*/
        /*}*/
    }
    return res;
}

static ExecuteResult_t
Cabinet_DisconnectSingleCircuit(CabinetContext_t* Context)
{
    ExecuteResult_t res;
    uint16_t voltage;
    // 断开 A3QR1
    if (Context->switch_control)
    {
        Context->switch_control(DO_ID_A3QR1, SWITCH_OFF);
        Context->switch_control(DO_ID_A3QF1, SWITCH_OFF);
        FltFlg_Start_Silicon = 1;
        // 等待开关反馈
        res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF1, SWITCH_OFF, 3500, 20, 500);
        if (res == RESULT_SUCCESS)
        {
            ;
        }
        else if (res == RESULT_WAIT)
        {
            return res;
        }
        else
        {
            Cabinet_SetAlarm(Context, ALARM_QF1_STATE_ERR, "Failed to close A3QF1");
            return RESULT_FAILED;
        }
    }
    return res;
}

static ExecuteResult_t
Cabinet_DisconnectParallelCircuit(CabinetContext_t* Context)
{
	ExecuteResult_t res;
    // 断开 A3QR2
    if (Context->switch_control)
    {
        Context->switch_control(DO_ID_A3QR2, SWITCH_OFF);
        Context->switch_control(DO_ID_A3QF2, SWITCH_OFF);
        FltFlg_Start_Silicon = 1;
        // 等待开关反馈
        res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF2, SWITCH_OFF, 3500, 20, 500);
        if (res == RESULT_SUCCESS)
        {
            ;
        }
        else if (res == RESULT_WAIT)
        {
            return res;
        }
        else
        {
            Cabinet_SetAlarm(Context, ALARM_QF2_STATE_ERR, "Failed to close A3QF2");
            return RESULT_FAILED;
        }
    }
    return res;
}

// 核心故障恢复状态机
static void
Cabinet_ProcessFaultReset(CabinetContext_t* Context)
{
    ExecuteResult_t res;
    // 急停则退出
    if ((Context->emergency_stop_status) || (NPR_FaultCode != 0))
    {
        if (Context->fault_recovery_state != AUTO_RECOVERY_IDLE)
        {
            gAutoRequestParallelCount = 0;
            Context->fault_recovery_state = AUTO_RECOVERY_IDLE;
            Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_START;
            Context->fault_timer_start = 0;
            Context->fault_timer_duration = 0;
            Context->parallel_request_sent = false;
            Context->parallel_request_start = 0;
            Context->recovery_degauss_start_time = 0;
            Context->recovery_degauss_delay_ms = 0;
            Cabinet_SetAlarm(Context, ALARM_NONE, "Auto recovery aborted by emergency");
        }
        return;
    }

    FltSelfRecvWord.DataInt = Context->fault_recovery_state;
    // 故障恢复状态机
    switch (Context->fault_recovery_state)
    {
        case AUTO_RECOVERY_IDLE:
            {
                // 读取电源柜状态
                Context->power_status = CAN_Adapter_GetPowerStatus();
                if (Context->power_status.run_state == POWER_FAULT)
                {
                    Context->fault_recovery_state = AUTO_RECOVERY_FAULTCODE_PROCESS;
                    Cabinet_SetAlarm(Context, ALARM_PWR_FLT, "power fault");
                }
                else
                {
                    // TODO: 同步柜全部解列信号
                    CommSyncToSection_t status = CAN_Adapter_GetCommSyncToSectionStatus();
                    AdapterStatus_t adapter_status = CAN_Adapter_GetAdapterStatus();
                    if ((status.sync_status.bit.off_grid_all == 1) &&
                        (Context->state == CABINET_STATE_PARALLEL) &&
                        (adapter_status.sync_online_status))
                    {
                        // 计时
                        Context->fault_timer_start = hal_timer_get_timestamp();
                        Context->fault_timer_duration = Auto_Restarttime_Self * 1000;
                        Context->fault_recovery_state = AUTO_RECOVERY_DISCONNECT_PARALLEL_CIRCUIT;
                        Cabinet_SetAlarm(Context, ALARM_SYNC_DISCONNECT, "sync disconnect");
                    }
                    else
                    {
                        return;
                    }
                }
            }
            break;
        case AUTO_RECOVERY_FAULTCODE_PROCESS:
            {
                Context->fault_timer_start = hal_timer_get_timestamp();
                // 目前计时屏幕设置
                Context->fault_timer_duration = Auto_Restarttime_Self * 1000;

                if (Context->state == CABINET_STATE_SINGLE)
                {
                    Context->fault_recovery_state = AUTO_RECOVERY_DISCONNECT_SINGLE_CIRCUIT;
                }
                else if (Context->state == CABINET_STATE_PARALLEL)
                {
                    // TODO: 同步柜全部解列信号
                    CommSyncToSection_t status = CAN_Adapter_GetCommSyncToSectionStatus();
                    AdapterStatus_t adapter_status = CAN_Adapter_GetAdapterStatus();
                    if ((status.sync_status.bit.off_grid_all == 1) &&
                        (adapter_status.sync_online_status))
                    {
                        Context->fault_recovery_state = AUTO_RECOVERY_DISCONNECT_PARALLEL_CIRCUIT;
                        Cabinet_SetAlarm(Context, ALARM_SYNC_DISCONNECT, "sync disconnect");
                    }
                    else
                    {
                        Cabinet_SetAlarm(Context, ALARM_NONE, "cabinet state Abnormal");
                        Context->fault_recovery_state = AUTO_RECOVERY_IDLE;
                    }
                }
                else
                {
                    Cabinet_SetAlarm(Context, ALARM_NONE, "cabinet state Abnormal");
                    Context->fault_recovery_state = AUTO_RECOVERY_IDLE;
                }
            }
            break;
        case AUTO_RECOVERY_DISCONNECT_SINGLE_CIRCUIT:
            {
                res = Cabinet_DisconnectSingleCircuit(Context);
                if (res == RESULT_SUCCESS)
                {
                    // 设置旋钮状态
                    Context->switch_list.single_switch = SWITCH_OFF;
                    Context->switch_list.bus1_switch = SWITCH_OFF;
                    // 设置区段柜状态
                    Context->state = CABINET_STATE_STANDBY;
                    // 故障恢复流程
                    Context->fault_recovery_state = AUTO_RECOVERY_DISCONNECT_CIRCUIT_DEGAUSS;
                }
                else if (res == RESULT_FAILED)
                {
                    Context->fault_recovery_state = AUTO_RECOVERY_FAILED;
                    Cabinet_SetAlarm(Context, ALARM_AUTO_SELFSTART_FAL, "cabinet self start failed");
                }
            }
            break;
        case AUTO_RECOVERY_DISCONNECT_PARALLEL_CIRCUIT:
            {
                res = Cabinet_DisconnectParallelCircuit(Context);
                if (res == RESULT_SUCCESS)
                {
                    // 退过激
                    CAN_Adapter_SetAvoidOverdrive(1);
                    // 设置旋钮状态
                    Context->switch_list.single_switch = SWITCH_OFF;
                    Context->switch_list.bus1_switch = SWITCH_OFF;
                    // 设置区段柜状态
                    Context->state = CABINET_STATE_STANDBY;
                    // 故障恢复流程
                	Context->fault_recovery_state = AUTO_RECOVERY_DISCONNECT_CIRCUIT_DEGAUSS;
                }
                else if (res == RESULT_FAILED)
                {
                    Context->fault_recovery_state = AUTO_RECOVERY_FAILED;
                    Cabinet_SetAlarm(Context, ALARM_AUTO_SELFSTART_FAL, "cabinet self start failed");
                }
            }
            break;
        case AUTO_RECOVERY_DISCONNECT_CIRCUIT_DEGAUSS:
            {
                // 子状态消磁
                switch (Context->recovery_degauss_sub_state)
                {
                    case AUTO_RECOVERY_SUB_DEGAUSS_START:
                        {
                            static uint16_t hascycle_count = 0;
                            if (Cabinet_HasCycle(Context))
                            {
                                hascycle_count ++;
                                if (hascycle_count > 5)
                                {
                                    // 发出警告
                                    Cabinet_SetAlarm(Context, ALARM_HASCYCLE, "cabinet has cycle");
                                    Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_FAILED;
                                    return;
                                }
                            }
                            else
                            {
                                hascycle_count = 0;
                            }

                            // 自复位消磁
                            ExecuteResult_t degauss_res = Cabinet_ExecuteDegaussActionStart(Context, (uint32_t)HMI_Dgss_Time * 1000L);
                            if (degauss_res == RESULT_SUCCESS)
                            {
                                Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_WAIT;
                            }
                            else if (degauss_res == RESULT_FAILED)
                            {
                                Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_FAILED;
                            }
                        }
                        break;
                    case AUTO_RECOVERY_SUB_DEGAUSS_WAIT:
                        {
                            // 等待消磁
                            uint32_t now = hal_timer_get_timestamp();
                            if (now - Context->recovery_degauss_start_time >= Context->recovery_degauss_delay_ms)
                            {
                                Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_DONE;
                            }
                        }
                        break;
                    case AUTO_RECOVERY_SUB_DEGAUSS_DONE:
                        {
                            res = Cabinet_ExecuteDegaussActionEnd(Context);
                            if (res == RESULT_SUCCESS)
                            {
                                // 取消退过激
                                CAN_Adapter_SetAvoidOverdrive(0);
                                Context->fault_recovery_state = AUTO_RECOVERY_PWR_RESTART_JUDGMENT_PROCESS;
                                Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                            }
                            else if (res == RESULT_WAIT)
                            {
                                return;
                            }
                            else
                            {
                                Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                                return;
                            }

                            Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                        }
                        break;
                    case AUTO_RECOVERY_SUB_DEGAUSS_FAILED:
                        {
                            // 失败
                            Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                            Context->fault_recovery_state = AUTO_RECOVERY_FAILED;
                            Cabinet_SetAlarm(Context, ALARM_QR3_STATE_ERR, "degauss failed");
                        }
                        break;
                    default:
                        {
                            Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_START;
                        }
                        break;
                }
            }
            break;
        case AUTO_RECOVERY_PWR_RESTART_JUDGMENT_PROCESS:
            {
                uint32_t now = hal_timer_get_timestamp();

                if (now-Context->fault_timer_start < Context->fault_timer_duration)
                {
                    Context->power_status = CAN_Adapter_GetPowerStatus();
                    if (Context->power_status.run_state == POWER_SINGLE_RUNNING)
                    {
                        Context->fault_recovery_state = AUTO_RECOVERY_CONNECT_SINGLE_CIRCUIT_DEGAUSS;
                    }
                }
                else
                {
                	Context->fault_recovery_state = AUTO_RECOVERY_REQUEST_PARALLEL;
                }
            }
            break;
        case AUTO_RECOVERY_REQUEST_PARALLEL:
            {
                CommSyncToSection_t grid_state;
                CommSectionToSync_t tmp_state;
                if (Context->state == CABINET_STATE_PARALLEL)
                {
                    gAutoRequestParallelCount = 0;
                    tmp_state = CAN_Adapter_GetCommSectionToSync();
                    tmp_state.section_status.bit.grid_connection_request = 0;
                    CAN_Adapter_SetCommSectionToSync(tmp_state);
                    Context->fault_recovery_state = AUTO_RECOVERY_IDLE;
                }

                Cabinet_SendParallelRequest(Context);
                grid_state = CAN_Adapter_GetCommSyncToSectionStatus();

                if (gAutoRequestParallelCount < (Auto_Restarttime_Para_Request*1000))
                {
                    if (grid_state.sync_status.bit.section_grid_feedback != (Can_External_Addr-1))
                    {
                        gAutoRequestParallelCount ++;
                    }
                    else
                    {
                        gAutoRequestParallelCount = 0;
                        tmp_state = CAN_Adapter_GetCommSectionToSync();
                        tmp_state.section_status.bit.grid_connection_request = 0;
                        CAN_Adapter_SetCommSectionToSync(tmp_state);
                        Context->fault_recovery_state = AUTO_RECOVERY_CONNECT_PARALLEL_CIRCUIT_DEGAUSS;
                    }
                }
                else
                {
                    gAutoRequestParallelCount = 0;
                    tmp_state = CAN_Adapter_GetCommSectionToSync();
                    tmp_state.section_status.bit.grid_connection_request = 0;
                    CAN_Adapter_SetCommSectionToSync(tmp_state);
                	Context->fault_recovery_state = AUTO_RECOVERY_FAILED;

                    if (allow_convert_single)
                    {
                        // 清空单转并状态
                        CAN_Adapter_ClearPowerStatus();
                        allow_convert_single = false;
                        // 恢复单机阶段
                        Context->fault_recovery_state = AUTO_RECOVERY_PWR_RESTART_JUDGMENT_PROCESS;
                        Context->fault_timer_start = hal_timer_get_timestamp();
                        Context->fault_timer_duration = Auto_Restarttime_Self * 1000;
                    }
                }
            }
            break;
        case AUTO_RECOVERY_CONNECT_SINGLE_CIRCUIT_DEGAUSS:
        case AUTO_RECOVERY_CONNECT_PARALLEL_CIRCUIT_DEGAUSS:
            {
                // 子状态消磁
                switch (Context->recovery_degauss_sub_state)
                {
                    case AUTO_RECOVERY_SUB_DEGAUSS_START:
                        {
                            static uint16_t hascycle_count = 0;
                            if (Cabinet_HasCycle(Context))
                            {
                                hascycle_count ++;
                                if (hascycle_count > 5)
                                {
                                    // 发出警告
                                    Cabinet_SetAlarm(Context, ALARM_HASCYCLE, "cabinet has cycle");
                                    Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_FAILED;
                                    return;
                                }
                            }
                            else
                            {
                                hascycle_count = 0;
                            }

                            // 自复位消磁
                            ExecuteResult_t degauss_res = Cabinet_ExecuteDegaussActionStart(Context, SECTION_CONNECT_CIRCUIT_DEGAUSS_TIME);
                            if (degauss_res == RESULT_SUCCESS)
                            {
                                Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_WAIT;
                            }
                            else if (degauss_res == RESULT_FAILED)
                            {
                                Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_FAILED;
                            }
                        }
                        break;
                    case AUTO_RECOVERY_SUB_DEGAUSS_WAIT:
                        {
                            // 等待消磁
                            uint32_t now = hal_timer_get_timestamp();
                            if (now - Context->recovery_degauss_start_time >= Context->recovery_degauss_delay_ms)
                            {
                                Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_DONE;
                            }
                        }
                        break;
                    case AUTO_RECOVERY_SUB_DEGAUSS_DONE:
                        {
                            res = Cabinet_ExecuteDegaussActionEnd(Context);
                            if (res == RESULT_SUCCESS)
                            {
                                ;
                            }
                            else if (res == RESULT_WAIT)
                            {
                                return;
                            }
                            else
                            {
                                Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                                return;
                            }
                            // 判断单机还是并机
                            Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                            if (Context->fault_recovery_state == AUTO_RECOVERY_CONNECT_SINGLE_CIRCUIT_DEGAUSS)
                            {
                                Context->fault_recovery_state = AUTO_RECOVERY_CONNECT_SINGLE_CIRCUIT;
                            }
                            else if (Context->fault_recovery_state == AUTO_RECOVERY_CONNECT_PARALLEL_CIRCUIT_DEGAUSS)
                            {
                                Context->fault_recovery_state = AUTO_RECOVERY_CONNECT_PARALLEL_CIRCUIT;
                            }
                        }
                        break;
                    case AUTO_RECOVERY_SUB_DEGAUSS_FAILED:
                        {
                            // 失败
                            Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_INVALID;
                            Context->fault_recovery_state = AUTO_RECOVERY_FAILED;
                            Cabinet_SetAlarm(Context, ALARM_QR3_STATE_ERR, "degauss failed");
                        }
                        break;
                    default:
                        {
                            Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_START;
                        }
                        break;
                }
            }
            break;
        case AUTO_RECOVERY_CONNECT_SINGLE_CIRCUIT:
            {
                res = Cabinet_ConnectSingleCircuit(Context);
                if (res == RESULT_SUCCESS)
                {
                    // 设置旋钮状态
                    Context->switch_list.single_switch = SWITCH_ON;
                    Context->switch_list.bus1_switch = SWITCH_OFF;
                    // 设置区段柜状态
                    Context->state = CABINET_STATE_SINGLE;
                    Context->target_state = CABINET_STATE_INVALID;
                    // 故障恢复流程
                    Context->fault_recovery_state = AUTO_RECOVERY_IDLE;
                    // 取消逻辑告警
                    AlarmWord1.DataBit.Bit13 = 0;
                    AlarmWord1.DataBit.Bit14 = 0;
                    AlarmWord2.DataBit.Bit10 = 0;
                    // 恢复同步柜信号丢失重启标志
                    allow_sync_signal_lost_recovery = true;
                }
                else if (res == RESULT_FAILED)
                {
                    Context->fault_recovery_state = AUTO_RECOVERY_FAILED;
                    Cabinet_SetAlarm(Context, ALARM_AUTO_SELFSTART_FAL, "cabinet self start failed");
                    Cabinet_ErrBranch(Context);
                    // 新故障
                    Context->fault_recovery_ctx.fault_status = true;
                    if (Context->fault_recovery_ctx.last_fault_code == 31)
                    {
                        NPR_FaultCode = 31;
                        Context->state = CABINET_STATE_SINGLE;
                    }
                }
            }
            break;
        case AUTO_RECOVERY_CONNECT_PARALLEL_CIRCUIT:
            {
                res = Cabinet_ConnectParallelCircuit(Context);
                if (res == RESULT_SUCCESS)
                {
                    // 设置旋钮状态
                    Context->switch_list.single_switch = SWITCH_OFF;
                    Context->switch_list.bus1_switch = SWITCH_ON;
                    // 设置区段柜状态
                    Context->state = CABINET_STATE_PARALLEL;
                    Context->target_state = CABINET_STATE_INVALID;
                    // 故障恢复流程
                    Context->fault_recovery_state = AUTO_RECOVERY_IDLE;
                    // 取消逻辑告警
                    AlarmWord1.DataBit.Bit13 = 0;
                    AlarmWord1.DataBit.Bit14 = 0;
                    AlarmWord2.DataBit.Bit10 = 0;
                }
                else if (res == RESULT_FAILED)
                {
                    Context->fault_recovery_state = AUTO_RECOVERY_FAILED;
                    Cabinet_SetAlarm(Context, ALARM_AUTO_SELFSTART_FAL, "cabinet self start failed");
                    Cabinet_ErrBranch(Context);
                    // 新故障
                    Context->fault_recovery_ctx.fault_status = true;
                    if (Context->fault_recovery_ctx.last_fault_code == 32)
                    {
                        NPR_FaultCode = 32;
                        Context->state = CABINET_STATE_PARALLEL;
                    }
                }
            }
            break;
        case AUTO_RECOVERY_FAILED:
            {
                // 清空故障自启中的二次重启标志
                allow_convert_single = false;
                // 清空自动控制流程状态
                gAutoRequestParallelCount = 0;
                Context->fault_recovery_state = AUTO_RECOVERY_IDLE;
                Context->recovery_degauss_sub_state = AUTO_RECOVERY_SUB_DEGAUSS_START;
                Context->fault_timer_start = 0;
                Context->fault_timer_duration = 0;
                Context->parallel_request_sent = false;
                Context->parallel_request_start = 0;
                Context->recovery_degauss_start_time = 0;
                Context->recovery_degauss_delay_ms = 0;
                Cabinet_SetAlarm(Context, ALARM_NONE, "auto recovery failed");
                Cabinet_ErrBranch(Context);
                // 新故障
                Context->fault_recovery_ctx.fault_status = true;
            }
            break;
        default:break;
    }
}

// 自动并机流程
static void
Cabinet_ProcessAutoParallel(CabinetContext_t* Context)
{
    static uint16_t count = 0;
    static uint16_t singleToParaCount = 0;
    ExecuteResult_t res;
    uint16_t status;

    // 读取电源柜状态
    Context->power_status = CAN_Adapter_GetPowerStatus();
    // 判断电源是否由单机->并机
    if (Context->power_status.single_to_parallel_flag == false)
    {
        return;
    }

    count++;
    if (count < 60000)
    {
        status = Cabinet_GetComSyncToSectionStatus();
        AdapterStatus_t sync_status = CAN_Adapter_GetAdapterStatus();
        CommSyncToSection_t grid_status = CAN_Adapter_GetCommSyncToSectionStatus();
        if ((Context->state == CABINET_STATE_SINGLE) &&
            (Context->switch_list.A3QF1_switch == SWITCH_ON) &&
            (Context->switch_list.A3QR1_switch == SWITCH_ON) &&
            ((status>>9)&1 == 1) &&
            (grid_status.sync_status.bit.off_grid_all == 0) &&
            (sync_status.sync_online_status)
           )
        {
            singleToParaCount = 0;
            // 闭合并机回路
            res = Cabinet_ConnectParallelCircuit(Context);
            if (res == RESULT_SUCCESS)
            {
                // 设置旋钮状态
                Context->switch_list.single_switch = SWITCH_ON;
                Context->switch_list.bus1_switch = SWITCH_ON;
                // 设置区段柜状态
                Context->state = CABINET_STATE_BACKUP;
            }
            else if (res == RESULT_WAIT)
            {
                return;
            }
            else
            {
                Cabinet_SetAlarm(Context, ALARM_NONE, "The parallel operation circuit connection failed");
                return;
            }
        }

        if (Context->state == CABINET_STATE_BACKUP)
        {
            if (singleToParaCount < (Auto_SingParaConv_Time * 1000))
            {
                singleToParaCount ++;
                return;
            }
            // 断开单机回路
            Context->switch_control(DO_ID_A3QR1, SWITCH_OFF);
            Context->switch_control(DO_ID_A3QF1, SWITCH_OFF);
            // 等待开关反馈
            res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF1, SWITCH_OFF, 3500, 20, 500);
            if (res == RESULT_SUCCESS)
            {
                // 设置旋钮状态
                Context->switch_list.single_switch = SWITCH_OFF;
                Context->switch_list.bus1_switch = SWITCH_ON;
                // 设置区段柜状态
                Context->state = CABINET_STATE_PARALLEL;
                // 清空单转并状态标志
                CAN_Adapter_ClearPowerStatus();
                // 取消退过激
                CAN_Adapter_SetAvoidOverdrive(0);
                // 清空
                count = 0;
            }
            else if (res == RESULT_WAIT)
            {
                return;
            }
            else
            {
                Cabinet_SetAlarm(Context, ALARM_NONE, "The parallel operation circuit connection failed");
                return;
            }
        }
    }
    else
    {
        count = 0;
        CAN_Adapter_ClearPowerStatus();
    }
}

// 解列
static ExecuteResult_t
Cabinet_OneclickDisconnect(CabinetContext_t* Context)
{
    static uint16_t ParaToSingleCount = 0;
    ExecuteResult_t res;

    // 读取电源柜状态
    Context->power_status = CAN_Adapter_GetPowerStatus();
    // 判断电源是否单机/并机
    if (!((Context->power_status.run_state == POWER_SINGLE_RUNNING) ||
                (Context->power_status.run_state == POWER_PARALLEL_RUNNING)))
    {
        Cabinet_SetAlarm(Context, ALARM_PWR_STATE_MISMATCH, "power status abnormal,one-click disconnect failed");
        return RESULT_INVALID_STATE;
    }

    if (Context->state == CABINET_STATE_PARALLEL)
    {
        ParaToSingleCount = 0;
        // 闭合单机回路
        Context->switch_control(DO_ID_A3QF1, SWITCH_ON);
        Context->switch_control(DO_ID_A3QR1, SWITCH_ON);
        // 等待开关反馈
        res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF1, SWITCH_ON, 3500, 20, 500);
        if (res == RESULT_SUCCESS)
        {
            // 设置旋钮状态
            Context->switch_list.single_switch = SWITCH_ON;
            Context->switch_list.bus1_switch = SWITCH_ON;
            // 设置区段柜状态
            Context->state = CABINET_STATE_BACKUP;
        }
        else if (res == RESULT_WAIT)
        {
            return RESULT_WAIT;
        }
        else
        {
            Cabinet_SetAlarm(Context, ALARM_QF1_STATE_ERR, "The single operation circuit connection failed");
            Context->switch_feedback_wait_state = SWITCH_FEEDBACK_IDLE;
            return RESULT_FAILED;
        }
    }

    if (Context->state == CABINET_STATE_BACKUP)
    {
        if (ParaToSingleCount < (Auto_SingParaConv_Time * 1000))
        {
            ParaToSingleCount ++;
            return RESULT_WAIT;
        }
        // 断开并机回路
        Context->switch_control(DO_ID_A3QR2, SWITCH_OFF);
        Context->switch_control(DO_ID_A3QF2, SWITCH_OFF);
        // 等待开关反馈
        res = Cabinet_WaitForSwitchFeedback(Context, DI_ID_A3QF2, SWITCH_OFF, 3500, 20, 500);
        if (res == RESULT_SUCCESS)
        {
            // 设置旋钮状态
            Context->switch_list.single_switch = SWITCH_ON;
            Context->switch_list.bus1_switch = SWITCH_OFF;
            // 设置区段柜状态
            Context->state = CABINET_STATE_SINGLE;
        }
        else if (res == RESULT_WAIT)
        {
            return RESULT_WAIT;
        }
        else
        {
            Cabinet_SetAlarm(Context, ALARM_QF2_STATE_ERR, "The parallel operation circuit connection failed");
            Context->switch_feedback_wait_state = SWITCH_FEEDBACK_IDLE;
            return RESULT_FAILED;
        }
    }
    return res;
}





