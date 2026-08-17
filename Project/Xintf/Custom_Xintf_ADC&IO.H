#define FPGAWTIOSTS1	*(unsigned  int *)0x4010
#define FPGAWTSELTEMP	*(unsigned  int *)0x4011
#define FPGAWTIOSTS2	*(unsigned  int *)0x4012
#define FPGAWTIOSTS3	*(unsigned  int *)0x4013

#define FPGARDIOSTS1	*(unsigned  int *)0x4004
#define FPGARDIOSTS2	*(unsigned  int *)0x4006 //ext1 0-10
#define FPGARDIOSTS3	*(unsigned  int *)0x4001 //ext2 0-15
#define FPGARDIOSTS4	*(unsigned  int *)0x4002 //ext2 16-31
#define FPGARDIOSTS5	*(unsigned  int *)0x4003 //ext2 32-35
#define FPGARDSWVER1	*(unsigned  int *)0x4008
#define FPGARDFREQ_1    *(unsigned  int *)0x4009
#define FPGARDCLKCNTL_1 *(unsigned  int *)0x400A
#define FPGARDCLKCNTH_1 *(unsigned  int *)0x400B
#define AD1				*(unsigned  int *)0x400C
#define AD2				*(unsigned  int *)0x400D
#define FPGARDFREQ_2    *(unsigned  int *)0x4020
#define FPGARDCLKCNTL_2 *(unsigned  int *)0x4021
#define FPGARDCLKCNTH_2 *(unsigned  int *)0x4022
/************************************/
extern void InitXintf(void);
extern void IO_Scan(void);
//#pragma CODE_SECTION(Palarell_Extern_ADCScan, "ramfuncs");
extern void Palarell_Extern_ADCScan(void);
extern void Zone7_Init(void);
extern void MotorFreq_1_FpgaScan(void);
extern void MotorFreq_2_FpgaScan(void);
/*************************************/




