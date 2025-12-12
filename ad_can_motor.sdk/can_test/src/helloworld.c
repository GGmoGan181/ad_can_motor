#include <stdio.h>
#include "platform.h"
#include "xil_printf.h"
#include "xcanps.h"
#include "xparameters.h"
#include "sleep.h"

// CAN控制器实例
static XCanPs CanInst;

// 电机参数
#define MOTOR_ID 0x01        // 电机CAN ID
#define HOST_ID 0x64         // 主机ID = 100 (0x64)
#define MOTOR_MAX_SPEED 58.639f
#define MOTOR_MAX_CURRENT 4.0f

// CAN帧数据结构
typedef struct {
    u8 data[8];
} CanFrame;

// 电机状态结构
typedef struct {
    int32_t position;    // 位置（度）
    float speed;         // 速度（rad/s）
    float current;       // 电流（A）
    u8 temperature;      // 温度
    u8 motor_id;        // 电机ID
} MotorStatus;

// CAN初始化
int init_can() {
    int Status;
    XCanPs_Config *Config;

    Config = XCanPs_LookupConfig(XPAR_XCANPS_0_DEVICE_ID);
    if (Config == NULL) {
        return XST_FAILURE;
    }

    Status = XCanPs_CfgInitialize(&CanInst, Config, Config->BaseAddr);
    if (Status != XST_SUCCESS) {
        return XST_FAILURE;
    }

    // 配置CAN波特率1Mbps
    Status = XCanPs_SetBaudRatePrescaler(&CanInst, 12);
    if (Status != XST_SUCCESS) {
        return XST_FAILURE;
    }

    Status = XCanPs_SetBitTiming(&CanInst, 6, 1);
    if (Status != XST_SUCCESS) {
        return XST_FAILURE;
    }

    // 启动CAN控制器
    Status = XCanPs_EnterMode(&CanInst, XCANPS_MODE_NORMAL);
    if (Status != XST_SUCCESS) {
        return XST_FAILURE;
    }

    return XST_SUCCESS;
}

// 发送CAN帧
int send_can_frame(u32 id, CanFrame *frame) {
    XCanPs_Frame can_frame;
    int Status;

    can_frame.Identifier = id;
    can_frame.DataLength = 8;
    can_frame.RemoteTransmitRequest = 0;
    can_frame.FrameFormat = XCANPS_FORMAT_STANDARD;

    for (int i = 0; i < 8; i++) {
        can_frame.Data[i] = frame->data[i];
    }

    Status = XCanPs_Send(&CanInst, &can_frame);
    if (Status != XST_SUCCESS) {
        printf("CAN发送失败: %d\r\n", Status);
        return XST_FAILURE;
    }

    return XST_SUCCESS;
}

// 接收CAN帧（带超时）
int receive_can_frame_timeout(u32 *id, CanFrame *frame, u32 timeout_us) {
    XCanPs_Frame can_frame;
    int Status;
    u32 wait_time = 0;

    while (wait_time < timeout_us) {
        if (XCanPs_IsRxData(&CanInst)) {
            Status = XCanPs_Recv(&CanInst, &can_frame);
            if (Status != XST_SUCCESS) {
                return XST_FAILURE;
            }

            *id = can_frame.Identifier;
            for (int i = 0; i < 8; i++) {
                frame->data[i] = can_frame.Data[i];
            }

            return XST_SUCCESS;
        }
        usleep(1000);  // 等待1ms
        wait_time += 1000;
    }

    return XST_NO_DATA;
}

// 发送特殊指令帧
void send_special_command(u8 command) {
    CanFrame frame;

    // 填充特殊指令帧: 0xFFFFFFFFFFFFFF + command
    for (int i = 0; i < 7; i++) {
        frame.data[i] = 0xFF;
    }
    frame.data[7] = command;

    if (send_can_frame(MOTOR_ID, &frame) == XST_SUCCESS) {
        printf("发送特殊指令: 0x%02X\r\n", command);
    } else {
        printf("发送特殊指令失败: 0x%02X\r\n", command);
    }
}

// 切换到增量位置控制模式
void switch_to_incremental_mode() {
    CanFrame frame;

    // 扩展帧: 0x0000000000000000
    for (int i = 0; i < 8; i++) {
        frame.data[i] = 0x00;
    }

    if (send_can_frame(MOTOR_ID, &frame) == XST_SUCCESS) {
        printf("切换到增量位置控制模式\r\n");
    } else {
        printf("切换增量模式失败\r\n");
    }
}

// 打开电机自动上传
void enable_auto_upload() {
    CanFrame frame;

    // 扩展帧设置自动上传
    frame.data[0] = 0x00;  // 第一字节固定0x00
    frame.data[1] = 0x05;  // 命令类型：自动上传控制
    frame.data[2] = 0x01;  // 0x01打开自动上传
    frame.data[3] = 0x00;
    frame.data[4] = 0x00;
    frame.data[5] = 0x00;
    frame.data[6] = 0x00;
    frame.data[7] = 0x00;

    if (send_can_frame(MOTOR_ID, &frame) == XST_SUCCESS) {
        printf("打开电机自动上传\r\n");
    } else {
        printf("打开自动上传失败\r\n");
    }
}

// 设置电机速度和电流PI参数
void set_motor_pi_parameters() {
    CanFrame frame;

    printf("设置电机PI参数...\r\n");

    // 设置速度环KP = 1.0
    frame.data[0] = 0x00;
    frame.data[1] = 0x01;  // speed_kp
    frame.data[2] = 0x3F;  // IEEE754 1.0: 3F800000
    frame.data[3] = 0x80;
    frame.data[4] = 0x00;
    frame.data[5] = 0x00;
    frame.data[6] = 0x00;
    frame.data[7] = 0x00;
    send_can_frame(MOTOR_ID, &frame);
    usleep(50000);

    // 设置速度环KI = 1.0
    frame.data[1] = 0x02;  // speed_ki
    send_can_frame(MOTOR_ID, &frame);
    usleep(50000);

    // 设置电流环KP = 1.0
    frame.data[1] = 0x03;  // current_kp
    send_can_frame(MOTOR_ID, &frame);
    usleep(50000);

    // 设置电流环KI = 1.0
    frame.data[1] = 0x04;  // current_ki
    send_can_frame(MOTOR_ID, &frame);
    usleep(50000);

    printf("电机PI参数设置完成\r\n");
}

// 计算位置命令值（增量模式）
u16 calculate_position_command(float angle_degrees) {
    float position_ratio = angle_degrees / 360.0f;
    u16 position_code = (u16)(position_ratio * 32768.0f + 32768.0f);
    return position_code;
}

// 计算速度命令值
u16 calculate_speed_command(float speed_rad_s) {
    float speed_ratio = speed_rad_s / MOTOR_MAX_SPEED;
    u16 speed_code = (u16)(speed_ratio * 2048.0f + 2048.0f);
    return speed_code;
}

// 计算电流命令值
u16 calculate_current_command(float current_a) {
    float current_ratio = current_a / MOTOR_MAX_CURRENT;
    u16 current_code = (u16)(current_ratio * 2048.0f + 2048.0f);
    return current_code;
}

// 发送增量位置控制命令
void send_incremental_position_command(float position_deg, float max_speed, float max_current, u8 kp, u8 kd) {
    CanFrame frame;
    u16 pos_cmd = calculate_position_command(position_deg);
    u16 spd_cmd = calculate_speed_command(max_speed);
    u16 cur_cmd = calculate_current_command(max_current);

    // 按照协议格式填充数据帧
    frame.data[0] = (pos_cmd >> 8) & 0xFF;  // 位置命令高8位
    frame.data[1] = pos_cmd & 0xFF;         // 位置命令低8位
    frame.data[2] = (spd_cmd >> 8) & 0xFF;  // 速度命令高8位
    frame.data[3] = ((spd_cmd & 0x0F) << 4) | ((kp >> 8) & 0x0F); // 速度低4位 + 位置增益高4位
    frame.data[4] = kp & 0xFF;              // 位置增益低8位
    frame.data[5] = (kd >> 4) & 0xFF;       // 位置阻尼高8位
    frame.data[6] = ((kd & 0x0F) << 4) | ((cur_cmd >> 8) & 0x0F); // 位置阻尼低4位 + 力矩命令高4位
    frame.data[7] = cur_cmd & 0xFF;         // 力矩命令低8位

    if (send_can_frame(MOTOR_ID, &frame) == XST_SUCCESS) {
        printf("发送位置命令: 角度=%+6.1f°, 速度=%5.1frad/s, 电流=%4.1fA\r\n",
               position_deg, max_speed, max_current);
    }
}

// 解析电机应答帧（扩展模式8字节）
MotorStatus parse_motor_response(CanFrame *frame) {
    MotorStatus status;

    // 解析32位位置数据: Byte6[31-24] + Byte7[23-16] + Byte1[15-8] + Byte2[7-0]
    u32 position_raw = ((u32)frame->data[6] << 24) | ((u32)frame->data[7] << 16) |
                      ((u32)frame->data[1] << 8) | frame->data[2];

    // 将位置转换为有符号数
    int32_t signed_position = (int32_t)position_raw;

    // 计算单圈位置（度）
    int32_t single_turn = signed_position % 1048576;
    float position_degrees = single_turn * 360.0f / 1048576.0f;
    status.position = (int32_t)position_degrees;

    // 解析速度（12位）: Byte3[高4位] + Byte4[低8位]
    u16 speed_raw = ((frame->data[3] & 0xF0) << 4) | frame->data[4];
    status.speed = ((float)((int16_t)speed_raw - 2048) / 2048.0f) * MOTOR_MAX_SPEED;

    // 解析电流（12位）: Byte3[低4位] + Byte5[低8位]
    u16 current_raw = ((frame->data[3] & 0x0F) << 8) | frame->data[5];
    status.current = ((float)((int16_t)current_raw - 2048) / 2048.0f) * MOTOR_MAX_CURRENT;

    // 解析其他状态
    status.motor_id = frame->data[0];  // Byte0是电机ID
    status.temperature = 25;  // 简化处理

    return status;
}

// 显示电机状态
void display_motor_status(MotorStatus *status, int sequence) {
    printf("[%03d] 电机ID: 0x%02X, 位置: %+6d°, 速度: %+6.2frad/s, 电流: %+5.2fA\r\n",
           sequence, status->motor_id, status->position, status->speed, status->current);
}

// 等待并显示电机状态数据
void monitor_motor_status(int duration_sec) {
    CanFrame rx_frame;
    u32 rx_id;
    MotorStatus status;
    int received_count = 0;

    printf("开始接收电机状态数据 (%d秒)...\r\n", duration_sec);

    for (int i = 0; i < duration_sec * 10; i++) {
        if (receive_can_frame_timeout(&rx_id, &rx_frame, 100000) == XST_SUCCESS) {
            status = parse_motor_response(&rx_frame);
            display_motor_status(&status, ++received_count);
        } else {
            printf("[%03d] 等待数据...\r\n", i+1);
        }
        usleep(100000);  // 等待100ms
    }

    printf("数据接收完成: 共收到%d帧数据\r\n", received_count);
}

// 绝对位置定位演示
void absolute_position_control() {
    printf("\r\n=== 绝对位置定位演示 ===\r\n");

    // 1. 切换到速度力矩控制模式
    printf("1. 切换到速度力矩控制模式\r\n");
    send_special_command(0xFA);
    usleep(200000);

    // 2. 切换到增量位置控制模式
    printf("2. 切换到增量位置控制模式\r\n");
    switch_to_incremental_mode();
    usleep(200000);

    // 3. 打开电机自动上传
    printf("3. 打开电机自动上传\r\n");
    enable_auto_upload();
    usleep(200000);

    // 4. 设置电机PI参数
    printf("4. 设置电机PI参数\r\n");
    set_motor_pi_parameters();
    usleep(200000);

    // 运动到不同绝对位置
    float target_positions[] = {0.0f, 90.0f, 180.0f, 270.0f, 0.0f};
    int num_positions = sizeof(target_positions) / sizeof(target_positions[0]);

    for (int i = 0; i < num_positions; i++) {
        printf("\r\n--- 运动到绝对位置: %.0f度 ---\r\n", target_positions[i]);

        // 发送位置命令
        send_incremental_position_command(target_positions[i], 10.0f, 2.0f, 25, 20);
        usleep(100000);

        // 启动电机
        printf("5. 启动电机\r\n");
        send_special_command(0xFC);

        // 监控电机状态
        monitor_motor_status(3);

        // 停止电机
        send_special_command(0xFD);
        usleep(200000);
    }
}

// 增量位置连续多圈旋转演示
void incremental_multiturn_control() {
    printf("\r\n=== 增量位置连续多圈旋转演示 ===\r\n");

    // 1. 切换到速度力矩控制模式
    printf("1. 切换到速度力矩控制模式\r\n");
    send_special_command(0xFA);
    usleep(200000);

    // 2. 切换到增量位置控制模式
    printf("2. 切换到增量位置控制模式\r\n");
    switch_to_incremental_mode();
    usleep(200000);

    // 3. 打开电机自动上传
    printf("3. 打开电机自动上传\r\n");
    enable_auto_upload();
    usleep(200000);

    // 4. 设置电机PI参数
    printf("4. 设置电机PI参数\r\n");
    set_motor_pi_parameters();
    usleep(200000);

    // 连续多圈旋转
    printf("\r--- 开始连续多圈旋转 ---\r\n");

    for (int turn = 1; turn <= 5; turn++) {
        printf("\r\n第%d圈 - 正向旋转360度\r\n", turn);

        // 发送正向旋转命令
        send_incremental_position_command(360.0f, 15.0f, 2.5f, 30, 25);
        usleep(100000);

        // 启动电机
        printf("5. 启动电机\r\n");
        send_special_command(0xFC);

        // 监控电机状态
        monitor_motor_status(2);

        printf("第%d圈 - 反向旋转360度\r\n", turn);

        // 发送反向旋转命令
        send_incremental_position_command(-360.0f, 15.0f, 2.5f, 30, 25);
        usleep(100000);

        // 启动电机
        printf("5. 启动电机\r\n");
        send_special_command(0xFC);

        // 监控电机状态
        monitor_motor_status(2);
    }

    // 最终停止
    send_special_command(0xFD);
}

// 主控制逻辑
int main() {
    init_platform();

    printf("===============================================\r\n");
    printf("AX7Z020开发板 HO3507电机CAN控制程序\r\n");
    printf("电机ID: 0x%02X, 主机ID: 0x%02X\r\n", MOTOR_ID, HOST_ID);
    printf("===============================================\r\n");

    // 初始化CAN
    if (init_can() != XST_SUCCESS) {
        printf("CAN初始化失败!\r\n");
        return -1;
    }
    printf("CAN初始化成功 (1Mbps)\r\n");

    // 执行绝对位置定位
    absolute_position_control();

    // 执行增量位置多圈旋转
    incremental_multiturn_control();

    printf("\r\n===============================================\r\n");
    printf("电机控制演示完成\r\n");
    printf("===============================================\r\n");

    cleanup_platform();
    return 0;
}
