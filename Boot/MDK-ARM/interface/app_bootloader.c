#include "app_bootloader.h"
#include "Int_Modbus.h"
#include "main.h"
#include <stdio.h>
#include <string.h>

/* huart1 定义在 main.c 里，这里借用 */
extern UART_HandleTypeDef huart1;

/*==================参数区===================*/
typedef struct
{
    uint32_t magic;       // 有效标志
    uint32_t magic_inv;   // 有效标志反码，防止读出来全是 0/1 也算有效
    uint32_t update;      // 升级标志，0=不升级 1=等待固件 2=固件已收齐
    uint32_t app_crc32;   // 固件 CRC32
    uint32_t app_size;    // 固件大小
}Param_t;

/* 字段顺序必须和 App 的 AppParam_t 一致，两边共用这一块 Flash */
static Param_t g_param;

/*---------------默认值----------------*/
static void param_default(void)
{
    memset(&g_param, 0, sizeof(g_param));

    g_param.magic     = PARAM_MAGIC;
    g_param.magic_inv = ~PARAM_MAGIC;
    g_param.update    = PARAM_UPDATE_NO;
    g_param.app_size  = 0UL;
    g_param.app_crc32 = 0UL;
}

/* 读参数区，返回 0=读到有效数据 1=空白或损坏（已填默认值） */
static uint8_t param_load(void)
{
    const Param_t *p = (const Param_t *)PARAM_ADDR;

    if ((p->magic != PARAM_MAGIC) || (p->magic_inv != ~PARAM_MAGIC))
    {
        printf("[param] blank or broken, use default\r\n");
        param_default();
        return 1;
    }

    memcpy(&g_param, p, sizeof(Param_t));
    return 0;
}

/* 写参数区，返回 0=成功 */
static uint8_t param_save(void)
{
    FLASH_EraseInitTypeDef erase;
    uint32_t page_err = 0UL;
    uint32_t addr;
    const uint16_t *src;
    uint32_t i;

    /* 写入前保证有效标志正确 */
    g_param.magic     = PARAM_MAGIC;
    g_param.magic_inv = ~PARAM_MAGIC;

    HAL_FLASH_Unlock();

    /* 擦除参数页：Flash 只能把 1 写成 0，所以每次写之前先整页擦成 1 */
    erase.TypeErase   = FLASH_TYPEERASE_PAGES;
    erase.Banks       = FLASH_BANK_1;
    erase.PageAddress = PARAM_ADDR;
    erase.NbPages     = 1U;

    if (HAL_FLASHEx_Erase(&erase, &page_err) != HAL_OK)
    {
        HAL_FLASH_Lock();
        printf("[param] erase fail, page=0x%08lX\r\n", (unsigned long)page_err);
        return 1;
    }

    /* 按半字（2 字节）写入 */
    src  = (const uint16_t *)&g_param;
    addr = PARAM_ADDR;

    for (i = 0; i < (uint32_t)(sizeof(Param_t) / 2U); i++)
    {
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, addr, src[i]) != HAL_OK)
        {
            HAL_FLASH_Lock();
            printf("[param] program fail at 0x%08lX\r\n", (unsigned long)addr);
            return 1;
        }
        addr += 2UL;
    }

    HAL_FLASH_Lock();
    return 0;
}

/* 串口打印当前参数 */
static void param_dump(void)
{
    printf("[param] update=%lu size=%lu crc=0x%08lX\r\n",
           (unsigned long)g_param.update,
           (unsigned long)g_param.app_size,
           (unsigned long)g_param.app_crc32);
}

/*==================引导流程===================*/

/* PC13 LED，低电平点亮 */
static void led_on(void)
{
    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_RESET);
}

static void led_off(void)
{
    HAL_GPIO_WritePin(GPIOC, GPIO_PIN_13, GPIO_PIN_SET);
}

/* 上电快闪 3 次（翻转 6 次，每次 100ms），表示当前在 Boot */
static void boot_blink_signature(void)
{
    int i;

    for (i = 0; i < 6; i++)
    {
        HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_13);
        HAL_Delay(100);
    }
}

/* ============ USART1 中断接收 + 环形缓冲 ============ */
#define BOOT_RING_SIZE   512U

static uint8_t           boot_ring[BOOT_RING_SIZE];
static volatile uint16_t boot_ring_head;
static volatile uint16_t boot_ring_tail;
static uint8_t           boot_rx_byte;

/* 每收到一个字节进缓冲，然后继续开下一个字节的接收中断 */
void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    uint16_t next;

    if (huart->Instance == USART1)
    {
        next = (uint16_t)((boot_ring_head + 1U) % BOOT_RING_SIZE);
        if (next != boot_ring_tail)
        {
            boot_ring[boot_ring_head] = boot_rx_byte;
            boot_ring_head = next;
        }
        (void)HAL_UART_Receive_IT(&huart1, &boot_rx_byte, 1);
    }
}

/* 溢出等错误：清标志，重新开接收 */
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART1)
    {
        __HAL_UART_CLEAR_OREFLAG(huart);
        huart->ErrorCode = HAL_UART_ERROR_NONE;
        (void)HAL_UART_Receive_IT(&huart1, &boot_rx_byte, 1);
    }
}

static void boot_uart_start(void)
{
    /* USART1 的引脚和中断已由 CubeMX 生成的初始化完成，这里只开首字节接收 */
    (void)HAL_UART_Receive_IT(&huart1, &boot_rx_byte, 1);
}

static uint8_t boot_ring_pop(uint8_t *out)
{
    if (boot_ring_tail == boot_ring_head)
    {
        return 0;
    }
    *out = boot_ring[boot_ring_tail];
    boot_ring_tail = (uint16_t)((boot_ring_tail + 1U) % BOOT_RING_SIZE);
    return 1;
}

/* 丢弃缓冲里残留的字节 */
static void boot_ring_flush(void)
{
    boot_ring_tail = boot_ring_head;
}

/* 窗口期：亮灯等待上位机，收到任意字节返回 1，超时返回 0 */
static uint8_t boot_wait_host(uint32_t timeout_ms)
{
    uint32_t t0 = HAL_GetTick();

    proto_rx_reset();
    boot_ring_flush();
    led_on();
    printf("waiting host %lu ms ...\r\n", (unsigned long)timeout_ms);

    while ((HAL_GetTick() - t0) < timeout_ms)
    {
        if (boot_ring_head != boot_ring_tail)
        {
            return 1;
        }
    }

    return 0;
}

/* ---------------- 协议处理 ---------------- */

/* 发送一帧 ACK：req_cmd(2) + status(2) + detail(4) */
static void boot_send_ack(uint16_t req_cmd, uint16_t status, uint32_t detail)
{
    uint8_t  out[PROTO_OVERHEAD + 8U];
    uint16_t n;

    n = proto_build_ack(req_cmd, status, detail, out, (uint16_t)sizeof(out));
    if (n > 0U)
    {
        HAL_UART_Transmit(&huart1, out, n, 100U);
    }
}

/* ---------------- Flash 操作（存储区/运行区） ---------------- */

/* 擦除 addr 开始、覆盖 size 字节所需的页，返回 0=成功 */
static uint8_t boot_flash_erase(uint32_t addr, uint32_t size)
{
    FLASH_EraseInitTypeDef erase;
    uint32_t page_err = 0UL;
    uint32_t pages;

    pages = (size + PARAM_SIZE - 1UL) / PARAM_SIZE;
    if (pages == 0UL)
    {
        pages = 1UL;
    }

    erase.TypeErase   = FLASH_TYPEERASE_PAGES;
    erase.Banks       = FLASH_BANK_1;
    erase.PageAddress = addr;
    erase.NbPages     = pages;

    HAL_FLASH_Unlock();
    if (HAL_FLASHEx_Erase(&erase, &page_err) != HAL_OK)
    {
        HAL_FLASH_Lock();
        return 1;
    }
    HAL_FLASH_Lock();
    return 0;
}

/* 按半字写入，len 为奇数时最后一个半字高字节补 0xFF */
static uint8_t boot_flash_write(uint32_t addr, const uint8_t *data, uint32_t len)
{
    uint32_t i;
    uint16_t half;

    HAL_FLASH_Unlock();
    for (i = 0; i < len; i += 2U)
    {
        half = (uint16_t)data[i];
        if ((i + 1U) < len)
        {
            half |= (uint16_t)((uint16_t)data[i + 1U] << 8);
        }
        else
        {
            half |= 0xFF00U;
        }
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, addr + i, (uint64_t)half) != HAL_OK)
        {
            HAL_FLASH_Lock();
            return 1;
        }
    }
    HAL_FLASH_Lock();
    return 0;
}

/* 把存储区的前 size 字节搬到运行区，返回 0=成功 */
static uint8_t boot_copy_to_app(uint32_t size)
{
    uint32_t i;
    const uint16_t *src = (const uint16_t *)STORAGE_ADDR;

    if (boot_flash_erase(APP_ADDR, size) != 0)
    {
        return 1;
    }

    HAL_FLASH_Unlock();
    for (i = 0; i < size; i += 2U)
    {
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD,
                              APP_ADDR + i, (uint64_t)src[i / 2U]) != HAL_OK)
        {
            HAL_FLASH_Lock();
            return 1;
        }
    }
    HAL_FLASH_Lock();
    return 0;
}

/* ---------------- 固件接收状态 ---------------- */
static uint32_t g_fw_size;
static uint32_t g_fw_crc32;
static uint32_t g_fw_recv;
static uint8_t  g_fw_active;

/* 处理一帧 */
static void boot_handle_frame(const proto_frame_t *frame)
{
    uint32_t size;
    uint32_t crc;
    uint32_t offset;
    uint32_t dlen;

    printf("[boot] frame cmd=0x%04X len=%u\r\n", frame->cmd, frame->len);

    switch (frame->cmd)
    {
    case CMD_QUERY:
        boot_send_ack(frame->cmd, ST_OK, g_param.update);
        break;

    case CMD_ENTER:
        g_param.update = PARAM_UPDATE_WAIT;
        (void)param_save();
        printf("[boot] ENTER accepted, update=WAIT saved\r\n");
        boot_send_ack(frame->cmd, ST_OK, 0UL);
        break;

    case CMD_BEGIN:
        /* 负载：size(4) + crc32(4) */
        if (frame->len < 8U)
        {
            boot_send_ack(frame->cmd, ST_PARAM_ERR, 0UL);
            break;
        }
        size = (uint32_t)frame->data[0]
             | ((uint32_t)frame->data[1] << 8)
             | ((uint32_t)frame->data[2] << 16)
             | ((uint32_t)frame->data[3] << 24);
        crc  = (uint32_t)frame->data[4]
             | ((uint32_t)frame->data[5] << 8)
             | ((uint32_t)frame->data[6] << 16)
             | ((uint32_t)frame->data[7] << 24);
        if ((size == 0UL) || (size > APP_SIZE))
        {
            boot_send_ack(frame->cmd, ST_PARAM_ERR, size);
            break;
        }
        /* 擦除存储区，准备收固件 */
        if (boot_flash_erase(STORAGE_ADDR, size) != 0)
        {
            boot_send_ack(frame->cmd, ST_FLASH_ERR, 0UL);
            break;
        }
        g_fw_size   = size;
        g_fw_crc32  = crc;
        g_fw_recv   = 0UL;
        g_fw_active = 1U;
        printf("[boot] BEGIN size=%lu crc=0x%08lX\r\n", (unsigned long)size, (unsigned long)crc);
        boot_send_ack(frame->cmd, ST_OK, size);
        break;

    case CMD_DATA:
        /* 负载：offset(4) + 数据 */
        if (g_fw_active == 0U)
        {
            boot_send_ack(frame->cmd, ST_STATE_ERR, 0UL);
            break;
        }
        if (frame->len <= 4U)
        {
            boot_send_ack(frame->cmd, ST_PARAM_ERR, 0UL);
            break;
        }
        offset = (uint32_t)frame->data[0]
               | ((uint32_t)frame->data[1] << 8)
               | ((uint32_t)frame->data[2] << 16)
               | ((uint32_t)frame->data[3] << 24);
        dlen = (uint32_t)frame->len - 4UL;
        if ((offset > g_fw_size) || (dlen > (g_fw_size - offset)))
        {
            boot_send_ack(frame->cmd, ST_PARAM_ERR, offset);
            break;
        }
        if (boot_flash_write(STORAGE_ADDR + offset, &frame->data[4], dlen) != 0)
        {
            boot_send_ack(frame->cmd, ST_FLASH_ERR, offset);
            break;
        }
        if ((offset + dlen) > g_fw_recv)
        {
            g_fw_recv = offset + dlen;
        }
        boot_send_ack(frame->cmd, ST_OK, offset + dlen);
        break;

    case CMD_END:
        if (g_fw_active == 0U)
        {
            boot_send_ack(frame->cmd, ST_STATE_ERR, 0UL);
            break;
        }
        if (g_fw_recv != g_fw_size)
        {
            boot_send_ack(frame->cmd, ST_PARAM_ERR, g_fw_recv);
            break;
        }
        /* 整包 CRC32 校验 */
        crc = proto_crc32((const uint8_t *)STORAGE_ADDR, g_fw_size);
        if (crc != g_fw_crc32)
        {
            printf("[boot] crc mismatch calc=0x%08lX want=0x%08lX\r\n",
                   (unsigned long)crc, (unsigned long)g_fw_crc32);
            boot_send_ack(frame->cmd, ST_CRC_ERR, crc);
            break;
        }
        /* 校验通过：记下大小和 CRC，标志置 READY，复位后由 Boot 搬运 */
        g_param.app_size  = g_fw_size;
        g_param.app_crc32 = g_fw_crc32;
        g_param.update    = PARAM_UPDATE_READY;
        (void)param_save();
        g_fw_active = 0U;
        printf("[boot] END ok, firmware ready, reset ...\r\n");
        boot_send_ack(frame->cmd, ST_OK, g_fw_size);
        HAL_Delay(100U);
        NVIC_SystemReset();
        break;

    case CMD_RESET:
        boot_send_ack(frame->cmd, ST_OK, 0UL);
        HAL_Delay(100U);
        NVIC_SystemReset();
        break;

    default:
        boot_send_ack(frame->cmd, ST_CMD_ERR, 0UL);
        break;
    }
}

/* 在 Boot 里一直等固件：收帧、处理、应答；期间每 1 秒翻转一次 LED */
static void boot_forever_wait(void)
{
    uint8_t  ch;
    proto_frame_t frame;
    uint32_t last = HAL_GetTick();
    uint32_t last_rx = HAL_GetTick();
    uint8_t  armed;
    int      r;

    armed = (g_param.update == PARAM_UPDATE_WAIT) ? 1U : 0U;

    if (armed)
    {
        printf("[boot] update=1 -> wait firmware, 60s protect\r\n");
    }
    else
    {
        printf("[boot] forever wait\r\n");
    }

    while (1)
    {
        if (boot_ring_pop(&ch))
        {
            last_rx = HAL_GetTick();
            proto_rx_push(ch);

            while ((r = proto_rx_take(&frame)) != 0)
            {
                if (r == 1)
                {
                    boot_handle_frame(&frame);
                }
            }
        }

        /* 升级状态下 60 秒没收到任何帧，清标志跳回 App，防止变砖 */
        if (armed && ((HAL_GetTick() - last_rx) > 60000UL))
        {
            printf("[boot] 60s no frame, clear update flag\r\n");
            g_param.update = PARAM_UPDATE_NO;
            (void)param_save();
            jump_to_app();
        }

        if ((HAL_GetTick() - last) >= 1000U)
        {
            last = HAL_GetTick();
            HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_13);
        }
    }
}

/* ---------------- 对外唯一入口 ---------------- */
void App_bootloader_run(void)
{
    printf("\r\n===== Boot start =====\r\n");
    

    boot_uart_start();          /* 全程开串口中断接收 */

    /* 读参数区；第一次上电是空的，写一份默认值进去 */
    if (param_load() != 0)
    {
        (void)param_save();
    }
    param_dump();

    /* 情况 1：固件已收齐（READY）：校验存储区 -> 搬到运行区 -> 复验 -> 清标志 -> 跳 App */
    if (g_param.update == PARAM_UPDATE_READY)
    {
        printf("[boot] update=READY, check storage\r\n");
        if ((g_param.app_size > 0UL) && (g_param.app_size <= APP_SIZE) &&
            (proto_crc32((const uint8_t *)STORAGE_ADDR, g_param.app_size) == g_param.app_crc32))
        {
            printf("[boot] storage crc ok, copy to app ...\r\n");
            if (boot_copy_to_app(g_param.app_size) == 0)
            {
                if (proto_crc32((const uint8_t *)APP_ADDR, g_param.app_size) == g_param.app_crc32)
                {
                    g_param.update = PARAM_UPDATE_NO;
                    (void)param_save();
                    printf("[boot] copy ok, jump app\r\n");
                    led_off();
                    jump_to_app();
                }
            }
        }
        /* 存储区数据不对，退回等待状态重新收 */
        printf("[boot] storage invalid, wait firmware again\r\n");
        g_param.update = PARAM_UPDATE_WAIT;
        (void)param_save();
        boot_forever_wait();
    }

    /* 情况 2：App 发过 ENTER，停在 Boot 等固件 */
    if (g_param.update == PARAM_UPDATE_WAIT)
    {
        printf("[boot] update flag = 1, stay in boot\r\n");
        boot_forever_wait();
    }

    boot_blink_signature();                 /* 快闪 3 下，表示 Boot 启动 */

    if (boot_wait_host(3000U))              /* 3 秒窗口期，收到任意字节就进升级模式 */
    {
        boot_forever_wait();
    }

    printf("timeout, boot normally\r\n");   /* 窗口期没人理，直接启动 App */
    led_off();
    jump_to_app();

    /* 只有跳转失败才会走到这里 */
    printf("!! no valid app !!\r\n");
    while (1)
    {
        HAL_GPIO_TogglePin(GPIOC, GPIO_PIN_13);
        HAL_Delay(100);
    }
}
