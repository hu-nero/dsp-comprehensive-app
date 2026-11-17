//////////////
// main.c
#include "DSP28x_Project.h"
#include "System\Custom_System.H"
#include "IQmathlib.H"
#include "SPI_EEPROM\Custom_SPI_EEPROM.h"
#include "Main\Custom_GlobalMacro.H"
#include "Main\Comm_Variable.H"
#include "main\Variable.h"
#include "math.h"
#include "string.h"
#include "GPIO\Custom_IOMacro.H"
#include "EPWM\Custom_PWM.H"
#include "ADCInner\Custom_InnerADC.H"
#include "Xintf\Custom_Xintf_ADC&IO.H"
#include "DMA/DMA.h"
#include "MCBSP_Flash\MCBSPB_Rom.H"
#include "MCBSP_Flash\Flash_Comm.H"
#include "SCI_monitor\EventLog.H"
#include "SCI_monitor\DataLog.H"
#include "SCI_monitor\MessageParse.h"
#include "SCI_monitor\version.h"
#include "SCI_monitor\ParaDefine.h"
#include "SCI_monitor\softscope.h"
#include "SCI_monitor\ParaDeal.h"
#include "SCI_monitor\SciConfig.h"
#include "SCI_ModbusS\Sci_Modbus_Config.H"
#include "SCI_ModbusS\Custom_ModbusRTU.H"
#include "SCI_ModbusM\Custom_Remote.H"
#include "SCI_DCS\Custom_DCS.H"

#include "Hal.h"
#include "App.h"
#include "stdint_fix.h"

//#define DEBUG
#define Release
//////////////////////////////////////////////////////////////////////
//////////////////////////////////////////////////////////////////////
extern unsigned int RamfuncsLoadStart, RamfuncsLoadEnd, RamfuncsRunStart;

void INT28335_process(void);
void pwm_init(void);
/******************************************************************/
interrupt void EPWM1_INT_Underflow_isr(void);
/******************************************************************/
void FunFaultReact(void);
void FunResetAct(void);
void FunStatusUpdate(void);
void FunRunLedUpdate(void);

void RemCommVarRemap(void);
void DcsCommVarRemap(void);
void GetVoltCurr(void);
void npr_silicon_shutdown_protection(void);
void npr_1ms_protection(void);
void npr_1s_protection(void);
void Main_BaseMs_Handler(void);

void RmsFillter(void);
void CalImbalance(void);
void RealTime20msFun(void);
void GetFlowRate_Calc(void);

void main(void)
{
	int i,j;

	DINT;
	InitSysCtrl();

	EALLOW;
	SysCtrlRegs.PCLKCR0.bit.TBCLKSYNC = 0;
	EDIS;

	memcpy( &RamfuncsRunStart,
			&RamfuncsLoadStart,
			&RamfuncsLoadEnd - &RamfuncsLoadStart);
	InitFlash();
	GPIO_init();

	for(i=0;i<5000;i++)
		for(j=0;j<10000;j++);

	InitXintf();

#ifdef DEBUG
	Sci_Monitor_init(&ScibRegs);
	Software_oscilloscopeInit();
#else
	Sci_Modbus_init(&ScibRegs, 375e5, 9600);
#endif

	/*Sci_DCS_init(&SciaRegs, 375e5, 9600);*/
	Sci_Remote_init(&ScicRegs, 375e5, 9600);

	InitSpi();
	DMA_Init();
	MCBSPB_Init();
	Zone7_Init();
	InitAdc();

	pwm_init();
	INT28335_process();

	variable_init();
    variable_algorithm_init();

	EALLOW;
	EPwm1Regs.TZCLR.bit.OST = 1;
	EPwm1Regs.TZCLR.bit.INT = 1;
	EPwm1Regs.TZCLR.bit.OST = 1;
	EDIS;

	EINT;

	Dis_PWM();
	ParaDownloadCtrlWord=1;

	CAN_App_Init();
    CAN_App_Switch_Init();
    hal_timer0_callback_set(Main_BaseMs_Handler);
    for(; ;)
    {
        CAN_App_RxLoop();
        EINT;
///////////////////////////////////////////////////////////////////////////////
#ifdef DEBUG
        Sci_Monitor_RxData(&ScibRegs, SCIBRecvBuffer, &SCIBRecvTail);
        Monitor_Rx_Protocol(SCIBRecvBuffer, &SCIBRecvFront, SCIBRecvTail, SCIBSendBuffer, &SCIBSendTail);
        Software_oscilloscope(SCIBSend_1ms, SCIBSendBuffer, &SCIBSendTail);
        Sci_Monitor_TxData(&ScibRegs, SCIBSendBuffer, &SCIBSendFront, SCIBSendTail, SCIBSend_1ms);
#else
        Modbus_Send_To_HMI();
        Sci_Modbus_RxData(&ScibRegs, Modbus_RecvBuffer, &Modbus_RecvTail, Modbus_Recv_BUFF_SIZE);
        ModbusRTU_Protocol(Modbus_RecvBuffer, &Modbus_RecvFront, Modbus_RecvTail, Modbus_Recv_BUFF_SIZE, Modbus_SendBuffer);
        Modbus_Recv_For_HMI();
        Sci_Modbus_SendArray_loop(&ScibRegs, Modbus_SendBuffer);
#endif
        ///////////////////////////////////////////////////////////////////////////////
        /*Sci_DCS_RxData(&SciaRegs, MbsDcs_RecvBuffer, &MbsDcs_RecvTail, Modbus_Recv_BUFF_SIZE);*/
        /*ModbusDcs_Protocol(MbsDcs_RecvBuffer, &MbsDcs_RecvFront, MbsDcs_RecvTail, Modbus_Recv_BUFF_SIZE, MbsDcs_SendBuffer);*/
        ///////////////////////////////////////////////////////////////////////////////
        Sci_Remote_RxData(&ScicRegs, MbsRem_RecvBuffer, &MbsRem_RecvTail, Modbus_Recv_BUFF_SIZE);
        ModbusRem_Protocol(MbsRem_RecvBuffer, &MbsRem_RecvFront, MbsRem_RecvTail, Modbus_Recv_BUFF_SIZE, MbsRem_SendBuffer);
        Sci_Remote_SendArray_loop(&ScicRegs, MbsRem_SendBuffer);
///////////////////////////////////////////////////////////////////////////////
        Flag_EEPROMCheck = EEPROMAccess(&ParaDownloadCtrlWord, &EEPROMAceNum);
        if(Flag_EEPROMCheck == 30)
        {
            /*if(FaultMask_Map(30) == 1)*/
            {
                if(NPR_FaultCode == 0)
                {
                    FunFaultReact();
                    ParaDownloadFaultNum = EEPROMAceNum - 1;
                    NPR_FaultCode = 30;
                }
            }
            FaultWord_Map(30);
        }

        if(CtrlCnt_LedTogg > 500)
        {
            CtrlCnt_LedTogg = 0;
            IO_DSPLED_TOG;
            GetFlowRate_Calc();
            CPLDSWVerRead();
            MotorFreq_1_FpgaScan();
            MotorFreq_2_FpgaScan();
            RemCommVarRemap();
        }

        if(RealTime1ms >= 20)
        {
            RealTime20msFun();
            RealTime1ms = 0;
        }
//////////////////////////////////////////////////////////////////////////////
        if(SysCnt_1s != SysCnt_1sOld)
        {
            SysCnt_1sOld = SysCnt_1s;
            CalImbalance();
            FunRunLedUpdate();
            npr_1s_protection();
            MainStusWord.DataBit.Toggle ^= 1;
        }
        //////////////////////////////////////////////////////////////////////////////
        if(SysCnt_1ms != SysCnt_1msOld)
        {
            SysCnt_1msOld = SysCnt_1ms;
            CAN_App_MainLoop();
            IO_Scan();
            FunStatusUpdate();
            npr_1ms_protection();
            FunResetAct();
///////////////////////////////////////////////////////////////////////////////////////////
            //Ctrl Logic
            if(Status_NPRRun == 0)
            {
                if(SysCnt_1ms >= 500)
                {
                    if(NPR_FaultCode == 0)
                    {
                        ParaDownloadCtrlWord = 1;
                        EEPROMAceNum = 1;
                        SysCnt_1ms = 0;
                        Status_NPRRun = 1;
                    }
                }
            }
    //////////////////////////////////////////////////////////////////////////////////////////
        }
    }
}
/******************************************************************/
void INT28335_process(void)
{
	InitPieCtrl();
	IER = 0x0000;    // Disable CPU interrupts and clear all CPU interrupt flags:
	IFR = 0x0000;
	InitPieVectTable();

	EALLOW;
	PieVectTable.EPWM1_INT = &EPWM1_INT_Underflow_isr;
	EDIS;

	IER |= M_INT2;   // Enable EPWM INTn in the PIE: Group 2 interrupt 1-2
	PieCtrlRegs.PIEIER2.bit.INTx1 = 1;

	IER |= M_INT3;   // PWM1(PWM) PWM2(ADSample)
	PieCtrlRegs.PIEIER3.bit.INTx1 = 1;

	EnableInterrupts();
	Dis_PWM();

	EALLOW;
	SysCtrlRegs.PCLKCR0.bit.TBCLKSYNC = 1;
	EDIS;
}
/******************************************************************/
void pwm_init(void)
{
	Dis_PWM();

	EALLOW;
	SysCtrlRegs.PCLKCR0.bit.TBCLKSYNC = 0;
	InitEPwm1();
	InitEPwm2();
	InitEPwm3();
	EDIS;
}
/******************************************************************/
void  RealTime20msFun(void)
{
	UINT temp = 0;
	UINT SysTimeSecond = 0;
	UINT SysTime_Minute = 0;
	UINT SysTime_Hour = 0;
	UINT SysTime_Day = 0;
	UINT SysTime_Month = 0;
	UINT SysTimeYearL = 0;
	/******************************************/

	temp = (Time_L & 0x000000FF);
	SysTimeSecond = (((temp & 0x00F0) >> 4) * 10 + (temp & 0x000F));
	if(SysTimeSecond>59)
		SysTimeSecond=59;

	temp = ((Time_L & 0x0000FF00) >> 8);
	SysTime_Minute = (((temp & 0x00F0) >> 4) * 10 + (temp & 0x000F));
	if(SysTime_Minute>59)
		SysTime_Minute=59;
	
	temp = ((Time_L & 0x00FF0000) >> 16);
	SysTime_Hour = (((temp & 0x00F0) >> 4) * 10 + (temp & 0x000F));
	if(SysTime_Hour>23)
		SysTime_Hour=23;
	
	temp = ((Time_L & 0xFF000000) >> 24);
	SysTime_Day = (((temp & 0x00F0) >> 4) * 10 + (temp & 0x000F));
	if(SysTime_Day>31)
		SysTime_Day=31;
	
	temp = Time_H & 0x000000FF;
	SysTime_Month = (((temp & 0x00F0) >> 4) * 10 + (temp & 0x000F));
	if(SysTime_Month>12)
		SysTime_Month=12;
	
	temp = ((Time_H & 0x0000FF00) >> 8);
	SysTimeYearL = (((temp & 0x00F0) >> 4) * 10 + (temp & 0x000F));
	if(SysTimeYearL>63)
		SysTimeYearL=63;
	
	ulRealTimeSecond  = (((long)SysTimeYearL) <<26)&0xFC000000;
	ulRealTimeSecond |= ( (long)SysTime_Month <<22)&0x03C00000;
	ulRealTimeSecond |= ( (long)SysTime_Day   <<17)&0x003E0000;
	ulRealTimeSecond |= ( (long)SysTime_Hour  <<12)&0x0001F000;
	ulRealTimeSecond |= (       SysTime_Minute<<6 )&0x00000FC0;
	ulRealTimeSecond |= SysTimeSecond              &0x003F;
}
void RemCommVarRemap(void)
{
	RemInputSum.StaWord1.DataInt = MainStusWord.DataInt;
	RemInputSum.StaWord2.DataInt = MainSta2Word.DataInt;
	RemInputSum.FltWord1.DataInt = FaultWord1.DataInt;
	RemInputSum.FltWord2.DataInt = FaultWord2.DataInt;
	RemInputSum.AlmWord1.DataInt = AlarmWord1.DataInt;
	RemInputSum.AlmWord2.DataInt = AlarmWord2.DataInt;
	RemInputSum.UabSl = UabSl_rmsf *10;
	RemInputSum.UbcSl = UbcSl_rmsf *10;
	RemInputSum.UcaSl  = UcaSl_rmsf *10;
	RemInputSum.UabPar = UabPar_rmsf *10;
	RemInputSum.UbcPar = UbcPar_rmsf *10;
	RemInputSum.UcaPar = UcaPar_rmsf *10;
	RemInputSum.UabOut = UabOut_rmsf *10;
	RemInputSum.UbcOut = UbcOut_rmsf *10;
	RemInputSum.UcaOut = UcaOut_rmsf *10;
	RemInputSum.Vol_Freq1= FpgaMotorFreq *10;
	RemInputSum.IaOut = IaPar_rmsf *10;
	RemInputSum.IbOut = IbPar_rmsf *10;
	RemInputSum.IcOut = IcPar_rmsf *10;
	RemInputSum.P_Sys = (s16)(P_Sys *10);
	RemInputSum.Q_Sys = (s16)(Q_Sys *10);
	RemInputSum.S_Sys = (s16)(S_Sys *10);
	RemInputSum.PF_Sys = (s16)(PF_Sys *100);
	RemInputSum.UabOut2 = UabOut2_rmsf *10;
	RemInputSum.UbcOut2 = UbcOut2_rmsf *10;
	RemInputSum.UcaOut2 = UcaOut2_rmsf *10;
	RemInputSum.Vol_Freq2= FpgaMotorFreq2 *10;
	RemInputSum.IaOut2 = IaOvh_rmsf *10;
	RemInputSum.IbOut2 = IbOvh_rmsf *10;
	RemInputSum.IcOut2 = IcOvh_rmsf *10;
	RemInputSum.P_Sys2 = (s16)(P_Sys2 *10);
	RemInputSum.Q_Sys2 = (s16)(Q_Sys2 *10);
	RemInputSum.S_Sys2 = (s16)(S_Sys2 *10);
	RemInputSum.PF_Sys2 = (s16)(PF_Sys2 *100);
	RemInputSum.FLwater = FlowRate*10;

	RemInputSum.KnifeWord1.DataInt = SwitchWord5.DataInt;
	RemInputSum.KnifeWord2.DataInt = SwitchWord6.DataInt;
}

void DcsCommVarRemap(void)
{

}
/******************************************************************/
void FunFaultReact(void)
{

}
/******************************************************************/
void FunResetAct(void)
{
	MainCtrlWord.DataBit.Reset = MainCtrlWord_PC.DataBit.Reset;
	if(MainStusWord.DataBit.Running == 1)
		MainCtrlWord.DataBit.Reset = 0;

	if(MainCtrlWord.DataBit.Reset == 1)
	{
		MainCtrlWord.DataInt = 0;
		MainCtrlWord.DataBit.Reset = 1;

		MainCtrlWord_PC.DataInt = 0;
		MainCtrlWord_PC.DataBit.Reset = 1;

		MainCtrlWord_CAN.DataInt = 0;
		MainCtrlWord_CAN.DataBit.Reset = 1;

		IO_FPGARST_EN;

		if(CtrlCnt_RstDelay == 0)
		{
			CtrlCnt_RstDelay = 1;
		}
	}

	if(CtrlCnt_RstDelay != 0)
	{
		CtrlCnt_RstDelay ++;
		if(CtrlCnt_RstDelay < 100)
		{
			MainCtrlWord.DataBit.Reset = 1;
		}
		if(CtrlCnt_RstDelay > 1500)
		{
			CtrlCnt_RstDelay = 0;

			MainCtrlWord.DataBit.Reset=0;
			MainCtrlWord_PC.DataBit.Reset=0;
			MainCtrlWord_CAN.DataBit.Reset=0;
		}
	}

	if((MainCtrlWord.DataBit.Reset == 0) && ((Flag_RstCmdOld & 0x0001) == 1))
	{
		if(MainStusWord.DataBit.Running == 0)
		{
			IO_PWM_UNLOCK;

			IO_FPGARST_DIS;
		}
	}
	Flag_RstCmdOld = MainCtrlWord.DataBit.Reset;
}
/******************************************************************/
void FunStatusUpdate(void)
{
	MainStusWord.DataBit.LocRem = IO_LocRem_Feed;
	MainStusWord.DataBit.Estop = IO_Estop_Feed;
	MainStusWord.DataBit.PwrUps = IO_PwrUps_Feed;
	MainStusWord.DataBit.PwrGrid = IO_PwrGrid_Feed;
	MainStusWord.DataBit.ShockCarIn = IO_ShockCar_Feed;
	MainStusWord.DataBit.CompCarIn = IO_CompCar_Feed;
	MainStusWord.DataBit.DgssKM2 = IO_DgssKM2_Feed;
	MainStusWord.DataBit.Cap5 = Cap_Ctrl_Word.DataBit.Bit7;
	MainStusWord.DataBit.Cap6 = Cap_Ctrl_Word.DataBit.Bit8;
	MainStusWord.DataBit.Cap7 = Cap_Ctrl_Word.DataBit.Bit9;
	MainStusWord.DataBit.Cap8 = Cap_Ctrl_Word.DataBit.Bit10;

	MainSta2Word.DataBit.SingQR1 = IO_SingQR1_Feed;
	MainSta2Word.DataBit.SingQF1 = IO_SingQF1_Feed;
	MainSta2Word.DataBit.ParaQR2 = IO_ParaQR2_Feed;
	MainSta2Word.DataBit.ParaQF2 = IO_ParaQF2_Feed;
	MainSta2Word.DataBit.WorkLpQS1 = IO_WorkLpQS1_Feed;
	MainSta2Word.DataBit.CheckLpQS1 = IO_CheckLpQS1_Feed;
	MainSta2Word.DataBit.CompCapQS2 = IO_CompCapQS2_Feed;
	MainSta2Word.DataBit.DgssQS3 = IO_DgssQS3_Feed;
	MainSta2Word.DataBit.DgssKM1 = IO_DgssKM1_Feed;
	MainSta2Word.DataBit.Cap1 = Cap_Ctrl_Word.DataBit.Bit0;
	MainSta2Word.DataBit.Cap2 = Cap_Ctrl_Word.DataBit.Bit1;
	MainSta2Word.DataBit.Cap3 = Cap_Ctrl_Word.DataBit.Bit2;
	MainSta2Word.DataBit.Cap4 = Cap_Ctrl_Word.DataBit.Bit3;
}

void FunRunLedUpdate(void)
{
	if((AlarmWord1.DataInt) || (AlarmWord2.DataInt))
	{
		MainStusWord.DataBit.Alarm = 1;
	}
    else
    {
		MainStusWord.DataBit.Alarm = 0;
    }

	if(NPR_FaultCode)
	{
		MainStusWord.DataBit.Fault = 1;
		MainStusWord.DataBit.Running = 0;
	}
	else
	{
		MainStusWord.DataBit.Fault = 0;

		if((MainSta2Word.DataBit.SingQF1 && MainSta2Word.DataBit.SingQR1) ||
           (MainSta2Word.DataBit.ParaQF2 && MainSta2Word.DataBit.ParaQR2))
		{
			MainStusWord.DataBit.Running = 1;
		}
		else
		{
			MainStusWord.DataBit.Running = 0;
		}
	}

	if(MainStusWord.DataBit.Running)
	{
		IO_RunLed_ON;
	}
	else
	{
		IO_RunLed_OFF;
	}

	if(MainStusWord.DataBit.Fault)
	{
		IO_FltLed_ON;
	}
    else if (MainStusWord.DataBit.Alarm)
    {
        IO_FltLed_TOG;
    }
	else
	{
        /*if (MainStusWord.DataBit.Alarm == 0)*/
        IO_FltLed_OFF;
	}
}
/******************************************************************/
void npr_1s_protection(void)
{
	uint16_t status1,status3,checkCircleStatus,work_condition;

	status1 = Cabinet_GetComPowerToSectionParamStatus1();
    status3 = Cabinet_GetComPowerToSectionStatus();
    checkCircleStatus = 0;
	/////////////////////////////////////////////

    // 本地 且 单机,工况再从通信获取
    if ((MainStusWord.DataBit.LocRem == 0) &&
        (MainSta2Word.DataBit.SingQF1 == 1) &&
        (MainSta2Word.DataBit.SingQR1 == 1))
    {
        // 工况由通信获取
        work_condition = ((status1>>4)&1);
    }
    else
    {
        // 工况2
        work_condition = 1;
    }

    // 工作回路：需要满足单机/并机；检修回路直接判断
    if ( (((MainSta2Word.DataBit.SingQF1 == 1) && (MainSta2Word.DataBit.SingQR1 == 1) && ((status3>>10)&1)) ||
          ((MainSta2Word.DataBit.ParaQF2 == 1) && (MainSta2Word.DataBit.ParaQR2 == 1))) ||
         (checkCircleStatus)
       )
    {
        // 对地
        if(vphase_min < AlmThr_UnderVolt_Phase)
        {
            if (AlmCnt_UnderVolt_Phase > AlmCntThr_UnderVolt_Phase)
            {
                AlmCnt_UnderVolt_Phase = AlmCntThr_UnderVolt_Phase;
                AlarmWord_Map(1);
            }
            else
            {
                AlmCnt_UnderVolt_Phase ++;
            }
        }
        else
        {
            if (AlmCnt_UnderVolt_Phase > 0)
            {
                AlmCnt_UnderVolt_Phase --;
                AlarmWord_Clear(1);
            }
        }

        // 工况1
        if (work_condition == 0)
        { 
            // 过压故障
            if(vLine_max > FltThr_OverVolt_Work1)
            {
                if(FltCnt_OverVolt_Work1 > 1)
                {
                    FltCnt_OverVolt_Work1 = 0;
                    NPR_FaultCode = 17;
                    FaultWord_Map(17);
                }
                else
                {
                    FltCnt_OverVolt_Work1 ++;
                }
            }
            else
            {
                FltCnt_OverVolt_Work1 = 0;
            }
            // 过压告警
            if(vLine_max > AlmThr_OverVolt_Work1)
            {
                AlmCnt_OverVolt_Work1 ++;
                // 仅告警
                if(AlmCnt_OverVolt_Work1 > 2)
                {
                    AlarmWord_Map(2);
                }
                // 告警转故障
                if(AlmCnt_OverVolt_Work1 > (AlmCntThr_OverVolt_Work1))
                {
                    AlmCnt_OverVolt_Work1 = AlmCntThr_OverVolt_Work1;
                    NPR_FaultCode = 17;
                    FaultWord_Map(17);
                }
            }
            else
            {
                if(AlmCnt_OverVolt_Work1 > 0)
                {
                    AlmCnt_OverVolt_Work1 --;
                    AlarmWord_Clear(2);
                }
            }

            /////////////////////////////////////////////
            // 单机直接判断欠压；并机需要读取同步柜给的并网有电信号
            if ((((MainSta2Word.DataBit.SingQF1 == 1) && (MainSta2Word.DataBit.SingQR1 == 1)) && ((status3>>10)&1)) ||
                ((MainSta2Word.DataBit.ParaQF2 == 1) && (MainSta2Word.DataBit.ParaQR2 == 1)) )
            {
                // 欠压故障
                if(vLine_min < FltThr_UnderVolt_Work1)
                {
                    if(FltCnt_UnderVolt_Work1 > AlmCntThr_UnderVolt_Work1)
                    {
                        FltCnt_UnderVolt_Work1 = 0;
                        NPR_FaultCode = 19;
                        FaultWord_Map(19);
                    }
                    else
                    {
                        FltCnt_UnderVolt_Work1 ++;
                    }
                }
                else
                {
                    FltCnt_UnderVolt_Work1 = 0;
                }
                // 欠压告警
                if(vLine_min < AlmThr_UnderVolt_Work1)
                {
                    if(AlmCnt_UnderVolt_Work1 > 2)
                    {
                        AlmCnt_UnderVolt_Work1 = 2;
                        AlarmWord_Map(4);
                    }
                    else
                    {
                        AlmCnt_UnderVolt_Work1 ++;
                    }
                }
                else
                {
                    AlmCnt_UnderVolt_Work1 = 0;
                    AlarmWord_Clear(4);
                }
                //////////////////////////////////////////////////
            }
            else
            {
                FltCnt_UnderVolt_Work1 = 0;
                AlmCnt_UnderVolt_Work1 = 0;
            }

            // 电流
            // 过流故障
            if(Iphase_max > FltThr_OverCurr_Work1)
            {
                if(FltCnt_OverCurr_Work1 > 1)
                {
                    FltCnt_OverCurr_Work1 = 0;
                    NPR_FaultCode = 23;
                    FaultWord_Map(23);
                }
                else
                {
                    FltCnt_OverCurr_Work1 ++;
                }
            }
            else
            {
                FltCnt_OverCurr_Work1 = 0;
            }
            // 过流告警
            if(Iphase_max > AlmThr_OverCurr_Work1)
            {
                if(AlmCnt_OverCurr_Work1 > AlmCntThr_OverCurr_Work1)
                {
                    AlmCnt_OverCurr_Work1 = 0;
                    NPR_FaultCode = 23;
                    FaultWord_Map(23);
                }
                else
                {
                    AlmCnt_OverCurr_Work1 ++;
                    if(AlmCnt_OverCurr_Work1 > 1)
                    {
                        AlarmWord_Map(8);
                    }
                }
            }
            else
            {
                if(AlmCnt_OverCurr_Work1 > 0)
                {
                    AlmCnt_OverCurr_Work1 --;
                    AlarmWord_Clear(8);
                }
            }
        }
        // 工况2
        else if ((work_condition == 1) ||
                 (checkCircleStatus)
                )
        {
            /////////////////////////////////////////////
            // 过压故障
            if(vLine_max > FltThr_OverVolt_Work2)
            {
                if(FltCnt_OverVolt_Work2 > 1)
                {
                    FltCnt_OverVolt_Work2 = 0;
                    NPR_FaultCode = 18;
                    FaultWord_Map(18);
                }
                else
                {
                    FltCnt_OverVolt_Work2 ++;
                }
            }
            else
            {
                FltCnt_OverVolt_Work2 = 0;
            }
            // 过压告警
            if(vLine_max > AlmThr_OverVolt_Work2)
            {
                AlmCnt_OverVolt_Work2 ++;
                if(AlmCnt_OverVolt_Work2 > 2)
                {
                    AlarmWord_Map(3);
                }
                if(AlmCnt_OverVolt_Work2 > (AlmCntThr_OverVolt_Work2))
                {
                    AlmCnt_OverVolt_Work2 = AlmCntThr_OverVolt_Work2;
                    NPR_FaultCode = 18;
                    FaultWord_Map(18);
                }
            }
            else
            {
                if(AlmCnt_OverVolt_Work2 > 0)
                {
                    AlmCnt_OverVolt_Work2 --;
                    AlarmWord_Clear(3);
                }
            }
            /////////////////////////////////////////////
            // 欠压
            // 单机直接判断欠压；并机需要读取同步柜给的并网有电信号
            if (((((MainSta2Word.DataBit.SingQF1 == 1) && (MainSta2Word.DataBit.SingQR1 == 1)) && ((status3>>10)&1)) ||
                 ((MainSta2Word.DataBit.ParaQF2 == 1) && (MainSta2Word.DataBit.ParaQR2 == 1))) ||
                (checkCircleStatus)
               )
            {
                // 欠压故障
                if(vLine_min < FltThr_UnderVolt_Work2)
                {
                    if(FltCnt_UnderVolt_Work2 > AlmCntThr_UnderVolt_Work2)
                    {
                        FltCnt_UnderVolt_Work2 = 0;
                        NPR_FaultCode = 20;
                        FaultWord_Map(20);
                    }
                    else
                    {
                        FltCnt_UnderVolt_Work2 ++;
                    }
                }
                else
                {
                    FltCnt_UnderVolt_Work2 = 0;
                }
                // 欠压告警
                if(vLine_min < AlmThr_UnderVolt_Work2)
                {
                    if(AlmCnt_UnderVolt_Work2 > 2)
                    {
                        AlmCnt_UnderVolt_Work2 = 2;
                        AlarmWord_Map(5);
                    }
                    else
                    {
                        AlmCnt_UnderVolt_Work2 ++;
                    }
                }
                else
                {
					AlmCnt_UnderVolt_Work2 = 0;
					AlarmWord_Clear(5);
                }
            }
            else
            {
            	FltCnt_UnderVolt_Work2 = 0;
                AlmCnt_UnderVolt_Work2 = 0;
            }

            // 电流
            // 过流故障
            if(Iphase_max > FltThr_OverCurr_Work2)
            {
                if(FltCnt_OverCurr_Work2 > 1)
                {
                    FltCnt_OverCurr_Work2 = 1;
                    NPR_FaultCode = 24;
                    FaultWord_Map(24);
                }
                else
                {
                    FltCnt_OverCurr_Work2 ++;
                }
            }
            else
            {
                FltCnt_OverCurr_Work2 = 0;
            }
            // 过流告警
            if(Iphase_max > AlmThr_OverCurr_Work2)
            {
                if(AlmCnt_OverCurr_Work2 > AlmCntThr_OverCurr_Work2)
                {
                    AlmCnt_OverCurr_Work2 = 0;
                    NPR_FaultCode = 24;
                    FaultWord_Map(24);
                }
                else
                {
                    AlmCnt_OverCurr_Work2 ++;
                    if(AlmCnt_OverCurr_Work2 > 1)
                    {
                        AlarmWord_Map(9);
                    }
                }
            }
            else
            {
                if(AlmCnt_OverCurr_Work2 > 0)
                {
                    AlmCnt_OverCurr_Work2 --;
                    AlarmWord_Clear(9);
                }
            }
        }
        //////////////////////////////////////////////////
        if (vLine_max > 100)
        {
            if(Uout_Imbalance > AlmThr_OverImba_Volt)
            {
                AlmCnt_OverImba_Volt ++;
                if(AlmCnt_OverImba_Volt > AlmCntThr_OverImba_Volt)
                {
                    AlarmWord_Map(6);
                }
            }
            else
            {
                AlmCnt_OverImba_Volt = 0;
                AlarmWord_Clear(6);
            }

            if(Uout_Imbalance > FltThr_OverImba_Volt)
            {
                if(FltCnt_OverImba_Volt < FltCntThr_OverImba_Volt)
                {
                    FltCnt_OverImba_Volt ++;
                }
                else
                {
                    NPR_FaultCode = 21;
                    FaultWord_Map(21);
                }
            }
            else
            {
                if(FltCnt_OverImba_Volt > 0)
                {
                    FltCnt_OverImba_Volt --;
                }
            }
        }
        ////////////////////////////////////////////////////////
        if (Iphase_max > 30)
        {
            if(Iout_Imbalance > AlmThr_OverImba_Curr)
            {
                AlmCnt_OverImba_Curr ++;
                if(AlmCnt_OverImba_Curr > AlmCntThr_OverImba_Curr)
                {
                    AlarmWord_Map(7);
                }
            }
            else
            {
                AlmCnt_OverImba_Curr = 0;
                AlarmWord_Clear(7);
            }

            if ((Iout_Imbalance > FltThr_OverImba_Curr) &&
                (IabcSum_rmsf < FltThr_OverCurr_Silicon)
               )
            {
                if(FltCnt_OverImba_Curr < FltCntThr_OverImba_Curr)
                {
                    FltCnt_OverImba_Curr ++;
                }
                else
                {
                    NPR_FaultCode = 22;
                    FaultWord_Map(22);
                }
            }
            else
            {
                if(FltCnt_OverImba_Curr > 0)
                {
                    FltCnt_OverImba_Curr --;
                }
            }
        }
    }
    else
    {
        AlarmWord_Clear(1);
        AlarmWord_Clear(2);
        AlarmWord_Clear(4);
        AlarmWord_Clear(8);
        AlarmWord_Clear(3);
        AlarmWord_Clear(5);
        AlarmWord_Clear(9);
        AlarmWord_Clear(6);
        AlarmWord_Clear(7);
        AlmCnt_UnderVolt_Phase = 0;
        FltCnt_OverVolt_Work1 = 0;
        AlmCnt_OverVolt_Work1 = 0;
        FltCnt_UnderVolt_Work1 = 0;
        AlmCnt_UnderVolt_Work1 = 0;
        FltCnt_OverCurr_Work1 = 0;
        AlmCnt_OverCurr_Work1 = 0;
        FltCnt_OverVolt_Work2 = 0;
        AlmCnt_OverVolt_Work2 = 0;
        FltCnt_UnderVolt_Work2 = 0;
        AlmCnt_UnderVolt_Work2 = 0;
        FltCnt_OverCurr_Work2 = 0;
        AlmCnt_OverCurr_Work2 = 0;
        AlmCnt_OverImba_Volt = 0;
        FltCnt_OverImba_Volt = 0;
        AlmCnt_OverImba_Curr = 0;
        FltCnt_OverImba_Curr = 0;
    }

    // 同步柜信号断开故障
    if ( (((status3>>11)&1) == 1) &&
         ((MainSta2Word.DataBit.ParaQF2 == 1) && (MainSta2Word.DataBit.ParaQR2 == 1)) &&
         (MainStusWord.DataBit.LocRem == 1)
       )
    {
        NPR_FaultCode = 33;
        FaultWord_Map(1);//FaultWord2.DataBit0
    }
    //////////////////////////////////////////////////////////
    if (Cap_Ctrl_Word.DataBit.Bit5)
    {
        // 下限I水流量保护
        if((FlowRate < FltThr_OverLow_Flow1) && (FlowRate >= FltThr_OverLow_Flow2))
        {
            AlarmWord_Map(10);
            if(FltCnt_OverLow_Flow1 > FltCntThr_OverLow_Flow1)
            {
                FltCnt_OverLow_Flow1 = FltCntThr_OverLow_Flow1;
                NPR_FaultCode = 25;
                FaultWord_Map(25);
            }
            else
            {
                FltCnt_OverLow_Flow1 ++;
            }
        }
        else
        {
            AlarmWord_Clear(10);
            FltCnt_OverLow_Flow1 = 0;
            if ((FltCnt_OverLow_Flow1 == 0) &&
                    (NPR_FaultCode == 25))
            {
                NPR_FaultCode = 0;
                FaultWord_Clear(25);
            }
        }
        // 下限II水流量保护
        if (FlowRate < FltThr_OverLow_Flow2)
        {
            AlarmWord_Map(13);
            if(FltCnt_OverLow_Flow2 > FltCntThr_OverLow_Flow2)
            {
                FltCnt_OverLow_Flow2 = FltCntThr_OverLow_Flow2;
                NPR_FaultCode = 29;
                FaultWord_Map(29);
            }
            else
            {
                FltCnt_OverLow_Flow2 ++;
            }
        }
        else
        {
            AlarmWord_Clear(13);
            FltCnt_OverLow_Flow2 = 0;
            if ((FltCnt_OverLow_Flow2 == 0) &&
                    (NPR_FaultCode == 29))
            {
                NPR_FaultCode = 0;
                FaultWord_Clear(29);
            }
        }
    }
    else
    {
        FltCnt_OverLow_Flow1 = 0;
        FltCnt_OverLow_Flow2 = 0;
        AlarmWord_Clear(10);
        AlarmWord_Clear(13);
        FaultWord_Clear(25);
        FaultWord_Clear(29);
    }

    // 可控硅开通故障
	if (MainStusWord.DataBit.Running)
    {
        if ((Iphase_min < FltThr_UnderCurr_Silicon) &&
            (IabcSum_rmsf < FltThr_OverCurr_Silicon)
           )
        {
        	if (AlmCnt_UnderCurr_Silicon > 2)
			{
                AlmCnt_UnderCurr_Silicon = 2;
                AlarmWord_Map(31);
			}
            else
            {
                AlmCnt_UnderCurr_Silicon ++;
            }

        	if(FltCnt_UnderCurr_Silicon > 7)
			{
				FltCnt_UnderCurr_Silicon = 7;
				NPR_FaultCode = 27;
				FaultWord_Map(27);
			}
			else
			{
				FltCnt_UnderCurr_Silicon ++;
			}
        }
        else
        {
			FltCnt_UnderCurr_Silicon = 0;
            AlmCnt_UnderCurr_Silicon = 0;
            AlarmWord_Clear(31);
        }
    }
    else
    {
        FltCnt_UnderCurr_Silicon = 0;
        AlmCnt_UnderCurr_Silicon = 0;
        AlarmWord_Clear(31);
    }

	if ((MainStusWord.DataBit.Running != 1) &&
        (((MainSta2Word.DataBit.SingQF1 == 0) && (MainSta2Word.DataBit.SingQR1 == 0)) &&
         ((MainSta2Word.DataBit.ParaQF2 == 0) && (MainSta2Word.DataBit.ParaQR2 == 0)))
       )

    {
        if ((Iphase_max > FltThr_OverCurr_Silicon) &&
            (IabcSum_rmsf < FltThr_OverCurr_Silicon)
           )
        {
        	if (AlmCnt_OverCurr_Silicon > 2)
			{
                AlmCnt_OverCurr_Silicon = 2;
                AlarmWord_Map(32);
			}
            else
            {
                AlmCnt_OverCurr_Silicon ++;
            }

			if(FltCnt_OverCurr_Silicon > 7)
			{
				FltCnt_OverCurr_Silicon = 7;
				NPR_FaultCode = 28;
				FaultWord_Map(28);
			}
			else
			{
				FltCnt_OverCurr_Silicon ++;
			}
		}
		else
		{
			FltCnt_OverCurr_Silicon = 0;
			AlmCnt_OverCurr_Silicon = 0;
            AlarmWord_Clear(32);
		}
    }
    else
    {
        FltCnt_OverCurr_Silicon = 0;
        AlmCnt_OverCurr_Silicon = 0;
        AlarmWord_Clear(32);
    }

    if (IabcSum_rmsf > FltThr_OverCurr_Silicon)
    {
        AlmCnt_OverIabc_Curr ++;
        if(AlmCnt_OverIabc_Curr > 5)
        {
            AlmCnt_OverIabc_Curr = 5;
            AlarmWord_Map(30);
        }
    }
    else
    {
        AlmCnt_OverIabc_Curr = 0;
        AlarmWord_Clear(30);
    }
    //////////////////////////////////////////////////////////
    if(MainStusWord.DataBit.PwrGrid)
    {
        AlarmWord_Clear(11);
    }
    else
    {
        AlarmWord_Map(11);
    }

    if(MainStusWord.DataBit.PwrUps)
    {
        AlarmWord_Clear(12);
    }
    else
    {
        AlarmWord_Map(12);
    }
    ////////////////////////////////////////////////////
    if(MainStusWord.DataBit.Estop)
    {
        FaultWord_Map(26);
    }
}

void Main_BaseMs_Handler(void)
{
    // 1ms任务
    SysCnt_1ms++;
    npr_silicon_shutdown_protection();
#ifdef DEBUG
    SCIBSend_1ms ++;
    if(SCIBSend_1ms >= 10000)
        SCIBSend_1ms = 0;
#endif
    // 系统计时
    RealTime1ms ++;
    // 500ms翻转
    CtrlCnt_LedTogg ++;
    // 1s任务
    SysCnt_1sBase ++;
    if(SysCnt_1sBase > 1000)
    {
        SysCnt_1sBase = 0;
        SysCnt_1s ++;

        if(SysCnt_1s >10000)
        {
            SysCnt_1s = 0;
        }
    }
}

void npr_silicon_shutdown_protection(void)
{
    // 可控硅关断
    if (FltFlg_Start_Silicon)
    {
        FltCnt_Start_Silicon ++;
        if (FltCnt_Start_Silicon <= 100)
        {
            float Ia_rms_tmp,Ib_rms_tmp,Ic_rms_tmp;
            float IaPar_rms_tmp,IbPar_rms_tmp,IcPar_rms_tmp;
            float IaOvh_rms_tmp,IbOvh_rms_tmp,IcOvh_rms_tmp;
            bool work1 = MainSta2Word.DataBit.WorkLpQS1 && (!MainSta2Word.DataBit.CheckLpQS1);
            bool work2 = SwitchWord5.DataBit.EX2_DI_A3QS4 && (!SwitchWord5.DataBit.EX2_DI_A3K19);

            IaPar_rms_tmp = fabsf((float)IaPar_rms * 0.000966);
            IbPar_rms_tmp = fabsf((float)IbPar_rms * 0.000966);
            IcPar_rms_tmp = fabsf((float)IcPar_rms * 0.000955);

            IaOvh_rms_tmp = fabsf((float)IaOvh_rms * 0.000966);
            IbOvh_rms_tmp = fabsf((float)IbOvh_rms * 0.000966);
            IcOvh_rms_tmp = fabsf((float)IcOvh_rms * 0.000955);
            if (work1 && work2)
            {
                bool bWorkFlag = ((IaPar_rms_tmp+IbPar_rms_tmp+IcPar_rms_tmp) > (IaOvh_rms_tmp+IbOvh_rms_tmp+IcOvh_rms_tmp)) ? 1 : 0;
                if (bWorkFlag)
                {
                    Ia_rms_tmp = IaPar_rms_tmp;
                    Ib_rms_tmp = IbPar_rms_tmp;
                    Ic_rms_tmp = IcPar_rms_tmp;
                }
                else
                {
                    Ia_rms_tmp = IaOvh_rms_tmp;
                    Ib_rms_tmp = IbOvh_rms_tmp;
                    Ic_rms_tmp = IcOvh_rms_tmp;
                }
            }
            else if (work1)
            {
                Ia_rms_tmp = IaPar_rms_tmp;
                Ib_rms_tmp = IbPar_rms_tmp;
                Ic_rms_tmp = IcPar_rms_tmp;
            }
            else if (work2)
            {
                Ia_rms_tmp = IaOvh_rms_tmp;
                Ib_rms_tmp = IbOvh_rms_tmp;
                Ic_rms_tmp = IcOvh_rms_tmp;
            }
            else
            {
                Ia_rms_tmp = 0;
                Ib_rms_tmp = 0;
                Ic_rms_tmp = 0;
            }
            if (((Ia_rms_tmp > FltThr_OverCurr_Silicon) ||
                 (Ib_rms_tmp > FltThr_OverCurr_Silicon) ||
                 (Ic_rms_tmp > FltThr_OverCurr_Silicon)) &&
                (IabcSum_rmsf < FltThr_OverCurr_Silicon)
               )
            {
                if(FltCnt_OverCurr_Silicon > 40)
                {
                    NPR_FaultCode = 28;
                    FaultWord_Map(28);
                    FltCnt_Start_Silicon = 0;
                    FltFlg_Start_Silicon = 0;
                    FltCnt_OverCurr_Silicon = 0;
                }
                else
                {
                    FltCnt_OverCurr_Silicon ++;
                }
            }
            else
            {
                FltCnt_OverCurr_Silicon = 0;
            }
        }
        else
        {
            FltCnt_Start_Silicon = 0;
            FltFlg_Start_Silicon = 0;
            FltCnt_OverCurr_Silicon = 0;
        }
    }
}

void npr_1ms_protection(void)
{
   // DO开关控制与反馈状态匹配(QR1、QR2、QR3、QR8、QF1、QF2)
   if (MainSta2WordCtrl.DataBit.SingQF1 != MainSta2Word.DataBit.SingQF1)
   {
       if (FltCnt_OverTime_QF1 < 2000)
       {
           FltCnt_OverTime_QF1++;
       }
       else
       {
           AlarmWord_Map(18);
       }
   }
   else
   {
       if (FltCnt_OverTime_QF1 > 0)
       {
           FltCnt_OverTime_QF1--;
           if (FltCnt_OverTime_QF1 == 0)
           {
               AlarmWord_Clear(18);
           }
       }
   }
   if (MainSta2WordCtrl.DataBit.ParaQF2 != MainSta2Word.DataBit.ParaQF2)
   {
       if (FltCnt_OverTime_QF2 < 2000)
       {
           FltCnt_OverTime_QF2++;
       }
       else
       {
           AlarmWord_Map(19);
       }
   }
   else
   {
       if (FltCnt_OverTime_QF2 > 0)
       {
           FltCnt_OverTime_QF2--;
           if (FltCnt_OverTime_QF2 == 0)
           {
               AlarmWord_Clear(19);
           }
       }
   }
   if (MainSta2WordCtrl.DataBit.SingQR1 != MainSta2Word.DataBit.SingQR1)
   {
       if (FltCnt_OverTime_QR1 < 2000)
       {
           FltCnt_OverTime_QR1++;
       }
       else
       {
           AlarmWord_Map(20);
       }
   }
   else
   {
       if (FltCnt_OverTime_QR1 > 0)
       {
           FltCnt_OverTime_QR1--;
           if (FltCnt_OverTime_QR1 == 0)
           {
               AlarmWord_Clear(20);
           }
       }
   }
   if (MainSta2WordCtrl.DataBit.ParaQR2 != MainSta2Word.DataBit.ParaQR2)
   {
       if (FltCnt_OverTime_QR2 < 2000)
       {
           FltCnt_OverTime_QR2++;
       }
       else
       {
           AlarmWord_Map(21);
       }
   }
   else
   {
       if (FltCnt_OverTime_QR2 > 0)
       {
           FltCnt_OverTime_QR2--;
           if (FltCnt_OverTime_QR2 == 0)
           {
               AlarmWord_Clear(21);
           }
       }
   }
   if (MainSta2WordCtrl.DataBit.DgssKM1 != MainSta2Word.DataBit.DgssKM1)
   {
       if (FltCnt_OverTime_QR3 < 2000)
       {
           FltCnt_OverTime_QR3++;
       }
       else
       {
           AlarmWord_Map(22);
       }
   }
   else
   {
       if (FltCnt_OverTime_QR3 > 0)
       {
           FltCnt_OverTime_QR3--;
           if (FltCnt_OverTime_QR3 == 0)
           {
               AlarmWord_Clear(22);
           }
       }
   }
   if (MainStusWordCtrl.DataBit.DgssKM2 != MainStusWord.DataBit.DgssKM2)
   {
       if (FltCnt_OverTime_QR8 < 2000)
       {
           FltCnt_OverTime_QR8++;
       }
       else
       {
           AlarmWord_Map(23);
       }
   }
   else
   {
       if (FltCnt_OverTime_QR8 > 0)
       {
           FltCnt_OverTime_QR8--;
           if (FltCnt_OverTime_QR8 == 0)
           {
               AlarmWord_Clear(23);
           }
       }
   }

   if ((((MainSta2WordCtrl.DataBit.SingQF1 == 1) && (MainSta2Word.DataBit.SingQF1 == 0)) ||
        ((MainSta2WordCtrl.DataBit.SingQR1 == 1) && (MainSta2Word.DataBit.SingQR1 == 0))) &&
       (Iphase_min < FltThr_UnderCurr_Silicon) &&
       (IabcSum_rmsf < FltThr_OverCurr_Silicon)
      )
   {
       if (FltCnt_OverTime_Single > 5500)
       {
           FltCnt_OverTime_Single = 0;
           NPR_FaultCode = 31;
           FaultWord1.DataBit.Bit14 = 1;
       }
       else
       {
           FltCnt_OverTime_Single ++;
       }
   }
   else
   {
       FltCnt_OverTime_Single = 0;
   }

   if ((((MainSta2WordCtrl.DataBit.SingQF1 == 0) && (MainSta2Word.DataBit.SingQF1 == 1)) ||
        ((MainSta2WordCtrl.DataBit.SingQR1 == 0) && (MainSta2Word.DataBit.SingQR1 == 1))) &&
       (Iphase_max > FltThr_OverCurr_Silicon) &&
       (IabcSum_rmsf < FltThr_OverCurr_Silicon)
      )
   {
       if (FltCnt_OverTime_Single2 > 5500)
       {
           FltCnt_OverTime_Single2 = 0;
           NPR_FaultCode = 31;
           FaultWord1.DataBit.Bit14 = 1;
       }
       else
       {
           FltCnt_OverTime_Single2 ++;
       }
   }
   else
   {
       FltCnt_OverTime_Single2 = 0;
   }

   if ((((MainSta2WordCtrl.DataBit.ParaQF2 == 1) && (MainSta2Word.DataBit.ParaQF2 == 0)) ||
        ((MainSta2WordCtrl.DataBit.ParaQR2 == 1) && (MainSta2Word.DataBit.ParaQR2 == 0))) &&
       (Iphase_min < FltThr_UnderCurr_Silicon) &&
       (IabcSum_rmsf < FltThr_OverCurr_Silicon)
      )
   {
       if (FltCnt_OverTime_Parallel > 5500)
       {
           FltCnt_OverTime_Parallel = 0;
           NPR_FaultCode = 32;
           FaultWord1.DataBit.Bit15 = 1;
       }
       else
       {
           FltCnt_OverTime_Parallel ++;
       }
   }
   else
   {
       FltCnt_OverTime_Parallel = 0;
   }

   if ((((MainSta2WordCtrl.DataBit.ParaQF2 == 0) && (MainSta2Word.DataBit.ParaQF2 == 1)) ||
        ((MainSta2WordCtrl.DataBit.ParaQR2 == 0) && (MainSta2Word.DataBit.ParaQR2 == 1))) &&
       (Iphase_max > FltThr_OverCurr_Silicon) &&
       (IabcSum_rmsf < FltThr_OverCurr_Silicon)
      )
   {
       if (FltCnt_OverTime_Parallel2 > 5500)
       {
           FltCnt_OverTime_Parallel2 = 0;
           NPR_FaultCode = 32;
           FaultWord1.DataBit.Bit15 = 1;
       }
       else
       {
           FltCnt_OverTime_Parallel2 ++;
       }
   }
   else
   {
       FltCnt_OverTime_Parallel2 = 0;
   }
}
/******************************************************************/
void GetFlowRate_Calc(void)
{
	float ftemp;
	if(uFlowRate < 0.4)
		uFlowRate = 0.4;

	if(uFlowRate > 2)
		uFlowRate = 2;

	ftemp = uFlowRate * 19.81 - 6.691;//uFlowRate *54.46 - 20.6

	FlowRate = FlowRate*0.9 + ftemp*0.1;
}
/******************************************************************/
void GetVoltCurr(void)
{
    /** 0.0966;//1.1592*/
    /** 0.0947;//1.1364*/
    /** 0.0947;//1.1364*/
    UabSl_rms -= ABS(UabSl_HalfMemory[SysCnt_10msRmsCalc]);
    UbcSl_rms -= ABS(UbcSl_HalfMemory[SysCnt_10msRmsCalc]);
    UcaSl_rms -= ABS(UcaSl_HalfMemory[SysCnt_10msRmsCalc]);

    UabPar_rms -= ABS(UabPar_HalfMemory[SysCnt_10msRmsCalc]);
    UbcPar_rms -= ABS(UbcPar_HalfMemory[SysCnt_10msRmsCalc]);
    UcaPar_rms -= ABS(UcaPar_HalfMemory[SysCnt_10msRmsCalc]);

    IaPar_rms -= ABS(IaPar_HalfMemory[SysCnt_10msRmsCalc]);
    IbPar_rms -= ABS(IbPar_HalfMemory[SysCnt_10msRmsCalc]);
    IcPar_rms -= ABS(IcPar_HalfMemory[SysCnt_10msRmsCalc]);
    IabcPar_rms -= ABS(IabcPar_HalfMemory[SysCnt_10msRmsCalc]);

    IaOvh_rms -= ABS(IaOvh_HalfMemory[SysCnt_10msRmsCalc]);
    IbOvh_rms -= ABS(IbOvh_HalfMemory[SysCnt_10msRmsCalc]);
    IcOvh_rms -= ABS(IcOvh_HalfMemory[SysCnt_10msRmsCalc]);
    IabcOvh_rms -= ABS(IabcOvh_HalfMemory[SysCnt_10msRmsCalc]);

    UaOut_rms -= ABS(UaOut_HalfMemory[SysCnt_10msRmsCalc]);
    UbOut_rms -= ABS(UbOut_HalfMemory[SysCnt_10msRmsCalc]);
    UcOut_rms -= ABS(UcOut_HalfMemory[SysCnt_10msRmsCalc]);

    UabOut_rms -= ABS(UabOut_HalfMemory[SysCnt_10msRmsCalc]);
    UbcOut_rms -= ABS(UbcOut_HalfMemory[SysCnt_10msRmsCalc]);
    UcaOut_rms -= ABS(UcaOut_HalfMemory[SysCnt_10msRmsCalc]);

    UaOut2_rms -= ABS(UaOut2_HalfMemory[SysCnt_10msRmsCalc]);
    UbOut2_rms -= ABS(UbOut2_HalfMemory[SysCnt_10msRmsCalc]);
    UcOut2_rms -= ABS(UcOut2_HalfMemory[SysCnt_10msRmsCalc]);

    UabOut2_rms -= ABS(UabOut2_HalfMemory[SysCnt_10msRmsCalc]);
    UbcOut2_rms -= ABS(UbcOut2_HalfMemory[SysCnt_10msRmsCalc]);
    UcaOut2_rms -= ABS(UcaOut2_HalfMemory[SysCnt_10msRmsCalc]);

    UabSl_HalfMemory[SysCnt_10msRmsCalc] = UabSl;
    UbcSl_HalfMemory[SysCnt_10msRmsCalc] = UbcSl;
    UcaSl_HalfMemory[SysCnt_10msRmsCalc] = UcaSl;

    UabPar_HalfMemory[SysCnt_10msRmsCalc] = UabPar;
    UbcPar_HalfMemory[SysCnt_10msRmsCalc] = UbcPar;
    UcaPar_HalfMemory[SysCnt_10msRmsCalc] = UcaPar;

    IaPar_HalfMemory[SysCnt_10msRmsCalc] = IaPar;
    IbPar_HalfMemory[SysCnt_10msRmsCalc] = IbPar;
    IcPar_HalfMemory[SysCnt_10msRmsCalc] = IcPar;
    IabcPar_HalfMemory[SysCnt_10msRmsCalc] = IabcPar;

    IaOvh_HalfMemory[SysCnt_10msRmsCalc] = IaOvh;
    IbOvh_HalfMemory[SysCnt_10msRmsCalc] = IbOvh;
    IcOvh_HalfMemory[SysCnt_10msRmsCalc] = IcOvh;
    IabcOvh_HalfMemory[SysCnt_10msRmsCalc] = IabcOvh;

    UaOut_HalfMemory[SysCnt_10msRmsCalc] = UaOut;
    UbOut_HalfMemory[SysCnt_10msRmsCalc] = UbOut;
    UcOut_HalfMemory[SysCnt_10msRmsCalc] = UcOut;

    UabOut_HalfMemory[SysCnt_10msRmsCalc] = UabOut;
    UbcOut_HalfMemory[SysCnt_10msRmsCalc] = UbcOut;
    UcaOut_HalfMemory[SysCnt_10msRmsCalc] = UcaOut;

    UaOut2_HalfMemory[SysCnt_10msRmsCalc] = UaOut2;
    UbOut2_HalfMemory[SysCnt_10msRmsCalc] = UbOut2;
    UcOut2_HalfMemory[SysCnt_10msRmsCalc] = UcOut2;

    UabOut2_HalfMemory[SysCnt_10msRmsCalc] = UabOut2;
    UbcOut2_HalfMemory[SysCnt_10msRmsCalc] = UbcOut2;
    UcaOut2_HalfMemory[SysCnt_10msRmsCalc] = UcaOut2;

    UabSl_rms += ABS(UabSl_HalfMemory[SysCnt_10msRmsCalc]);
    UbcSl_rms += ABS(UbcSl_HalfMemory[SysCnt_10msRmsCalc]);
    UcaSl_rms += ABS(UcaSl_HalfMemory[SysCnt_10msRmsCalc]);

    UabPar_rms += ABS(UabPar_HalfMemory[SysCnt_10msRmsCalc]);
    UbcPar_rms += ABS(UbcPar_HalfMemory[SysCnt_10msRmsCalc]);
    UcaPar_rms += ABS(UcaPar_HalfMemory[SysCnt_10msRmsCalc]);

    IaPar_rms += ABS(IaPar_HalfMemory[SysCnt_10msRmsCalc]);
    IbPar_rms += ABS(IbPar_HalfMemory[SysCnt_10msRmsCalc]);
    IcPar_rms += ABS(IcPar_HalfMemory[SysCnt_10msRmsCalc]);
    IabcPar_rms += ABS(IabcPar_HalfMemory[SysCnt_10msRmsCalc]);

    IaOvh_rms += ABS(IaOvh_HalfMemory[SysCnt_10msRmsCalc]);
    IbOvh_rms += ABS(IbOvh_HalfMemory[SysCnt_10msRmsCalc]);
    IcOvh_rms += ABS(IcOvh_HalfMemory[SysCnt_10msRmsCalc]);
    IabcOvh_rms += ABS(IabcOvh_HalfMemory[SysCnt_10msRmsCalc]);

    UaOut_rms += ABS(UaOut_HalfMemory[SysCnt_10msRmsCalc]);
    UbOut_rms += ABS(UbOut_HalfMemory[SysCnt_10msRmsCalc]);
    UcOut_rms += ABS(UcOut_HalfMemory[SysCnt_10msRmsCalc]);

    UabOut_rms += ABS(UabOut_HalfMemory[SysCnt_10msRmsCalc]);
    UbcOut_rms += ABS(UbcOut_HalfMemory[SysCnt_10msRmsCalc]);
    UcaOut_rms += ABS(UcaOut_HalfMemory[SysCnt_10msRmsCalc]);

    UaOut2_rms += ABS(UaOut2_HalfMemory[SysCnt_10msRmsCalc]);
    UbOut2_rms += ABS(UbOut2_HalfMemory[SysCnt_10msRmsCalc]);
    UcOut2_rms += ABS(UcOut2_HalfMemory[SysCnt_10msRmsCalc]);

    UabOut2_rms += ABS(UabOut2_HalfMemory[SysCnt_10msRmsCalc]);
    UbcOut2_rms += ABS(UbcOut2_HalfMemory[SysCnt_10msRmsCalc]);
    UcaOut2_rms += ABS(UcaOut2_HalfMemory[SysCnt_10msRmsCalc]);

    long long p_inst = 0, q_inst = 0, p_inst2 = 0, q_inst2 = 0;
    /*if( MainSta2Word.DataBit.WorkLpQS1 || MainSta2Word.DataBit.CheckLpQS1)*/
    {
        p_inst = (long long)UaOut * (long long)IaPar + (long long)UbOut * (long long)IbPar + (long long)UcOut * (long long)IcPar;
        q_inst = (long long)UbcOut * (long long)IaPar + (long long)UcaOut * (long long)IbPar + (long long)UabOut * (long long)IcPar;
    }

    P_sum -= P_inst_buf[pwr_buf_idx];
    P_inst_buf[pwr_buf_idx] = p_inst;
    P_sum += p_inst;

    Q_sum -= Q_inst_buf[pwr_buf_idx];
    Q_inst_buf[pwr_buf_idx] = q_inst;
    Q_sum += q_inst;

    /*if( SwitchWord5.DataBit.EX2_DI_A3QS4 || SwitchWord5.DataBit.EX2_DI_A3K19)*/
    {
        p_inst2 = (long long)UaOut2 * (long long)IaOvh + (long long)UbOut2 * (long long)IbOvh + (long long)UcOut2 * (long long)IcOvh;
        q_inst2 = (long long)UbcOut2 * (long long)IaOvh + (long long)UcaOut2 * (long long)IbOvh+ (long long)UabOut2 * (long long)IcOvh;
    }

    P_sum2 -= P_inst2_buf[pwr_buf_idx];
    P_inst2_buf[pwr_buf_idx] = p_inst2;
    P_sum2 += p_inst2;

    Q_sum2 -= Q_inst2_buf[pwr_buf_idx];
    Q_inst2_buf[pwr_buf_idx] = q_inst2;
    Q_sum2 += q_inst2;

    pwr_buf_idx = (pwr_buf_idx + 1) % PWM_SAMPLE_SIZE;

    UabSl_rmsf = UabSl_rmsf * 0.9999 + fabsf((float)UabSl_rms * 0.0000000955);//1.1592/12*0.0001/100 矫正系数/12数组*0.0001滤波/100 AD的移位恢复
    UbcSl_rmsf = UbcSl_rmsf * 0.9999 + fabsf((float)UbcSl_rms * 0.0000000955);
    UcaSl_rmsf = UcaSl_rmsf * 0.9999 + fabsf((float)UcaSl_rms * 0.0000000955);

    UabPar_rmsf = UabPar_rmsf * 0.9999 + fabsf((float)UabPar_rms * 0.0000000966);
    UbcPar_rmsf = UbcPar_rmsf * 0.9999 + fabsf((float)UbcPar_rms * 0.0000000955);
    UcaPar_rmsf = UcaPar_rmsf * 0.9999 + fabsf((float)UcaPar_rms * 0.0000000955);

    IaOvh_rmsf = IaOvh_rmsf * 0.99995 + fabsf((float)IaOvh_rms * 0.0000000483);//0.0000000966
    IbOvh_rmsf = IbOvh_rmsf * 0.99995 + fabsf((float)IbOvh_rms * 0.0000000483);//0.0000000966
    IcOvh_rmsf = IcOvh_rmsf * 0.99995 + fabsf((float)IcOvh_rms * 0.00000004775);//0.0000000955
    IabcOvh_rmsf = IabcOvh_rmsf * 0.9999 + fabsf((float)IabcOvh_rms * 0.0000000966);

    IaPar_rmsf = IaPar_rmsf * 0.99995 + fabsf((float)IaPar_rms * 0.0000000483);//0.0000000966
    IbPar_rmsf = IbPar_rmsf * 0.99995 + fabsf((float)IbPar_rms * 0.0000000483);//0.0000000966
    IcPar_rmsf = IcPar_rmsf * 0.99995 + fabsf((float)IcPar_rms * 0.00000004775);//0.0000000955
    IabcPar_rmsf = IabcPar_rmsf * 0.9999 + fabsf((float)IabcPar_rms * 0.0000000966);
    IabcSum_rmsf = (IabcPar_rmsf + IabcOvh_rmsf) * 0.5;

    UaOut_rmsf = UaOut_rmsf * 0.9999 + fabsf((float)UaOut_rms * 0.0000000970);
    UbOut_rmsf = UbOut_rmsf * 0.9999 + fabsf((float)UbOut_rms * 0.0000000966);
    UcOut_rmsf = UcOut_rmsf * 0.9999 + fabsf((float)UcOut_rms * 0.0000000966);

    UabOut_rmsf = UabOut_rmsf * 0.99995 + fabsf((float)UabOut_rms * 0.0000000485);//0.0000000970
    UbcOut_rmsf = UbcOut_rmsf * 0.99995 + fabsf((float)UbcOut_rms * 0.0000000483);//0.0000000966
    UcaOut_rmsf = UcaOut_rmsf * 0.99995 + fabsf((float)UcaOut_rms * 0.0000000483);//0.0000000966

    UaOut2_rmsf = UaOut2_rmsf * 0.9999 + fabsf((float)UaOut2_rms * 0.0000000944);
    UbOut2_rmsf = UbOut2_rmsf * 0.9999 + fabsf((float)UbOut2_rms * 0.0000000955);
    UcOut2_rmsf = UcOut2_rmsf * 0.9999 + fabsf((float)UcOut2_rms * 0.0000000937);

    UabOut2_rmsf = UabOut2_rmsf * 0.99995 + fabsf((float)UabOut2_rms * 0.0000000472);//0.0000000944
    UbcOut2_rmsf = UbcOut2_rmsf * 0.99995 + fabsf((float)UbcOut2_rms * 0.00000004775);//0.0000000955
    UcaOut2_rmsf = UcaOut2_rmsf * 0.99995 + fabsf((float)UcaOut2_rms * 0.00000004685);//0.0000000937

    P_Work = P_Work*0.9999 + (float)P_sum * 8.3333334e-10f; // x/12/10000/10000
    Q_Work = Q_Work*0.9999 + (float)Q_sum * 4.8112522e-10f; // x/12/10000/1.732/10000
    P_Work2 = P_Work2*0.9999 + (float)P_sum2 * 8.3333334e-10f; // x/12/10000/10000
    Q_Work2 = Q_Work2*0.9999 + (float)Q_sum2 * 4.8112522e-10f; // x/12/10000/1.732/10000

    SysCnt_10msRmsCalc ++;
    if(SysCnt_10msRmsCalc >= 12)
    {
        SysCnt_10msRmsCalc = 0;
        Flag_RmsBufFull = 1;
        Flag_RmsBufFull2 = 1;
    }

    if( MainSta2Word.DataBit.WorkLpQS1 && (!MainSta2Word.DataBit.CheckLpQS1) )
    {
        if(MainSta2Word.DataBit.SingQF1 || MainSta2Word.DataBit.ParaQF2)
        {
            P_Sys = (P_Work)*0.001073;
            Q_Sys = (Q_Work)*0.001062;
            if (Flag_RmsBufFull)
            {
                // 视在功率
                S_Work = P_Sys*P_Sys + Q_Sys*Q_Sys;
                S_Sys = sqrtf(MAX(S_Work, 0.0f));
                // 功率因子
                if (S_Sys != 0)
                {
                    PF_Sys = P_Sys / S_Sys;
                }
                Flag_RmsBufFull = 0;
            }
        }
        else
        {
            P_Sys = 0;
            Q_Sys = 0;
            S_Sys = 0;
            PF_Sys = 0;
        }
    }
    else if( (!MainSta2Word.DataBit.WorkLpQS1) && (MainSta2Word.DataBit.CheckLpQS1) )
    {
        if (vLine_max1 > 20)
        {
            P_Sys = (P_Work)*0.001073;
            Q_Sys = (Q_Work)*0.001062;
            if (Flag_RmsBufFull)
            {
                // 视在功率
                S_Work = P_Sys*P_Sys + Q_Sys*Q_Sys;
                S_Sys = sqrtf(MAX(S_Work, 0.0f));
                // 功率因子
                if (S_Sys != 0)
                {
                    PF_Sys = P_Sys / S_Sys;
                }
                Flag_RmsBufFull = 0;
            }
        }
        else
        {
            P_Sys = 0;
            Q_Sys = 0;
            S_Sys = 0;
            PF_Sys = 0;
        }
    }

    if( SwitchWord5.DataBit.EX2_DI_A3QS4 && (!SwitchWord5.DataBit.EX2_DI_A3K19) )
    {
        if(MainSta2Word.DataBit.SingQF1 || MainSta2Word.DataBit.ParaQF2)
        {
            P_Sys2 = (P_Work2)*0.001073;
            Q_Sys2 = (Q_Work2)*0.001062;
            if (Flag_RmsBufFull2)
            {
                // 视在功率
                S_Work2 = P_Sys2*P_Sys2 + Q_Sys2*Q_Sys2;
                S_Sys2 = sqrtf(MAX(S_Work2, 0.0f));
                // 功率因子
                if (S_Sys2 != 0)
                {
                    PF_Sys2 = P_Sys2 / S_Sys2;
                }
                Flag_RmsBufFull2 = 0;
            }
        }
        else
        {
            P_Sys2 = 0;
            Q_Sys2 = 0;
            S_Sys2 = 0;
            PF_Sys2 = 0;
        }
    }
    else if( (!SwitchWord5.DataBit.EX2_DI_A3QS4) && (SwitchWord5.DataBit.EX2_DI_A3K19) )
    {
        if (vLine_max2 > 20)
        {
            P_Sys2 = (P_Work2)*0.001073;
            Q_Sys2 = (Q_Work2)*0.001062;
            if (Flag_RmsBufFull2)
            {
                // 视在功率
                S_Work2 = P_Sys2*P_Sys2 + Q_Sys2*Q_Sys2;
                S_Sys2 = sqrtf(MAX(S_Work2, 0.0f));
                // 功率因子
                if (S_Sys2 != 0)
                {
                    PF_Sys2 = P_Sys2 / S_Sys2;
                }
                Flag_RmsBufFull2 = 0;
            }
        }
        else
        {
            P_Sys2 = 0;
            Q_Sys2 = 0;
            S_Sys2 = 0;
            PF_Sys2 = 0;
        }
    }
}

void RmsFillter(void)
{
	UabPar_rmsf = UabPar_rmsf * 0.995 + UabPar_rms * 0.005;
	UbcPar_rmsf = UbcPar_rmsf * 0.995 + UbcPar_rms * 0.005;
	UcaPar_rmsf = UcaPar_rmsf * 0.995 + UcaPar_rms * 0.005;

	UabSl_rmsf = UabSl_rmsf * 0.995 + UabSl_rms * 0.005;
	UbcSl_rmsf = UbcSl_rmsf * 0.995 + UbcSl_rms * 0.005;
	UcaSl_rmsf = UcaSl_rmsf * 0.995 + UcaSl_rms * 0.005;

	IaOvh_rmsf = IaOvh_rmsf * 0.995 + IaOvh_rms * 0.005;
	IbOvh_rmsf = IbOvh_rmsf * 0.995 + IbOvh_rms * 0.005;
	IcOvh_rmsf = IcOvh_rmsf * 0.995 + IcOvh_rms * 0.005;
	IabcOvh_rmsf = IabcOvh_rmsf * 0.995 + IabcOvh_rms * 0.005;

	IaPar_rmsf = IaPar_rmsf * 0.995 + IaPar_rms * 0.005;
	IbPar_rmsf = IbPar_rmsf * 0.995 + IbPar_rms * 0.005;
	IcPar_rmsf = IcPar_rmsf * 0.995 + IcPar_rms * 0.005;
	IabcPar_rmsf = IabcPar_rmsf * 0.995 + IabcPar_rms * 0.005;

	UaOut_rmsf = UaOut_rmsf * 0.995 + UaOut_rms * 0.005;
	UbOut_rmsf = UbOut_rmsf * 0.995 + UbOut_rms * 0.005;
	UcOut_rmsf = UcOut_rmsf * 0.995 + UcOut_rms * 0.005;

	UabOut_rmsf = UabOut_rmsf * 0.995 + UabOut_rms * 0.005;
	UbcOut_rmsf = UbcOut_rmsf * 0.995 + UbcOut_rms * 0.005;
	UcaOut_rmsf = UcaOut_rmsf * 0.995 + UcaOut_rms * 0.005;
}

void CalImbalance(void)
{
    float volbalance1 = 0.0f, volbalance2 = 0.0f, imbalance1 = 0.0f, imbalance2 = 0.0f;
    bool vhas1 = false, vhas2 = false, ihas1 = false, ihas2 = false;
    bool work1 = MainSta2Word.DataBit.WorkLpQS1 && (!MainSta2Word.DataBit.CheckLpQS1);
    bool work2 = SwitchWord5.DataBit.EX2_DI_A3QS4 && (!SwitchWord5.DataBit.EX2_DI_A3K19);

    // 相对地最低电压
    if (work1)
    {
        vphase_min = MIN(UaOut_rmsf, MIN(UbOut_rmsf, UcOut_rmsf));
    }
    else
    {
        vphase_min = 99999;
    }
    if (work2)
    {
        float vphase2_min = MIN(UaOut2_rmsf, MIN(UbOut2_rmsf, UcOut2_rmsf));
        if (vphase2_min < vphase_min) vphase_min = vphase2_min;
    }

    // 电压不平衡计算
    // 1号回路
    vLine_avg1 = (UabOut_rmsf + UbcOut_rmsf + UcaOut_rmsf) * 0.33f;
    vLine_min1 = MIN(MIN(UabOut_rmsf, UbcOut_rmsf), UcaOut_rmsf);
    vLine_max1 = MAX(MAX(UabOut_rmsf, UbcOut_rmsf), UcaOut_rmsf);

    // 2号回路
    vLine_avg2 = (UabOut2_rmsf + UbcOut2_rmsf + UcaOut2_rmsf) * 0.33f;
    vLine_min2 = MIN(MIN(UabOut2_rmsf, UbcOut2_rmsf), UcaOut2_rmsf);
    vLine_max2 = MAX(MAX(UabOut2_rmsf, UbcOut2_rmsf), UcaOut2_rmsf);

    // 计算线电压最大、最小、平均值
    if (work1 && work2)
    {
        vLine_min = (vLine_min1 < vLine_min2) ? vLine_min1 : vLine_min2;
        vLine_max = (vLine_max1 > vLine_max2) ? vLine_max1 : vLine_max2;
    }
    else if (work1)
    {
        vLine_min = vLine_min1;
        vLine_max = vLine_max1;
    }
    else if (work2)
    {
        vLine_min = vLine_min2;
        vLine_max = vLine_max2;
    }
    else
    {
        vLine_min = 0.0f;
        vLine_max = 0.0f;
    }

    // 计算电压不平衡度
    if (work1 && (vLine_avg1 > 0.00001f))
    {
        volbalance1 = (vLine_max1 - vLine_min1) / vLine_avg1;
        vhas1 = true;
    }
    if (work2 && (vLine_avg2 > 0.00001f))
    {
        volbalance2 = (vLine_max2 - vLine_min2) / vLine_avg2;
        vhas2 = true;
    }

    Uout_Imbalance = (vhas1 && vhas2) ? MIN(volbalance1, volbalance2) :
                     (vhas1 ? volbalance1 :
                     (vhas2 ? volbalance2 : 0.0f));
    ///////////////////////////////////////////////
    // 电流不平衡计算
    // 1号回路
    Iphase_avg1 = (IaPar_rmsf + IbPar_rmsf + IcPar_rmsf) * 0.33f;
    Iphase_min1 = MIN(MIN(IaPar_rmsf, IbPar_rmsf), IcPar_rmsf);
    Iphase_max1 = MAX(MAX(IaPar_rmsf, IbPar_rmsf), IcPar_rmsf);

    // 2号回路
    Iphase_avg2 = (IaOvh_rmsf + IbOvh_rmsf + IcOvh_rmsf) * 0.33f;
    Iphase_min2 = MIN(MIN(IaOvh_rmsf, IbOvh_rmsf), IcOvh_rmsf);
    Iphase_max2 = MAX(MAX(IaOvh_rmsf, IbOvh_rmsf), IcOvh_rmsf);

    if (work1 && work2)
    {
        Iphase_min = (Iphase_min1 < Iphase_min2) ? Iphase_min1 : Iphase_min2;
        Iphase_max = (Iphase_max1 > Iphase_max2) ? Iphase_max1 : Iphase_max2;
    }
    else if (work1)
    {
        Iphase_min = Iphase_min1;
        Iphase_max = Iphase_max1;
    }
    else if (work2)
    {
        Iphase_min = Iphase_min2;
        Iphase_max = Iphase_max2;
    }
    else
    {
        Iphase_min = 0.0f;
        Iphase_max = 0.0f;
    }

    // 计算电流不平衡度
    if (work1 && (Iphase_avg1 > 0.00001f))
    {
        imbalance1 = (Iphase_max1 - Iphase_min1) / Iphase_avg1;
        ihas1 = true;
    }
    if (work2 && (Iphase_avg2 > 0.00001f))
    {
        imbalance2 = (Iphase_max2 - Iphase_min2) / Iphase_avg2;
        ihas2 = true;
    }

    Iout_Imbalance = (ihas1 && ihas2) ? MIN(imbalance1, imbalance2) :
                     (ihas1 ? imbalance1 :
                     (ihas2 ? imbalance2 : 0.0f));
}
/******************************************************************/
static bool adc_started = false;
interrupt void EPWM1_INT_Underflow_isr(void)
{
    int i;
    EPwm1Regs.ETCLR.bit.INT = 1;
    PieCtrlRegs.PIEACK.all = PIEACK_GROUP3;

    if (adc_started && (IO_ADNotBusy == 1))
    {
        Palarell_Extern_ADCScan();
        Inner_ADCScan();
        GetVoltCurr();
        adc_started = false;
    }

    IO_ADCONVSTSTART;
    for(i=0; i<5; i++);
    IO_ADCONVSTSTOP;
    adc_started = true;
}
/******************************************************************/
