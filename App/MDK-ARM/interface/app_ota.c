#include "app_ota.h"
#include "app_espwifi.h"
#include "app_param.h"
#include "app_Modbus.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>

extern UART_HandleTypeDef huart1;

/* ===================== USART1 中断接收 + 环形缓冲 ===================== */
#define APP_RING_SIZE   256U

static uint8_t           app_ring[APP_RING_SIZE];
static volatile uint16_t app_ring_head;
static volatile uint16_t app_ring_tail;
static uint8_t           app_rx_byte;

/* USART1：字节进环形缓冲并继续开接收；USART2：转给 ESP 驱动处理 */
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    uint16_t next;

    if (huart->Instance == USART1)
    {
        next = (uint16_t)((app_ring_head + 1U) % APP_RING_SIZE);
        if (next != app_ring_tail)
        {
            app_ring[app_ring_head] = app_rx_byte;
            app_ring_head = next;
        }
        (void)HAL_UART_Receive_IT(&huart1, &app_rx_byte, 1);
    }
    else if (huart->Instance == USART2)
    {
        App_esp_rx_isr();
    }
}

void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART1)
    {
        __HAL_UART_CLEAR_OREFLAG(huart);
        huart->ErrorCode = HAL_UART_ERROR_NONE;
        (void)HAL_UART_Receive_IT(&huart1, &app_rx_byte, 1);
    }
    else if (huart->Instance == USART2)
    {
        App_esp_err_isr();
    }
}

static uint8_t app_ring_pop(uint8_t *out)
{
    if (app_ring_tail == app_ring_head)
    {
        return 0;
    }
    *out = app_ring[app_ring_tail];
    app_ring_tail = (uint16_t)((app_ring_tail + 1U) % APP_RING_SIZE);
    return 1;
}

/* ===================== 发送 ===================== */
static void app_send_ack(uint16_t req_cmd, uint16_t status, uint32_t detail)
{
    uint8_t  out[PROTO_OVERHEAD + 8U];
    uint16_t n;

    n = proto_build_ack(req_cmd, status, detail, out, (uint16_t)sizeof(out));
    if (n > 0U)
    {
        taskENTER_CRITICAL();
        HAL_UART_Transmit(&huart1, out, n, 1000U);
        taskEXIT_CRITICAL();
    }
}

/* ===================== 协议处理 ===================== */
static void app_handle_frame(const proto_frame_t *frame)
{
    switch (frame->cmd)
    {
    case CMD_QUERY:
        app_send_ack(frame->cmd, ST_OK, 0UL);
        break;

    case CMD_ENTER:
        /* 先回 ACK，再把升级标志写进参数区，最后复位进 Boot */
        App_param_load();
        App_param_mark_update(g_app_param.app_size, g_app_param.app_crc32);
        app_send_ack(frame->cmd, ST_OK, 0UL);
        vTaskDelay(pdMS_TO_TICKS(100));
        NVIC_SystemReset();
        break;

    default:
        app_send_ack(frame->cmd, ST_CMD_ERR, 0UL);
        break;
    }
}

/* ===================== 任务 ===================== */
static void TaskA(void *arg)
{
    uint32_t cnt = 0;

    (void)arg;
    for (;;)
    {
        cnt++;
        taskENTER_CRITICAL();
        printf("[TaskA] \xB5\xDA%lu\xB4\xCE\xB4\xF2\xD3\xA1\r\n", (unsigned long)cnt);
        taskEXIT_CRITICAL();
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}


static void TaskB(void *arg)
{
    uint32_t cnt = 0;

    (void)arg;
    for (;;)
    {
        cnt++;
        taskENTER_CRITICAL();
        printf("[TaskB] \xB5\xDA%lu\xB4\xCE\xB4\xF2\xD3\xA1\r\n", (unsigned long)cnt);
        taskEXIT_CRITICAL();
        vTaskDelay(pdMS_TO_TICKS(1300));
    }
}


/* 从环形缓冲取字节拼帧，解出一帧就交给协议处理 */
static void RecvTask(void *arg)
{
    uint8_t ch;
    proto_frame_t frame;
    int r;

    (void)arg;
    for (;;)
    {
        if (app_ring_pop(&ch))
        {
            proto_rx_push(ch);
            while ((r = proto_rx_take(&frame)) != 0)
            {
                if (r == 1)
                {
                    app_handle_frame(&frame);
                }
            }
        }
        else
        {
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }
}

void App_ota_init(void)
{
    (void)HAL_UART_Receive_IT(&huart1, &app_rx_byte, 1);

    App_esp_init();
    App_esp_start();

    xTaskCreate(TaskA, "TaskA", 256, 0, 2, 0);
    xTaskCreate(TaskB, "TaskB", 256, 0, 2, 0);
    xTaskCreate(RecvTask, "Recv", 256, 0, 3, 0);

    vTaskStartScheduler();
}
