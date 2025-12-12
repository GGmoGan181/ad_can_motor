/*****************************************************************************
*
* @file xcanps_motor_control.c
*
* 通过CAN接口控制HO3507电机，支持绝对位置和增量位置模式切换
* 以及速度控制等功能
*
* **运行前请务必在外部连接 CAN0 和电机控制器**

 波特率修改为 1 Mbps
添加电机控制功能

******************************************************************************/

/***************************** Include Files *********************************/

#include "xcanps.h"
#include "xparameters.h"
#include "xil_printf.h"
#include "sleep.h"
#include "string.h"

/************************** Constant Definitions *****************************/

#define CAN0_DEVICE_ID	XPAR_XCANPS_0_DEVICE_ID

#define XCANPS_MAX_FRAME_SIZE_IN_WORDS (XCANPS_MAX_FRAME_SIZE / sizeof(u32))
#define FRAME_DATA_LENGTH 		8  /* Frame Data field length */





/*
 * 1 Mbps @ 100MHz Clock
 */
#define TEST_BTR_SYNCJUMPWIDTH		1
#define TEST_BTR_SECOND_TIMESEGMENT	2
#define TEST_BTR_FIRST_TIMESEGMENT	5
#define TEST_BRPR_BAUD_PRESCALAR	9

/* 电机控制相关 */
#define MOTOR_CONTROL_ID            0x001  // 标准帧ID
#define MOTOR_CONTROL_EXTENDED_ID   0x00000001

/* 电机控制命令 */
static const u8 MOTOR_STOP_CMD[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFD};
static const u8 MOTOR_TORQUE_CTRL_CMD[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xF9};
static const u8 MOTOR_VELOCITY_CTRL_CMD[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFA};
static const u8 MOTOR_POSITION_CTRL_CMD[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFB};
static const u8 MOTOR_SET_ZERO_CMD[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFE};
static const u8 MOTOR_START_CMD[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFC};

/* 模式切换扩展帧命令 */
static const u8 INCREMENTAL_MODE_CMD[8] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
static const u8 NORMAL_MODE_CMD[8] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};



int CanInitial(u16 DeviceId, XCanPs *CanPtr);
static int SendStandardFrame(XCanPs *InstancePtr, u32 motor_id, u8* data);  // 添加 static
static int SendExtendedFrame(XCanPs *InstancePtr, u32 motor_id, u8* data);  // 添加 static
static int RecvFrame(XCanPs *InstancePtr);
int MotorControlTest(XCanPs *CanInstPtr);
void CanSendProcess(void);
void CanReceiveData_6(void);
void CanReceiveData_8(void);
/************************** Variable Definitions *****************************/

// 电机控制数据缓冲区 (整合)
uint8_t g_transmit_message[8];  // 发送数据 (8字节)
uint8_t g_receive_message[8];   // 接收数据 (8字节)

// 电机状态变量
int32_t motor_position;
int16_t motor_velocity;
int16_t motor_current;

// 电机控制参数 (全局)
uint16_t s_p_int = 0x8000;   // 位置 (0x8000 = 0点)
uint16_t s_v_int = 0x95D;    // 速度 (0x900-0x800)/0x800*满量程
uint16_t s_Kp_int = 0x019;   // Kp (0x800 = 50%)
uint16_t s_Kd_int = 0x014;   // Kd (0x800 = 50%)
uint16_t s_c_int = 0xC00;    // 力矩 (0x900-0x800)/0x800*满量程

static u32 TxFrame[4];
static u32 RxFrame[4];
static XCanPs Can0;

//u32 std_frame[4];
//u32 ext_frame[4];
/****************************************************************************/
/**
*
* main 函数
*
*****************************************************************************/

int main()
{
	int Status;

	xil_printf("--- Zynq CAN 电机控制测试 (波特率: 1 Mbps) ---\r\n");
	xil_printf("--- 请确保已在外部连接 CAN0 和电机控制器 ---\r\n\r\n");

	/*
	 * 初始化 CAN0.
	 */
	Status = CanInitial(CAN0_DEVICE_ID, &Can0);
	if (Status != XST_SUCCESS) {
		xil_printf("CAN0 初始化失败\r\n");
		return XST_FAILURE;
	}
	xil_printf("CAN0 初始化成功 (波特率: 1 Mbps)\r\n");

	///////////////////
	xil_printf("\r\n--- 开始电机控制配置... ---\r\n");

	SendStandardFrame(&Can0,MOTOR_CONTROL_ID,MOTOR_SET_ZERO_CMD);
	Status = MotorControlTest(&Can0);
	if (Status != XST_SUCCESS) {
		xil_printf("电机控制配置失败\r\n");
		return XST_FAILURE;
	}

	xil_printf("配置完成\r\n");
	////////////////
    while(1)
    {
    		Status = SendStandardFrame(&Can0,MOTOR_CONTROL_ID,MOTOR_START_CMD);
    		if (Status != XST_SUCCESS) {
    			xil_printf("接收失败\r\n");
    			return Status;
    		}
    		sleep(1);

        RecvFrame(&Can0);
		CanReceiveData_8();
		xil_printf("接收到位置: 0x%08X\r\n", motor_position);
    }
	return XST_SUCCESS;


}

/*****************************************************************************/
/**
*
* CanInitial: 初始化CAN控制器
*
******************************************************************************/
int CanInitial(u16 DeviceId, XCanPs *CanPtr)
{
	int Status;
	XCanPs *CanInstPtr = CanPtr ;
	XCanPs_Config *ConfigPtr;

	/*
	 * Initialize the Can device.
	 */
	ConfigPtr = XCanPs_LookupConfig(DeviceId);
	if (CanInstPtr == NULL) {
		return XST_FAILURE;
	}
	Status = XCanPs_CfgInitialize(CanInstPtr,
			ConfigPtr,
			ConfigPtr->BaseAddr);
	if (Status != XST_SUCCESS) {
		return XST_FAILURE;
	}



	/*
	 * Run self-test on the device
	 */
	Status = XCanPs_SelfTest(CanInstPtr);
	if (Status != XST_SUCCESS) {
		return XST_FAILURE;
	}

	/*
	 * 进入配置模式，以设置波特率
	 */
	XCanPs_EnterMode(CanInstPtr, XCANPS_MODE_CONFIG);
	while(XCanPs_GetMode(CanInstPtr) != XCANPS_MODE_CONFIG);

	/*
	 * 设置波特率 (BRPR 和 BTR)
	 */
	XCanPs_SetBaudRatePrescaler(CanInstPtr, TEST_BRPR_BAUD_PRESCALAR);
	XCanPs_SetBitTiming(CanInstPtr, TEST_BTR_SYNCJUMPWIDTH,
			TEST_BTR_SECOND_TIMESEGMENT,
			TEST_BTR_FIRST_TIMESEGMENT);

	/*
	 * 进入正常模式
	 */
	XCanPs_EnterMode(CanInstPtr, XCANPS_MODE_NORMAL);
	while(XCanPs_GetMode(CanInstPtr) != XCANPS_MODE_NORMAL);

	return Status;
}

/*****************************************************************************/
/**
*
* MotorControlTest: 执行电机控制测试序列
*
******************************************************************************/
int MotorControlTest(XCanPs *CanInstPtr)
{
	int Status;
	u64 motor_cmd;
	u64 speed_cmd;
	/* 1. 切换到速度力矩控制模式 */
	xil_printf("1. 切换到速度力矩控制模式...\r\n");

	motor_cmd = MOTOR_VELOCITY_CTRL_CMD;
	Status = SendStandardFrame(CanInstPtr,MOTOR_CONTROL_ID,motor_cmd);
	if (Status != XST_SUCCESS) {
		xil_printf("切换速度力矩控制模式失败\r\n");
		return Status;
	}
	sleep(1);

	/* 等待并显示应答 */
	RecvFrame(CanInstPtr);

	/* 2. 切换到增量位置控制模式 */
	xil_printf("2. 切换到增量位置控制模式...\r\n");
	Status = SendExtendedFrame(CanInstPtr,MOTOR_CONTROL_EXTENDED_ID, INCREMENTAL_MODE_CMD);
	if (Status != XST_SUCCESS) {
		xil_printf("切换增量位置控制模式失败\r\n");
		return Status;
	}
	sleep(1);

	/* 等待并显示应答 */
	RecvFrame(CanInstPtr);

	/* 3. 设置电机速度并启动 */
	xil_printf("3. 设置电机速度并启动...\r\n");
	CanSendProcess();
	speed_cmd =g_transmit_message;
	Status = SendStandardFrame(CanInstPtr,MOTOR_CONTROL_ID,speed_cmd);
	if (Status != XST_SUCCESS) {
		xil_printf("设置速度命令失败\r\n");
		return Status;
	}
	sleep(1);

	/* 等待并显示应答 */
	RecvFrame(CanInstPtr);

	/* 4. 启动电机 */
	xil_printf("4. 启动电机...\r\n");


	Status = SendStandardFrame(CanInstPtr,MOTOR_CONTROL_ID,MOTOR_START_CMD);
	if (Status != XST_SUCCESS) {
		xil_printf("启动电机失败\r\n");
		return Status;
	}
	sleep(1);

	/* 等待并显示应答 */
	RecvFrame(CanInstPtr);
	////////////////////////////////////////////////////////////////////////////////
//	sleep(100);

//	xil_printf("5. 停止电机...\r\n");
//
//
//	Status = SendStandardFrame(CanInstPtr,MOTOR_CONTROL_ID,MOTOR_STOP_CMD);
//		if (Status != XST_SUCCESS) {
//			xil_printf("停止电机失败\r\n");
//			return Status;
//		}
//		sleep(1);
//		/* 等待并显示应答 */
//	RecvFrame(CanInstPtr);
////////////////////////////////////////////////////////////////////////////////////////////
	return XST_SUCCESS;
}

/*****************************************************************************/
/**
*
* SendStandardFrame: 发送标准CAN帧
*
******************************************************************************/
void CanSendProcess(void)
{
	// 打包电机控制参数 (16位值压缩到8字节)
	g_transmit_message[0] = s_p_int >> 8;      // 位置高8位
	g_transmit_message[1] = s_p_int & 0xFF;     // 位置低8位
	g_transmit_message[2] = s_v_int >> 4;       // 速度高4位
	g_transmit_message[3] = ((s_v_int & 0xF) << 4) + (s_Kp_int >> 8); // 速度低4位 + Kp高4位
	g_transmit_message[4] = s_Kp_int & 0xFF;    // Kp低8位
	g_transmit_message[5] = s_Kd_int >> 4;      // Kd高4位
	g_transmit_message[6] = ((s_Kd_int & 0xF) << 4) + (s_c_int >> 8); // Kd低4位 + 力矩高4位
	g_transmit_message[7] = s_c_int & 0xFF;     // 力矩低8位

	// 发送标准帧 (ID: 0x18)
//	SendStandardFrame(&Can0,MOTOR_CONTROL_ID,g_transmit_message);
}

/*************************************************************************
* CanReceiveData: 接收并解析电机状态 (整合后的数据解析)
******************************************************************************/
void CanReceiveData_6(void)
{
	// 位置 = 第1字节高8位 + 第2字节低8位 (16位无符号)
	motor_position = (g_receive_message[1] << 8) + g_receive_message[2];

	// 速度 = (第3字节全部 + 第4字节高4位) - 2048 (12位有符号)
	motor_velocity = (int16_t)(((g_receive_message[3] & 0xFF) << 4)
						  + ((g_receive_message[4] & 0xF0) >> 4)) - 2048;

	// 电流 = (第4字节低4位 + 第5字节) - 2048 (12位有符号)
	motor_current = (int16_t)(((g_receive_message[4] & 0x0F) << 8)
						  + g_receive_message[5]) - 2048;
}

void CanReceiveData_8(void)
{
	// 位置 =  (16位无符号)
	int16_t position_low;
	int16_t position_high;

	position_low = (g_receive_message[1] << 8) | g_receive_message[2];
	position_high= (g_receive_message[6] << 8) | g_receive_message[7];
	motor_position = (position_high << 16) | position_low;

	// 速度 = (第3字节全部 + 第4字节高4位) - 2048 (12位有符号)
	motor_velocity = (int16_t)(((g_receive_message[3] & 0xFF) << 4)
						  + ((g_receive_message[4] & 0xF0) >> 4)) - 2048;

	// 电流 = (第4字节低4位 + 第5字节) - 2048 (12位有符号)
	motor_current = (int16_t)(((g_receive_message[4] & 0x0F) << 8)
						  + g_receive_message[5]) - 2048;
}
/*****************************************************************************/
/**
*
* SendStandardFrame: 发送标准CAN帧 (保留)
*
******************************************************************************/
/*****************************************************************************/
/**
*
* SendStandardFrame: 发送标准CAN帧 (新规则)
* 帧格式: t00180000800000000800
* 其中: t0018 -> t(帧类型)001(电机ID)8(数据长度)
*       0000800000000800 -> 8字节数据
*
******************************************************************************/
static int SendStandardFrame(XCanPs *InstancePtr, u32 motor_id, u8* data)
{
	u8 *FramePtr;
	int Index;
	int Status;

	/*
	 * 创建 ID 和 DLC 寄存器值
	 * 标准帧ID计算: motor_id (3位十六进制) + 数据长度(1位十六进制)
	 * 例如: motor_id=0x001, 数据长度=0x8 -> 完整ID=0x0018
	 */
	u32 can_id = motor_id ;

	TxFrame[0] = (u32)XCanPs_CreateIdValue(can_id, 0, 0, 0, 0);
	TxFrame[1] = (u32)XCanPs_CreateDlcValue((u32)FRAME_DATA_LENGTH);
	/*
	 * 填充数据场 (8字节)
	 */

	FramePtr = (u8 *)(&TxFrame[2]);
		for (Index = 0; Index < FRAME_DATA_LENGTH; Index++) {
			*FramePtr++ = (u8)data[Index];
		}

//		xil_printf("发送数据IDR： %08X ", TxFrame[0]);
//		xil_printf("发送数据DLC： %08X ", TxFrame[1]);
//		xil_printf("发送数据3-0位： %08X ", TxFrame[2]);
//		xil_printf("发送数据7-4位： %08X ", TxFrame[3]);
		xil_printf("\r\n");
	/*
	 * 等待 TX FIFO 为空
	 */
	while (XCanPs_IsTxFifoFull(InstancePtr) == TRUE);

	/*
	 * 发送帧
	 */
	Status = XCanPs_Send(InstancePtr, TxFrame);
	/* 打印发送的数据 */
	xil_printf("发送标准帧 - 电机ID: 0x%03X, 数据: ", motor_id);
	for (Index = 0; Index < 8; Index++) {
		xil_printf("%02X ", data[Index]);
	}
	xil_printf("\r\n");
	return Status;
}

/*****************************************************************************/
/**
*
* SendExtendedFrame: 发送扩展CAN帧 (新规则)
* 帧格式: T0000000180000000000000000
* 其中: T000000018 -> T(帧类型)00000001(电机ID)8(数据长度)
*       0000000000000000 -> 8字节数据
*
******************************************************************************/
static int SendExtendedFrame(XCanPs *InstancePtr, u32 motor_id, u8* data)
{
	u8 *FramePtr;
	int Index;
	int Status;

	/*
	 * 创建扩展ID和DLC寄存器值
	 * 扩展帧ID计算: motor_id (8位十六进制) + 数据长度(1位十六进制)
	 * 例如: motor_id=0x00000001, 数据长度=0x8 -> 完整ID=0x000000018
	 * IDE位设置为1表示扩展帧
	 */
	u32 extended_can_id = motor_id; // 将电机ID左移4位，或上数据长度8

	TxFrame[0] = (u32)XCanPs_CreateIdValue((extended_can_id >> 18) & 0x7FF, 1, 1, extended_can_id & 0x3FFFF , 0);
	TxFrame[1] = (u32)XCanPs_CreateDlcValue((u32)FRAME_DATA_LENGTH);

	/*
	 * 填充数据场 (8字节数据
	 */

	FramePtr = (u8 *)(&TxFrame[2]);
			for (Index = 0; Index < FRAME_DATA_LENGTH; Index++) {
				*FramePtr++ = (u8)data[Index];
			}
	/*
	 * 等待 TX FIFO 为空
	 */
	while (XCanPs_IsTxFifoFull(InstancePtr) == TRUE);

	xil_printf("发送扩展帧数据IDR： %08X ", TxFrame[0]);
	xil_printf("发送扩展帧数据DLC： %08X ", TxFrame[1]);
	xil_printf("发送扩展帧数据3-0位： %08X ", TxFrame[2]);
	xil_printf("发送扩展帧数据7-4位： %08X ", TxFrame[3]);
	xil_printf("\r\n");
	/*
	 * 发送帧
	 */
	Status = XCanPs_Send(InstancePtr, TxFrame);

	/* 打印发送的数据 */
	xil_printf("发送扩展帧 - 电机ID: 0x%08X, 数据: ", motor_id);
	for (Index = 0; Index < 8; Index++) {
			xil_printf("%02X ", data[Index]);
	}
	xil_printf("\r\n");

	return Status;
}
static int RecvFrame(XCanPs *InstancePtr)
{
	u8 *FramePtr;
	int Status;
	int Index;
	u32 timeout = 1000000; // 超时计数器

	/*
	 * 等待直到 RX FIFO 不为空 (带超时)
	 */
	while (XCanPs_IsRxEmpty(InstancePtr) == TRUE) {
		timeout--;
		if (timeout == 0) {
			xil_printf("接收超时\r\n");
			return XST_FAILURE;
		}
	}

	/*
	 * 接收帧
	 */
	Status = XCanPs_Recv(InstancePtr, RxFrame);
	if (Status == XST_SUCCESS) {

		/*
		 * 解析并打印接收到的帧
		 */
		u32 id_reg = RxFrame[0];
		u32 dlc_reg = RxFrame[1];

		// 检查是否是扩展帧
		int is_extended = (id_reg & XCANPS_IDR_IDE_MASK) >> XCANPS_IDR_IDE_SHIFT;

		if (is_extended) {
			// 扩展帧ID
			u32 extended_id = (id_reg & XCANPS_IDR_ID2_MASK) >> XCANPS_IDR_ID2_SHIFT;
			xil_printf("接收到扩展帧 - ID: 0x%08X\r\n", extended_id);
		} else {
			// 标准帧ID
			u32 standard_id = (id_reg & XCANPS_IDR_ID1_MASK) >> XCANPS_IDR_ID1_SHIFT;
			xil_printf("接收到标准帧 - ID: 0x%03X\r\n", standard_id);
		}

		// 解析并打印 DLC
		u8 dlc = (dlc_reg & XCANPS_DLCR_DLC_MASK) >> XCANPS_DLCR_DLC_SHIFT;
		xil_printf("  DLC: %d\r\n", dlc);

		// 解析并打印数据
		xil_printf("  Data: ");
		FramePtr = (u8 *)(&RxFrame[2]);
		for (Index = 0; Index < dlc; Index++) {
			xil_printf("%02X ", FramePtr[Index]);
		}
		xil_printf("\r\n\r\n");

		// 将接收数据存入全局缓冲区
		memcpy(g_receive_message, FramePtr, 8);
	}

	return Status;
}
