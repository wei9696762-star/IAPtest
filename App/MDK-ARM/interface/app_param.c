#include "app_param.h"
#include <stdio.h>
#include <string.h>

AppParam_t g_app_param;

/* 填默认值：标志写有效，升级标志清 0 */
static void App_param_default(void)
{
    memset(&g_app_param, 0, sizeof(g_app_param));

    g_app_param.magic     = AP_PARAM_MAGIC;
    g_app_param.magic_inv = ~AP_PARAM_MAGIC;
    g_app_param.update    = AP_UPDATE_NO;
    g_app_param.app_crc32 = 0UL;
    g_app_param.app_size  = 0UL;
}

/* 从参数区读出来，返回 0=有效 1=空白或损坏 */
uint8_t App_param_load(void)
{
    const AppParam_t *p = (const AppParam_t *)AP_PARAM_ADDR;

    if ((p->magic != AP_PARAM_MAGIC) || (p->magic_inv != ~AP_PARAM_MAGIC))
    {
        App_param_default();
        return 1;
    }

    memcpy(&g_app_param, p, sizeof(AppParam_t));
    return 0;
}

/* 写参数区：擦整页后按半字写入，返回 0=成功 */
uint8_t App_param_save(void)
{
    FLASH_EraseInitTypeDef erase;
    uint32_t page_err = 0UL;
    uint32_t addr;
    const uint16_t *src;
    uint32_t i;

    g_app_param.magic     = AP_PARAM_MAGIC;
    g_app_param.magic_inv = ~AP_PARAM_MAGIC;

    HAL_FLASH_Unlock();

    erase.TypeErase   = FLASH_TYPEERASE_PAGES;
    erase.Banks       = FLASH_BANK_1;
    erase.PageAddress = AP_PARAM_ADDR;
    erase.NbPages     = 1U;

    if (HAL_FLASHEx_Erase(&erase, &page_err) != HAL_OK)
    {
        HAL_FLASH_Lock();
        return 1;
    }

    src  = (const uint16_t *)&g_app_param;
    addr = AP_PARAM_ADDR;

    for (i = 0; i < (uint32_t)(sizeof(AppParam_t) / 2U); i++)
    {
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD, addr, src[i]) != HAL_OK)
        {
            HAL_FLASH_Lock();
            return 1;
        }
        addr += 2UL;
    }

    HAL_FLASH_Lock();
    return 0;
}

/* 通知 Boot：下次重启进 Boot 等固件 */
void App_param_mark_update(uint32_t app_size, uint32_t crc)
{
    g_app_param.update    = AP_UPDATE_WAIT;
    g_app_param.app_size  = app_size;
    g_app_param.app_crc32 = crc;

    (void)App_param_save();
}

/* 取消升级标志 */
void App_param_clear_update(void)
{
    g_app_param.update = AP_UPDATE_NO;

    (void)App_param_save();
}

/* 串口打印当前参数 */
void App_param_dump(void)
{
    printf("[AppParam] update=%lu size=%lu crc=0x%08lX\r\n",
           (unsigned long)g_app_param.update,
           (unsigned long)g_app_param.app_size,
           (unsigned long)g_app_param.app_crc32);
}
