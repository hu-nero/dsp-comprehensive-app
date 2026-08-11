/*
 * can_app.c
 *
 *  Created on: 2025年12月25日
 *      Author: huxl
 */

/* can_application.c - 应用演示层 */
#include "can_app.h"
#include <stdio.h>
#include <string.h>
#include "Services/Adapter/can_adapter.h"
#include "Main/Variable.h"
#include "GPIO\Custom_IOMacro.H"
#include "SDK/Hal/Timer/hal_timer.h"


static Debounce_t gDebounceList[DI_ID_MAX];
static CanAppA3QFxStatus_t gCanAppA3QFxStatus;
static uint16_t s_switchStatus[5] = {0, 0, 0, 0, 0};

static CAN_App_func_status_handler_t g_func_status_handler = NULL;
// 全局柜体控制上下文
static CabinetContext_t g_cabinet_context;
// 硬件开关控制接口
static ExecuteResult_t Hardware_SwitchControl(uint16_t SwitchId, SwitchState_t State);
static uint16_t Hardware_SwitchFeed(uint16_t SwitchId);
static uint16_t Hardware_DebounceInput(Debounce_t *Deb_Ptr, uint16_t Raw, uint16_t Counter);
static uint16_t Hardware_VoltageRead(VoltageReadType_t VoltagePhaseType);
static float Hardware_CurrentRead(CurrentReadType_t CurrentPhaseType);
static void Hardware_AlarmCallback(AlarmType_t AlarmType, const char* Message);

void CAN_App_JogSignalHandler(void);
void CAN_App_TurnOnA3QF1(void);
void CAN_App_TurnOffA3QF1(void);
void CAN_App_TurnOnA3QF2(void);
void CAN_App_TurnOffA3QF2(void);
void CAN_App_RecordPanelSwitchStatus(void);

// 应用层CAN接收处理函数
static void
CAN_App_CanRxHandler(TeCanPort Port, FuncCode_t Func, uint16_t SrcAddr, uint16_t *Data, uint16_t Dlc)
{
    // 根据不同功能码处理
    switch (Func)
    {
        case FUNC_FAULT://0x00
            {
                uint16_t u16Data[8] = {};
                memcpy(u16Data, Data, Dlc);
                //CAN_Agent_SendFault(Port, SrcAddr, FAULT_LEVEL_WARNING, 0x01);

                if (Port == eCanPort_0)
                {
                    // test
                	CAN_Agent_SendFault(Port, SrcAddr, FAULT_LEVEL_WARNING, 0x01);
//                    CAN_Agent_SendControl(Port, SrcAddr, CMD_START, 0x01);
                }
                else if (Port == eCanPort_1)
                {
                    // test
                	CAN_Agent_SendFault(Port, SrcAddr, FAULT_LEVEL_WARNING, 0x01);
//                    CAN_Agent_SendControl(Port, SrcAddr, CMD_START, 0x02);
                }
            }
            break;

        case FUNC_CONTROL://0x01
            {
                uint16_t u16Data[8] = {};
                memcpy(u16Data, Data, Dlc);
                //CAN_Agent_SendControl(Port, SrcAddr, CMD_START, 0x01);
                // TODO:控制处理
                CAN_Agent_SendCtrlResp(Port, SrcAddr, RESP_SUCCESS);

            }
            break;

        case FUNC_RESPONSE://0x02
            {
                uint16_t u16Data[8] = {};
                memcpy(u16Data, Data, Dlc);
                // TODO:此处需要根据实际应用识别响应数据，失败则如何成功则如何
                //CAN_Agent_SendCtrlResp(Port, SrcAddr, RESP_SUCCESS);

            }
            break;

        case FUNC_STATUS://0x03
            {
                uint16_t u16Data[8] = {};
                memcpy(u16Data, Data, sizeof(uint16_t)*Dlc);
                // 回调
                if (g_func_status_handler)
                {
                    g_func_status_handler(Port, u16Data, Dlc);
                }
            }
            break;
        case FUNC_PARAM_CMD://0x04
            {

            }
            break;
        case FUNC_PARAM_RESPONSE://0x05
            {
                uint16_t u16Data[8] = {};
                memcpy(u16Data, Data, Dlc);
                // TODO:此处需要根据实际应用解析数据，校验数据完整性
            }
            break;
        case FUNC_PARAM_DATA://0x06
            {
                // TODO:数据存储处理
            }
            break;
        case FUNC_HEARTBEAT://0x07
            {
                uint16_t u16Data[8] = {};
                uint16_t u16DataTmp[31] = {0x11,0x11,0x11,0x11,0x11,0x11,
                		0x22,0x22,0x22,0x22,0x22,0x22,
                		0x33,0x33,0x33,0x33,0x33,0x33,
						0x44,0x44,0x44,0x44,0x44,0x44,
						0x55,0x55,0x55,0x55,0x55,0x55,
						0x66};
                memcpy(u16Data, Data, Dlc);
                //CAN_Agent_SendHeartbeat(Port);

                // test1
                //CAN_Agent_SendParamCmd(Port, SrcAddr, PARAM_DEV_RECTIFIER, PARAM_CMD_START, 2, 8);

                // test2
                CAN_App_SendParam(Port, SrcAddr, PARAM_DEV_RECTIFIER, u16DataTmp, 31);
            }
            break;

        default:
            break;
    }
}

// 设置消息接收回调函数
void
CAN_App_Set_func_status_handler(CAN_App_func_status_handler_t Handler)
{
	g_func_status_handler = Handler;
}

// 应用层初始化
void
CAN_App_Init(void)
{
    // 初始化CAN协议栈
    CAN_Agent_Init(eCanPort_0);
    CAN_Agent_Init(eCanPort_1);
    // 注册接收回调到CAN驱动
    CAN_SetRxHandler(eCanPort_0, CAN_App_CanRxHandler);
    CAN_SetRxHandler(eCanPort_1, CAN_App_CanRxHandler);

    // 初始化柜体控制
    if (!Cabinet_Init(&g_cabinet_context,
                      Hardware_SwitchControl,
                      Hardware_SwitchFeed,
                      Hardware_VoltageRead,
                      Hardware_CurrentRead,
                      Hardware_AlarmCallback))
    {
        // init failed
        return;
    }

    // 初始化点动开关状态
    memset(&gCanAppA3QFxStatus, 0, sizeof(CanAppA3QFxStatus_t));
    // 去抖参数初始化
    memset(gDebounceList, 0, sizeof(gDebounceList));
}

// 数据接收主循环
void
CAN_App_RxLoop(void)
{
    // 分别处理两个CAN端口的协议栈
    CAN_Agent_Process(eCanPort_0);
    CAN_Agent_Process(eCanPort_1);
}

// 应用层主循环
void
CAN_App_MainLoop(void)
{
    // 处理柜体状态机
    Cabinet_Process(&g_cabinet_context);
    
    // 点动信号生成
    CAN_App_JogSignalHandler();
    
    // 点动信号识别
    CAN_App_RecordPanelSwitchStatus();
}

void
CAN_App_Switch_Init(void)
{
    uint16_t i,id;
    uint64_t state = 0;
    IO_Scan();
    // 底板IO
    Hardware_SwitchControl(DO_ID_REMOTE_SINGLE_CTRL_FEED,SWITCH_ON);   // 本地远端
    Hardware_SwitchControl(DO_ID_K2,SWITCH_ON);          // 1号消磁指示灯
    Hardware_SwitchControl(DO_ID_A3QF1,SWITCH_ON);       // 单机QF1
    Hardware_SwitchControl(DO_ID_REMOTE_PARALEL_CTRL_FEED,SWITCH_ON);      // 消磁按键K5
    Hardware_SwitchControl(DO_ID_A3QF2,SWITCH_ON);       // 并机QF2
    Hardware_SwitchControl(DO_ID_A3QR8,SWITCH_ON);       // 2号消磁回路QR8
    Hardware_SwitchControl(DO_ID_A3QR3,SWITCH_ON);       // 1号消磁回路QR3
    Hardware_SwitchControl(DO_ID_A3QR4,SWITCH_ON);       // 补偿电容QR4
    Hardware_SwitchControl(DO_ID_A3QR5,SWITCH_ON);       // 补偿电容QR5
    Hardware_SwitchControl(DO_ID_A3QR6,SWITCH_ON);       // 补偿电容QR6
    Hardware_SwitchControl(DO_ID_A3QR7,SWITCH_ON);       // 补偿电容QR7
    Hardware_SwitchControl(DO_ID_K14,SWITCH_ON);         // 2号消磁指示灯
    Hardware_SwitchControl(DO_ID_RUNLED,SWITCH_ON);      // 补偿电容QR7
    Hardware_SwitchControl(DO_ID_FLTLED,SWITCH_ON);      // 补偿电容QR7
    // 扩展板IO
    Hardware_SwitchControl(DO_ID_A3QR9,SWITCH_ON);       // 补偿电容QR9
    Hardware_SwitchControl(DO_ID_A3QR10,SWITCH_ON);      // 补偿电容QR10
    Hardware_SwitchControl(DO_ID_A3QR11,SWITCH_ON);      // 补偿电容QR11
    Hardware_SwitchControl(DO_ID_A3QR12,SWITCH_ON);      // 补偿电容QR12
    Hardware_SwitchControl(DO_ID_A3QR1,SWITCH_ON);       // 单机QR1
    Hardware_SwitchControl(DO_ID_A3QR2,SWITCH_ON);       // 并机QR2
    IO_Scan();
	for(i=0;i<50000;i++)
    Hardware_SwitchControl(DO_ID_REMOTE_SINGLE_CTRL_FEED,SWITCH_OFF);   // 本地远端
    Hardware_SwitchControl(DO_ID_K2,SWITCH_OFF);          // 一号消磁指示灯
    Hardware_SwitchControl(DO_ID_A3QF1,SWITCH_OFF);       // 单机QF1
    Hardware_SwitchControl(DO_ID_REMOTE_PARALEL_CTRL_FEED,SWITCH_OFF);      // 消磁按键K5
    Hardware_SwitchControl(DO_ID_A3QF2,SWITCH_OFF);       // 并机QF2
    Hardware_SwitchControl(DO_ID_A3QR8,SWITCH_OFF);       // 2号消磁回路QR8
    Hardware_SwitchControl(DO_ID_A3QR3,SWITCH_OFF);       // 1号消磁回路QR3
    Hardware_SwitchControl(DO_ID_A3QR4,SWITCH_OFF);       // 补偿电容QR4
    Hardware_SwitchControl(DO_ID_A3QR5,SWITCH_OFF);       // 补偿电容QR5
    Hardware_SwitchControl(DO_ID_A3QR6,SWITCH_OFF);       // 补偿电容QR6
    Hardware_SwitchControl(DO_ID_A3QR7,SWITCH_OFF);       // 补偿电容QR7
    Hardware_SwitchControl(DO_ID_K14,SWITCH_OFF);         // 补偿电容QR7
    Hardware_SwitchControl(DO_ID_RUNLED,SWITCH_OFF);      // 补偿电容QR7
    Hardware_SwitchControl(DO_ID_FLTLED,SWITCH_OFF);      // 补偿电容QR7
    // 扩展板IO
    Hardware_SwitchControl(DO_ID_A3QR9,SWITCH_OFF);       // 补偿电容QR9
    Hardware_SwitchControl(DO_ID_A3QR10,SWITCH_OFF);      // 补偿电容QR10
    Hardware_SwitchControl(DO_ID_A3QR11,SWITCH_OFF);      // 补偿电容QR11
    Hardware_SwitchControl(DO_ID_A3QR12,SWITCH_OFF);      // 补偿电容QR12
    Hardware_SwitchControl(DO_ID_A3QR1,SWITCH_OFF);       // 单机QR1
    Hardware_SwitchControl(DO_ID_A3QR2,SWITCH_OFF);       // 并机QR2
    IO_Scan();

    for (id = DI_ID_LOCALREMOTE; id <= DI_ID_A3QS18_2; id++)
    {
        if (Hardware_SwitchFeed(id))
        {
            state |= (1ULL << id);
        }
    }
    IO_Scan();
    state = state;






    /*IO_Scan();*/
    /*Hardware_SwitchControl(DO_ID_A3QF1,SWITCH_OFF);*/
    /*Hardware_SwitchControl(DO_ID_A3QF2,SWITCH_OFF);*/
    /*Hardware_SwitchControl(DO_ID_A3QR1,SWITCH_OFF);*/
    /*Hardware_SwitchControl(DO_ID_A3QR2,SWITCH_OFF);*/
    /*Hardware_SwitchControl(DO_ID_A3QR3,SWITCH_OFF);*/
    /*Hardware_SwitchControl(DO_ID_A3QR8,SWITCH_OFF);*/
    /*{*/
        /*if (Cap_Ctrl_Word.DataBit.Bit0 == 1)*/
        /*{*/
            /*Cap_Ctrl_Word.DataBit.Bit0 = 1;*/
            /*Hardware_SwitchControl(DO_ID_A3QR4, SWITCH_ON);*/
        /*}*/
        /*else*/
        /*{*/
            /*Cap_Ctrl_Word.DataBit.Bit0 = 0;*/
            /*Hardware_SwitchControl(DO_ID_A3QR4, SWITCH_OFF);*/
        /*}*/

        /*if (Cap_Ctrl_Word.DataBit.Bit1 == 1)*/
        /*{*/
            /*Cap_Ctrl_Word.DataBit.Bit1 = 1;*/
            /*Hardware_SwitchControl(DO_ID_A3QR5, SWITCH_ON);*/
        /*}*/
        /*else*/
        /*{*/
            /*Cap_Ctrl_Word.DataBit.Bit1 = 0;*/
            /*Hardware_SwitchControl(DO_ID_A3QR5, SWITCH_OFF);*/
        /*}*/

        /*if (Cap_Ctrl_Word.DataBit.Bit2 == 1)*/
        /*{*/
            /*Cap_Ctrl_Word.DataBit.Bit2 = 1;*/
            /*Hardware_SwitchControl(DO_ID_A3QR6, SWITCH_ON);*/
        /*}*/
        /*else*/
        /*{*/
            /*Cap_Ctrl_Word.DataBit.Bit2 = 0;*/
            /*Hardware_SwitchControl(DO_ID_A3QR6, SWITCH_OFF);*/
        /*}*/

        /*if (Cap_Ctrl_Word.DataBit.Bit3 == 1)*/
        /*{*/
            /*Cap_Ctrl_Word.DataBit.Bit3 = 1;*/
            /*Hardware_SwitchControl(DO_ID_A3QR7, SWITCH_ON);*/
        /*}*/
        /*else*/
        /*{*/
            /*Cap_Ctrl_Word.DataBit.Bit3 = 0;*/
            /*Hardware_SwitchControl(DO_ID_A3QR7, SWITCH_OFF);*/
        /*}*/

        /*if (Cap_Ctrl_Word.DataBit.Bit7 == 1)*/
        /*{*/
            /*Cap_Ctrl_Word.DataBit.Bit7 = 1;*/
            /*Hardware_SwitchControl(DO_ID_A3QR9, SWITCH_ON);*/
        /*}*/
        /*else*/
        /*{*/
            /*Cap_Ctrl_Word.DataBit.Bit7 = 0;*/
            /*Hardware_SwitchControl(DO_ID_A3QR9, SWITCH_OFF);*/
        /*}*/

        /*if (Cap_Ctrl_Word.DataBit.Bit8 == 1)*/
        /*{*/
            /*Cap_Ctrl_Word.DataBit.Bit8 = 1;*/
            /*Hardware_SwitchControl(DO_ID_A3QR10, SWITCH_ON);*/
        /*}*/
        /*else*/
        /*{*/
            /*Cap_Ctrl_Word.DataBit.Bit8 = 0;*/
            /*Hardware_SwitchControl(DO_ID_A3QR10, SWITCH_OFF);*/
        /*}*/

        /*if (Cap_Ctrl_Word.DataBit.Bit9 == 1)*/
        /*{*/
            /*Cap_Ctrl_Word.DataBit.Bit9 = 1;*/
            /*Hardware_SwitchControl(DO_ID_A3QR11, SWITCH_ON);*/
        /*}*/
        /*else*/
        /*{*/
            /*Cap_Ctrl_Word.DataBit.Bit9 = 0;*/
            /*Hardware_SwitchControl(DO_ID_A3QR11, SWITCH_OFF);*/
        /*}*/

        /*if (Cap_Ctrl_Word.DataBit.Bit10 == 1)*/
        /*{*/
            /*Cap_Ctrl_Word.DataBit.Bit10 = 1;*/
            /*Hardware_SwitchControl(DO_ID_A3QR12, SWITCH_ON);*/
        /*}*/
        /*else*/
        /*{*/
            /*Cap_Ctrl_Word.DataBit.Bit10 = 0;*/
            /*Hardware_SwitchControl(DO_ID_A3QR12, SWITCH_OFF);*/
        /*}*/
    /*}*/

    /*Hardware_SwitchControl(DO_ID_REMOTE_SINGLE_CTRL_FEED,SWITCH_OFF);*/
    /*Hardware_SwitchControl(DO_ID_REMOTE_PARALEL_CTRL_FEED,SWITCH_OFF);*/
    /*Hardware_SwitchControl(DO_ID_K2,SWITCH_OFF);*/
    /*Hardware_SwitchControl(DO_ID_K14,SWITCH_OFF);*/
    /*// 读取面板、柜体开关状态*/
    /*g_cabinet_context.switch_list.manual_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_LOCALREMOTE);*/
    /*g_cabinet_context.switch_list.emergency_stop_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_EMERGENCY_STOP);*/
    /*// 读取内部开关状态*/
    /*g_cabinet_context.switch_list.A3QS1_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS1);*/
    /*g_cabinet_context.switch_list.A3K17_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3K17);*/
    /*g_cabinet_context.switch_list.A3QS2_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS2);*/
    /*g_cabinet_context.switch_list.A3QS3_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS3);*/
    /*g_cabinet_context.switch_list.A3QF1_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QF1);*/
    /*g_cabinet_context.switch_list.A3QF2_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QF2);*/
    /*g_cabinet_context.switch_list.A3QF3_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QF3);*/
    /*g_cabinet_context.switch_list.A3QR1_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QR1);*/
    /*g_cabinet_context.switch_list.A3QR2_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QR2);*/

    /*g_cabinet_context.switch_list.A3QS4_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS4);*/
    /*g_cabinet_context.switch_list.A3K19_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3K19);*/
    /*g_cabinet_context.switch_list.A3QS5_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS5);*/
    /*g_cabinet_context.switch_list.A3QS6_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS6);*/

    /*g_cabinet_context.switch_list.A3QS7_1_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS7_1);            // JH01/1*/
    /*g_cabinet_context.switch_list.A3QS7_2_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS7_2);            // JH01/2*/
    /*g_cabinet_context.switch_list.A3QS8_1_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS8_1);            // JH02/1*/
    /*g_cabinet_context.switch_list.A3QS8_2_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS8_2);            // JH02/2*/
    /*g_cabinet_context.switch_list.A3QS9_1_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS9_1);            // JH03/1*/
    /*g_cabinet_context.switch_list.A3QS9_2_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS9_2);            // JH03/2*/
    /*g_cabinet_context.switch_list.A3QS10_1_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS10_1);          // JH04/1*/
    /*g_cabinet_context.switch_list.A3QS10_2_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS10_2);          // JH04/2*/
    /*g_cabinet_context.switch_list.A3QS11_1_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS11_1);          // JH05/1*/
    /*g_cabinet_context.switch_list.A3QS11_2_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS11_2);          // JH05/2*/
    /*g_cabinet_context.switch_list.A3QS12_1_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS12_1);          // JH06/1*/
    /*g_cabinet_context.switch_list.A3QS12_2_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS12_2);          // JH06/2*/
    /*g_cabinet_context.switch_list.A3QS13_1_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS13_1);          // JH07/1*/
    /*g_cabinet_context.switch_list.A3QS13_2_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS13_2);          // JH07/2*/
    /*g_cabinet_context.switch_list.A3QS14_1_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS14_1);          // JH08/1*/
    /*g_cabinet_context.switch_list.A3QS14_2_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS14_2);          // JH08/2*/
    /*g_cabinet_context.switch_list.A3QS15_1_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS15_1);          // JH09/1*/
    /*g_cabinet_context.switch_list.A3QS15_2_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS15_2);          // JH09/2*/
    /*g_cabinet_context.switch_list.A3QS16_1_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS16_1);          // JH10/1*/
    /*g_cabinet_context.switch_list.A3QS16_2_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS16_2);          // JH10/2*/
    /*g_cabinet_context.switch_list.A3QS17_1_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS17_1);          // JH11/1*/
    /*g_cabinet_context.switch_list.A3QS17_2_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS17_2);          // JH11/2*/
    /*g_cabinet_context.switch_list.A3QS18_1_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS18_1);          // JH12/1*/
    /*g_cabinet_context.switch_list.A3QS18_2_switch = (SwitchState_t)Hardware_SwitchFeed(DI_ID_A3QS18_2);          // JH12/2*/
    /*IO_Scan();*/
}

void
CAN_App_JogSignalHandler(void)
{
    uint32_t time = hal_timer_get_timestamp();
    if (gCanAppA3QFxStatus.A3QF1TurnOnStatus)
    {
        if (time - gCanAppA3QFxStatus.A3QF1TurnOntimerstamp >= 500)
        {
            IO_QF1SingOn_Dis;
            gCanAppA3QFxStatus.A3QF1TurnOnStatus = false;
            gCanAppA3QFxStatus.A3QF1TurnOntimerstamp = 0;
        }
    }
    if (gCanAppA3QFxStatus.A3QF1TurnOffStatus)
    {
        if (time - gCanAppA3QFxStatus.A3QF1TurnOfftimerstamp >= 500)
        {
            IO_QF1SingOff_Dis;
            gCanAppA3QFxStatus.A3QF1TurnOffStatus = false;
            gCanAppA3QFxStatus.A3QF1TurnOfftimerstamp = 0;
        }
    }

    if (gCanAppA3QFxStatus.A3QF2TurnOnStatus)
    {
        if (time - gCanAppA3QFxStatus.A3QF2TurnOntimerstamp >= 500)
        {
        	IO_QF2ParaOn_Dis;
            gCanAppA3QFxStatus.A3QF2TurnOnStatus = false;
            gCanAppA3QFxStatus.A3QF2TurnOntimerstamp = 0;
        }
    }
    if (gCanAppA3QFxStatus.A3QF2TurnOffStatus)
    {
        if (time - gCanAppA3QFxStatus.A3QF2TurnOfftimerstamp >= 500)
        {
        	IO_QF2ParaOff_Dis;
            gCanAppA3QFxStatus.A3QF2TurnOffStatus = false;
            gCanAppA3QFxStatus.A3QF2TurnOfftimerstamp = 0;
        }
    }
}

void
CAN_App_TurnOnA3QF1(void)
{
    IO_QF1SingOn_En;
    gCanAppA3QFxStatus.A3QF1TurnOnStatus = true;
    gCanAppA3QFxStatus.A3QF1TurnOntimerstamp = hal_timer_get_timestamp();
}

void CAN_App_TurnOffA3QF1(void)
{
	IO_QF1SingOff_En;
    gCanAppA3QFxStatus.A3QF1TurnOffStatus = true;
    gCanAppA3QFxStatus.A3QF1TurnOfftimerstamp = hal_timer_get_timestamp();
}

void
CAN_App_TurnOnA3QF2(void)
{
	IO_QF2ParaOn_En;
    gCanAppA3QFxStatus.A3QF2TurnOnStatus = true;
    gCanAppA3QFxStatus.A3QF2TurnOntimerstamp = hal_timer_get_timestamp();
}

void CAN_App_TurnOffA3QF2(void)
{
	IO_QF2ParaOff_En;
    gCanAppA3QFxStatus.A3QF2TurnOffStatus = true;
    gCanAppA3QFxStatus.A3QF2TurnOfftimerstamp = hal_timer_get_timestamp();
}

// 发送控制命令
void
CAN_App_SendControlToDevice(TeCanPort Port, uint16_t DstAddr)
{
    if (CAN_Agent_SendControl(Port, DstAddr, CMD_START, 0))
    {
        //控制命令发送成功
    }
    else
    {
        //控制命令发送失败
    }
}

// 发送故障报告
void
CAN_App_SendFaultRePort(TeCanPort Port)
{
    if (CAN_Agent_SendFault(Port, DEV_ADDRESS_BROADCAST, FAULT_LEVEL_WARNING, 0x0001))
    {
        //故障报告发送成功
    }
    else
    {
        //故障报告发送失败
    }
}

bool
CAN_App_SendParam(TeCanPort Port, uint16_t DstAddr, ParamDevice_t Device, uint16_t *Data, uint16_t TotalLength)
{
	return true;
}

void
CAN_App_RecordPanelSwitchStatus(void)
{
    if (Flag_IODgssCtrl == 1)
    {
        s_switchStatus[3] = ! s_switchStatus[3];
        Flag_IODgssCtrl = 0;
    }

    if (Flag_IODgss2Ctrl == 1)
    {
        s_switchStatus[4] = ! s_switchStatus[4];
        Flag_IODgss2Ctrl = 0;
    }
}

/**
 * @brief :硬件开关控制接口
 *
 * @param switch_id:开关id
 * @param state:开启/关闭
 *
 * @return :开关状态反馈;0/1
 */
static ExecuteResult_t
Hardware_SwitchControl(uint16_t SwitchId, SwitchState_t State)
{
    switch (SwitchId)
    {
        case DO_ID_REMOTE_SINGLE_CTRL_FEED:
            {
                if (State == SWITCH_ON)
                {
                	IO_REMOTE_SINGLE_CTRL_FEED_ON;
                }
                else if (State == SWITCH_OFF)
                {
                	IO_REMOTE_SINGLE_CTRL_FEED_OFF;
                }
            }
            break;
        case DO_ID_K2:
            {
                if (State == SWITCH_ON)
                {
                    IO_DgssAck_ON;
                }
                else if (State == SWITCH_OFF)
                {
                    IO_DgssAck_OFF;
                }
            }
            break;
        case DO_ID_REMOTE_PARALEL_CTRL_FEED:
            {
                if (State == SWITCH_ON)
                {
                	IO_REMOTE_PARALEL_CTRL_FEED_ON;
                }
                else if (State == SWITCH_OFF)
                {
                	IO_REMOTE_PARALEL_CTRL_FEED_OFF;
                }
            }
            break;
        case DO_ID_A3QF1:
            {
                if (State == SWITCH_ON)
                {
                    /*CAN_App_TurnOnA3QF1();*/
                    /*MainSta2WordCtrl.DataBit.SingQF1 = 1;*/
                    /*SwitchWord1.DataBit.DO_A3QF1 = 1;*/
                    IO_QF1SingOn_En;
                }
                else if (State == SWITCH_OFF)
                {
                    /*CAN_App_TurnOffA3QF1();*/
                    /*MainSta2WordCtrl.DataBit.SingQF1 = 0;*/
                    /*SwitchWord1.DataBit.DO_A3QF1 = 0;*/
                    IO_QF1SingOn_Dis;
                }
            }
            break;
        case DO_ID_A3QF2:
            {
                if (State == SWITCH_ON)
                {
                    /*CAN_App_TurnOnA3QF2();*/
                    /*MainSta2WordCtrl.DataBit.ParaQF2 = 1;*/
                    /*SwitchWord1.DataBit.DO_A3QF2 = 1;*/
                    IO_QF2ParaOn_En;
                }
                else if (State == SWITCH_OFF)
                {
                    /*CAN_App_TurnOffA3QF2();*/
                    /*MainSta2WordCtrl.DataBit.ParaQF2 = 0;*/
                    /*SwitchWord1.DataBit.DO_A3QF2 = 0;*/
                    IO_QF2ParaOn_Dis;
                }
            }
            break;
        case DO_ID_A3QR8:
            {
                if (State == SWITCH_ON)
                {
                    IO_QR8Dgss_ON;
                    MainSta2WordCtrl.DataBit.DgssKM2 = 1;
                }
                else if (State == SWITCH_OFF)
                {
                    IO_QR8Dgss_OFF;
                    MainSta2WordCtrl.DataBit.DgssKM2 = 0;
                }
            }
            break;
        case DO_ID_A3QR3:
            {
                if (State == SWITCH_ON)
                {
                    IO_QR3Dgss_ON;
                    MainSta2WordCtrl.DataBit.DgssKM1 = 1;
                }
                else if (State == SWITCH_OFF)
                {
                    IO_QR3Dgss_OFF;
                    MainSta2WordCtrl.DataBit.DgssKM1 = 0;
                }
            }
            break;
        case DO_ID_A3QR4:
            {
                if (State == SWITCH_ON)
                {
                    IO_QR4CompCap_ON;
                }
                else if (State == SWITCH_OFF)
                {
                    IO_QR4CompCap_OFF;
                }
            }
            break;
        case DO_ID_A3QR5:
            {
                if (State == SWITCH_ON)
                {
                    IO_QR5CompCap_ON;
                }
                else if (State == SWITCH_OFF)
                {
                    IO_QR5CompCap_OFF;
                }
            }
            break;
        case DO_ID_A3QR6:
            {
                if (State == SWITCH_ON)
                {
                    IO_QR6CompCap_ON;
                }
                else if (State == SWITCH_OFF)
                {
                    IO_QR6CompCap_OFF;
                }
            }
            break;
        case DO_ID_A3QR7:
            {
                if (State == SWITCH_ON)
                {
                    IO_QR7CompCap_ON;
                }
                else if (State == SWITCH_OFF)
                {
                    IO_QR7CompCap_OFF;
                }
            }
            break;
        case DO_ID_K14:
            {
                if (State == SWITCH_ON)
                {
                    IO_Dgss2Ack_ON;
                }
                else if (State == SWITCH_OFF)
                {
                    IO_Dgss2Ack_OFF;
                }
            }
            break;
        case DO_ID_RUNLED:
            {
                if (State == SWITCH_ON)
                {
                	IO_RunLed_ON;
                }
                else if (State == SWITCH_OFF)
                {
                	IO_RunLed_OFF;
                }
            }
            break;
        case DO_ID_FLTLED:
            {
                if (State == SWITCH_ON)
                {
                	IO_FltLed_ON;
                }
                else if (State == SWITCH_OFF)
                {
                	IO_FltLed_OFF;
                }
            }
            break;
        case DO_ID_A3QR9:
            {
                if (State == SWITCH_ON)
                {
                    IO_QR9CompCap_ON;
                }
                else if (State == SWITCH_OFF)
                {
                    IO_QR9CompCap_OFF;
                }
            }
            break;
        case DO_ID_A3QR10:
            {
                if (State == SWITCH_ON)
                {
                    IO_QR10CompCap_ON;
                }
                else if (State == SWITCH_OFF)
                {
                    IO_QR10CompCap_OFF;
                }
            }
            break;
        case DO_ID_A3QR11:
            {
                if (State == SWITCH_ON)
                {
                    IO_QR11CompCap_ON;
                }
                else if (State == SWITCH_OFF)
                {
                    IO_QR11CompCap_OFF;
                }
            }
            break;
        case DO_ID_A3QR12:
            {
                if (State == SWITCH_ON)
                {
                    IO_QR12CompCap_ON;
                }
                else if (State == SWITCH_OFF)
                {
                    IO_QR12CompCap_OFF;
                }
            }
            break;
        case DO_ID_A3QR1:
            {
                if (State == SWITCH_ON)
                {
                    IO_QR1Sing_ON;
                    MainSta2WordCtrl.DataBit.SingQR1 = 1;
                }
                else if (State == SWITCH_OFF)
                {
                    IO_QR1Sing_OFF;
                    MainSta2WordCtrl.DataBit.SingQR1 = 0;
                }
            }
            break;
        case DO_ID_A3QR2:
            {
                if (State == SWITCH_ON)
                {
                    IO_QR2Para_ON;
                    MainSta2WordCtrl.DataBit.ParaQR2 = 1;
                }
                else if (State == SWITCH_OFF)
                {
                    IO_QR2Para_OFF;
                    MainSta2WordCtrl.DataBit.ParaQR2 = 0;
                }
            }
            break;
        case DO_ID_RESET:
            {
                if (State == SWITCH_ON)
                {
                    Flag_IORstRef = 0;
                    Flag_IOSingCtrl = 0;
                    Flag_IOParaCtrl = 0;
                    Flag_IODgssCtrl=0;
                    Flag_IODgss2Ctrl=0;
                }
                else if (State == SWITCH_OFF)
                {
                }
            }
            break;
        case DO_ID_SINGLE_SET:
            {
                if (State == SWITCH_ON)
                {
                    s_switchStatus[1] = 1;
                }
                else if (State == SWITCH_OFF)
                {
                    s_switchStatus[1] = 0;
                }
            }
            break;
        case DO_ID_PARALLEL_SET:
            {
                if (State == SWITCH_ON)
                {
                    s_switchStatus[2] = 1;
                }
                else if (State == SWITCH_OFF)
                {
                    s_switchStatus[2] = 0;
                }
            }
            break;
        case DO_ID_SHORT_SET:
            {
                if (State == SWITCH_ON)
                {
                    s_switchStatus[3] = 1;
                }
                else if (State == SWITCH_OFF)
                {
                    s_switchStatus[3] = 0;
                }
            }
            break;
        case DO_ID_SHORT2_SET:
            {
                if (State == SWITCH_ON)
                {
                    s_switchStatus[4] = 1;
                }
                else if (State == SWITCH_OFF)
                {
                    s_switchStatus[4] = 0;
                }
            }
            break;
        default:break;
    }
    return RESULT_SUCCESS;
}

static uint16_t
Hardware_SwitchFeed(uint16_t SwitchId)
{
    switch (SwitchId)
    {
        case DI_ID_LOCALREMOTE:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_LOCALREMOTE], IO_LocRem_Feed, 10);
            }
        case DI_ID_EMERGENCY_STOP:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_EMERGENCY_STOP], IO_Estop_Feed, 20);
            }
        case DI_ID_RESET:
            {
                uint16_t state = Flag_IORstRef; 
                Flag_IORstRef = 0;
                /*return IO_RstRef_Feed;*/
                /*return s_switchStatus[0];*/
                return state;
            }
        case DI_ID_A3QF1:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QF1], IO_SingQF1_Feed, 10);
            }
        case DI_ID_A3QF2:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QF2], IO_ParaQF2_Feed, 10);
            }
        case DI_ID_A3QS1:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS1], IO_WorkLpQS1_Feed, 10);
            }
        case DI_ID_A3K17:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3K17], IO_CheckLpQS1_Feed, 10);
            }
        case DI_ID_A3QS2:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS2], IO_CompCapQS2_Feed, 10);
            }
        case DI_ID_A3QS3:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS3], IO_DgssQS3_Feed, 10);
            }
        case DI_ID_A3TB3_1:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3TB3_1], IO_PwrUps_Feed, 10);
            }
        case DI_ID_A3TB3_2:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3TB3_2], IO_PwrGrid_Feed, 10);
            }
        case DI_ID_A3QF3:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QF3], IO_DgssKM1_Feed, 10);
            }
        case DI_ID_A3QF8:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QF8], IO_DgssKM2_Feed, 10);
            }
        case DI_ID_SINGLE:
            {
                uint16_t state = Flag_IOSingCtrl; 
                Flag_IOSingCtrl = 0;
                return state;
            }
        case DI_ID_BUS1:
            {
                uint16_t state = Flag_IOParaCtrl; 
                Flag_IOParaCtrl = 0;
                return state;
            }
        case DI_ID_SHORT1:
            {
                uint16_t state = Flag_IODgssCtrl; 
                Flag_IODgssCtrl = 0;
                return state;
            }
        case DI_ID_SHORT2:
            {
                uint16_t state = Flag_IODgss2Ctrl; 
                Flag_IODgss2Ctrl = 0;
                return state;
            }
        case DI_ID_IMPACT_VEHICLE:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_IMPACT_VEHICLE], IO_ShockCar_Feed, 10);
            }
        case DI_ID_COMPENSATION_VEHICLE:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_COMPENSATION_VEHICLE], IO_CompCar_Feed, 10);
            }
        case DI_ID_REM_SINGLE_START:
            {
                uint16_t state = FlagRem_SingOn; 
                FlagRem_SingOn = 0;
                return state;
            }
        case DI_ID_REM_SINGLE_END:
            {
                uint16_t state = FlagRem_SingOff; 
                FlagRem_SingOff = 0;
                return state;
            }
        case DI_ID_REM_PARALLEL_START:
            {
                uint16_t state = FlagRem_ParaOn; 
                FlagRem_ParaOn = 0;
                return state;
            }
        case DI_ID_REM_PARALLEL_END:
            {
                uint16_t state = FlagRem_ParaOff; 
                FlagRem_ParaOff = 0;
                return state;
            }
        case DI_ID_REM_SHORT1_START:
            {
                uint16_t state = FlagRem_DgssOn; 
                FlagRem_DgssOn = 0;
                return state;
            }
        case DI_ID_REM_SHORT2_START:
            {
                uint16_t state = FlagRem_Dgss2On; 
                FlagRem_Dgss2On = 0;
                return state;
            }
        case DI_ID_A3QR1:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QR1], IO_SingQR1_Feed, 10);
            }
        case DI_ID_A3QR2:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QR2], IO_ParaQR2_Feed, 10);
            }
        case DI_ID_A3QS5:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS5], IO_CompCap2QS5_Feed, 10);
            }
        case DI_ID_A3QS6:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS6], IO_Dgss2QS6_Feed, 10);
            }
        case DI_ID_A3QS4:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS4], IO_WorkLp2QS4_Feed, 10);
            }
        case DI_ID_A3K19:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3K19], IO_CheckLp2QS4_Feed, 10);
            }
        case DI_ID_A3QS7_1:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS7_1], IO_LOAD_A3QS7_1_Feed, 10);
            }
        case DI_ID_A3QS7_2:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS7_2], IO_LOAD_A3QS7_2_Feed, 10);
            }
        case DI_ID_A3QS8_1:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS8_1], IO_LOAD_A3QS8_1_Feed, 10);
            }
        case DI_ID_A3QS8_2:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS8_2], IO_LOAD_A3QS8_2_Feed, 10);
            }
        case DI_ID_A3QS9_1:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS9_1], IO_LOAD_A3QS9_1_Feed, 10);
            }
        case DI_ID_A3QS9_2:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS9_2], IO_LOAD_A3QS9_2_Feed, 10);
            }
        case DI_ID_A3QS10_1:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS10_1], IO_LOAD_A3QS10_1_Feed, 10);
            }
        case DI_ID_A3QS10_2:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS10_2], IO_LOAD_A3QS10_2_Feed, 10);
            }
        case DI_ID_A3QS11_1:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS11_1], IO_LOAD_A3QS11_1_Feed, 10);
            }
        case DI_ID_A3QS11_2:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS11_2], IO_LOAD_A3QS11_2_Feed, 10);
            }
        case DI_ID_A3QS12_1:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS12_1], IO_LOAD_A3QS12_1_Feed, 10);
            }
        case DI_ID_A3QS12_2:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS12_2], IO_LOAD_A3QS12_2_Feed, 10);
            }
        case DI_ID_A3QS13_1:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS13_1], IO_LOAD_A3QS13_1_Feed, 10);
            }
        case DI_ID_A3QS13_2:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS13_2], IO_LOAD_A3QS13_2_Feed, 10);
            }
        case DI_ID_A3QS14_1:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS14_1], IO_LOAD_A3QS14_1_Feed, 10);
            }
        case DI_ID_A3QS14_2:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS14_2], IO_LOAD_A3QS14_2_Feed, 10);
            }
        case DI_ID_A3QS15_1:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS15_1], IO_LOAD_A3QS15_1_Feed, 10);
            }
        case DI_ID_A3QS15_2:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS15_2], IO_LOAD_A3QS15_2_Feed, 10);
            }
        case DI_ID_A3QS16_1:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS16_1], IO_LOAD_A3QS16_1_Feed, 10);
            }
        case DI_ID_A3QS16_2:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS16_2], IO_LOAD_A3QS16_2_Feed, 10);
            }
        case DI_ID_A3QS17_1:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS17_1], IO_LOAD_A3QS17_1_Feed, 10);
            }
        case DI_ID_A3QS17_2:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS17_2], IO_LOAD_A3QS17_2_Feed, 10);
            }
        case DI_ID_A3QS18_1:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS18_1], IO_LOAD_A3QS18_1_Feed, 10);
            }
        case DI_ID_A3QS18_2:
            {
                return Hardware_DebounceInput(&gDebounceList[DI_ID_A3QS18_2], IO_LOAD_A3QS18_2_Feed, 10);
            }
        default:break;
    }
    return 0;
}

static uint16_t
Hardware_DebounceInput(Debounce_t *Deb_Ptr, uint16_t Raw, uint16_t Counter)
{
    if (!Deb_Ptr->is_first)
    {
        Deb_Ptr->last_sample  = Raw;
        Deb_Ptr->stable_state = Raw;
        Deb_Ptr->counter = 0;
        Deb_Ptr->is_first = 1;
    }

    if (Raw == Deb_Ptr->last_sample)
    {
        if (Deb_Ptr->counter < Counter)
            Deb_Ptr->counter++;
        if (Deb_Ptr->counter >= Counter)
            Deb_Ptr->stable_state = Raw;
    }
    else
    {
        Deb_Ptr->counter = 0;
        Deb_Ptr->last_sample = Raw;
    }
    return Deb_Ptr->stable_state;
}

static uint16_t
Hardware_VoltageRead(VoltageReadType_t VoltagePhaseType)
{
    switch (VoltagePhaseType)
    {
        case VOLTAGE_U5_PHASE_A:
            {
                return UabSl_rmsf;
            }
        case VOLTAGE_U5_PHASE_B:
            {
                return UbcSl_rmsf;
            }
        case VOLTAGE_U5_PHASE_C:
            {
                return UcaSl_rmsf;
            }
        case VOLTAGE_U6_PHASE_A:
            {
                return UabPar_rmsf;
            }
        case VOLTAGE_U6_PHASE_B:
            {
                return UbcPar_rmsf;
            }
        case VOLTAGE_U6_PHASE_C:
            {
                return UcaPar_rmsf;
            }
        case VOLTAGE_U7_PHASE_A:
            {
            }
            break;
        case VOLTAGE_U7_PHASE_B:
            {
            }
            break;
        case VOLTAGE_U7_PHASE_C:
            {
            }
            break;
        default:break; 
    }
    return 0;
}

static float
Hardware_CurrentRead(CurrentReadType_t CurrentPhaseType)
{
    switch (CurrentPhaseType)
    {
        case CURRENT_I5_PHASE_A:
            {
                return IaPar_rmsf;
            }
        case CURRENT_I5_PHASE_B:
            {
                return IbPar_rmsf;
            }
        case CURRENT_I5_PHASE_C:
            {
                return IcPar_rmsf;
            }
        case CURRENT_I6_PHASE_A:
            {
                return IaOvh_rmsf;
            }
        case CURRENT_I6_PHASE_B:
            {
                return IbOvh_rmsf;
            }
        case CURRENT_I6_PHASE_C:
            {
                return IcOvh_rmsf;
            }
        default:break; 
    }
    return 0;
}

/* 硬件报警回调函数 */
static void
Hardware_AlarmCallback(AlarmType_t AlarmType, const char* Message)
{
    switch(AlarmType)
    {
        case ALARM_NONE:
            {
            }
            break;
        case ALARM_QSx_STATE_ERR:
            {
                AlarmWord2.DataBit.Bit0 = 1;
            }
            break;
        case ALARM_QF1_STATE_ERR:
            {
                AlarmWord2.DataBit.Bit1 = 1;
            }
            break;
        case ALARM_QF2_STATE_ERR:
            {
                AlarmWord2.DataBit.Bit2 = 1;
            }
            break;
        case ALARM_QR1_STATE_ERR:
            {
                AlarmWord2.DataBit.Bit3 = 1;
            }
            break;
        case ALARM_QR2_STATE_ERR:
            {
                AlarmWord2.DataBit.Bit4 = 1;
            }
            break;
        case ALARM_QR3_STATE_ERR:
            {
                AlarmWord2.DataBit.Bit5 = 1;//对应消磁状态异常
            }
            break;
        case ALARM_QR8_STATE_ERR:
            {
                AlarmWord2.DataBit.Bit5 = 1;//对应消磁状态异常
            }
            break;
        case ALARM_CABINET_SWITCH_MISMATCH:
            {
                AlarmWord2.DataBit.Bit6 = 1;
            }
            break;
        case ALARM_PWR_STATE_MISMATCH:
            {
                AlarmWord2.DataBit.Bit7 = 1;
            }
            break;
        case ALARM_HASCYCLE:
            {
                AlarmWord2.DataBit.Bit8 = 1;
            }
            break;
        case ALARM_PARA_FACTOR_MISMATHC:
            {
                AlarmWord2.DataBit.Bit9 = 1;
            }
            break;
        case ALARM_PWR_FLT:
            {
                AlarmWord1.DataBit.Bit13 = 1;
            }
            break;
        case ALARM_SYNC_DISCONNECT:
            {
                AlarmWord1.DataBit.Bit14 = 1;
            }
            break;
        case ALARM_AUTO_SELFSTART_FAL:
            {
                AlarmWord2.DataBit.Bit10 = 1;
            }
            break;
        case ALARM_FAULT:
            {
//                AlarmWord2.DataBit.Bit10 = 1;
            }
            break;
        default:break;
    }
}

