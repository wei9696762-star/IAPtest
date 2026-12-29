#include "app_espwifi.h"
#include "app_ota.h"
#include "FreeRTOS.h"
#include "task.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

extern UART_HandleTypeDef huart2;

/* ===================== 接收环形缓冲 ===================== */
#define ESP_RING_SIZE   256U

static uint8_t           esp_ring[ESP_RING_SIZE];
static volatile uint16_t esp_ring_head;
static volatile uint16_t esp_ring_tail;
static uint8_t           esp_rx_byte;

static uint8_t esp_ring_pop(uint8_t *out)
{
    if (esp_ring_tail == esp_ring_head)
    {
        return 0;
    }
    *out = esp_ring[esp_ring_tail];
    esp_ring_tail = (uint16_t)((esp_ring_tail + 1U) % ESP_RING_SIZE);
    return 1;
}

/* USART2 收到一个字节：进环形缓冲，然后继续开接收 */
void App_esp_rx_isr(void)
{
    uint16_t next = (uint16_t)((esp_ring_head + 1U) % ESP_RING_SIZE);

    if (next != esp_ring_tail)
    {
        esp_ring[esp_ring_head] = esp_rx_byte;
        esp_ring_head = next;
    }
    (void)HAL_UART_Receive_IT(&huart2, &esp_rx_byte, 1);
}

/* 串口出错（溢出等）：清标志重新开接收 */
void App_esp_err_isr(void)
{
    __HAL_UART_CLEAR_OREFLAG(&huart2);
    huart2.ErrorCode = HAL_UART_ERROR_NONE;
    (void)HAL_UART_Receive_IT(&huart2, &esp_rx_byte, 1);
}

/* ===================== AT 指令收发 ===================== */
static void esp_tx(const char *s)
{
    taskENTER_CRITICAL();
    HAL_UART_Transmit(&huart2, (uint8_t *)s, (uint16_t)strlen(s), 1000U);
    taskEXIT_CRITICAL();
}

/* 在接收流里找 expect 字符串，超时前找到返回 1 */
static int esp_wait(const char *expect, uint32_t timeout_ms)
{
    uint32_t t0 = xTaskGetTickCount();
    char buf[256];
    int  len = 0;
    uint8_t ch;

    buf[0] = '\0';

    while ((xTaskGetTickCount() - t0) < pdMS_TO_TICKS(timeout_ms))
    {
        while (esp_ring_pop(&ch))
        {
            if (len < (int)sizeof(buf) - 1)
            {
                buf[len++] = (char)ch;
                buf[len] = '\0';
            }
            else
            {
                /* 缓冲满了，丢掉前面 64 字节腾地方 */
                memmove(buf, buf + 64, sizeof(buf) - 1 - 64);
                len -= 64;
            }
        }
        if (strstr(buf, expect) != 0)
        {
            return 1;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    return 0;
}

/* 发一条 AT 指令并等期望的回复 */
static int esp_cmd(const char *cmd, const char *expect, uint32_t timeout_ms)
{
    esp_tx(cmd);
    return esp_wait(expect, timeout_ms);
}

/* 通过 AT+CIPSEND 发一包 TCP 数据，返回 0=成功 */
static int esp_send(const char *data, int len)
{
    char cmd[32];

    snprintf(cmd, sizeof(cmd), "AT+CIPSEND=%d\r\n", len);
    esp_tx(cmd);
    if (!esp_wait(">", 1500)) return 1;

    taskENTER_CRITICAL();
    HAL_UART_Transmit(&huart2, (uint8_t *)data, (uint16_t)len, 1000U);
    taskEXIT_CRITICAL();

    return esp_wait("SEND OK", 2000) ? 0 : 2;
}

/* ===================== 连接路由器 + TCP 服务器 ===================== */
static int esp_connect(void)
{
    char cmd[96];

    printf("[esp] AT ...\r\n");
    if (!esp_cmd("AT\r\n", "OK", 1000)) return 1;

    esp_cmd("ATE0\r\n", "OK", 1000);                           /* 关回显 */
    if (!esp_cmd("AT+CWMODE=1\r\n", "OK", 1000)) return 2;     /* Station 模式 */

    printf("[esp] join %s ...\r\n", ESP_WIFI_SSID);
    if (!esp_cmd("AT+CWJAP=\"" ESP_WIFI_SSID "\",\"" ESP_WIFI_PASS "\"\r\n", "OK", 20000)) return 3;

    if (!esp_cmd("AT+CIPMUX=0\r\n", "OK", 1000)) return 4;     /* 单连接 */

    printf("[esp] tcp %s:%d ...\r\n", ESP_SERVER_IP, ESP_SERVER_PORT);
    snprintf(cmd, sizeof(cmd), "AT+CIPSTART=\"TCP\",\"%s\",%d\r\n", ESP_SERVER_IP, ESP_SERVER_PORT);
    esp_tx(cmd);
    if (!esp_wait("OK", 8000)) return 5;

    printf("[esp] tcp connected\r\n");
    return 0;
}

/* ===================== TCP 数据收发 ===================== */
/* 收到一包 TCP 数据后按内容回复 */
static void esp_handle_payload(char *s)
{
    printf("[esp] recv: %s\r\n", s);

    if (strstr(s, "PING") != 0)
    {
        (void)esp_send("PONG\r\n", 6);
    }
    else if (strstr(s, "QUERY") != 0)
    {
        char r[64];
        int n = snprintf(r, sizeof(r), "APP %s OK\r\n", APP_VERSION_STR);
        (void)esp_send(r, n);
    }
    else
    {
        (void)esp_send("OK\r\n", 4);
    }
}

/* 连上以后一直跑：解析 +IPD,<len>:<数据>，每 5 秒发一次心跳 */
static void esp_chat(void)
{
    char     line[512];
    int      len = 0;
    uint32_t last = xTaskGetTickCount();
    uint8_t  ch;

    line[0] = '\0';
    (void)esp_send("APP HELLO\r\n", 11);

    for (;;)
    {
        while (esp_ring_pop(&ch))
        {
            if (len < (int)sizeof(line) - 1)
            {
                line[len++] = (char)ch;
                line[len] = '\0';
            }
            else
            {
                len = 0;
                line[0] = '\0';
            }
        }

        /* 从 line 里找 +IPD,<len>:<payload>，一包一包处理 */
        for (;;)
        {
            char *p = strstr(line, "+IPD,");
            char *colon;
            int   n, pre, have;

            if (!p)
            {
                if (len > 60)      /* 没找到包头就只留尾部 60 字节，避免把半个包截断 */
                {
                    memmove(line, line + len - 60, 60);
                    len = 60;
                    line[len] = '\0';
                }
                break;
            }
            colon = strchr(p, ':');
            if (!colon) break;

            n = atoi(p + 5);
            pre = (int)(colon + 1 - line);
            have = len - pre;
            if (have < n) break;   /* 数据还没收全，等下次 */

            {
                char payload[128];
                int  copy = (n < (int)sizeof(payload) - 1) ? n : (int)sizeof(payload) - 1;
                memcpy(payload, colon + 1, (size_t)copy);
                payload[copy] = '\0';
                esp_handle_payload(payload);
            }

            /* 处理完把这包从 line 里删掉 */
            memmove(line, line + pre + n, (size_t)(len - pre - n));
            len = len - pre - n;
            line[len] = '\0';
        }

        if ((xTaskGetTickCount() - last) >= pdMS_TO_TICKS(5000))
        {
            last = xTaskGetTickCount();
            (void)esp_send("APP ALIVE\r\n", 11);
        }

        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

/* ESP 任务：连接失败每 3 秒重试，连上后进收发循环 */
static void EspTask(void *arg)
{
    (void)arg;

    for (;;)
    {
        if (esp_connect() == 0)
        {
            esp_chat();          /* 连上后一直在这里收发 */
        }
        printf("[esp] not ready, retry in 3s\r\n");
        vTaskDelay(pdMS_TO_TICKS(3000));
    }
}

/* ===================== 初始化 ===================== */
void App_esp_init(void)
{
    (void)HAL_UART_Receive_IT(&huart2, &esp_rx_byte, 1);
}

void App_esp_start(void)
{
    xTaskCreate(EspTask, "Esp", 512, 0, 1, 0);
}
