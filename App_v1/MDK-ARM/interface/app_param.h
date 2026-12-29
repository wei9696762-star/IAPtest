#ifndef __APP_PARAM_H
#define __APP_PARAM_H

#include "main.h"

/* 参数区地址和结构与 Boot 的 Param_t 完全一致 */
#define AP_PARAM_ADDR    0x08003000UL
#define AP_PARAM_MAGIC   0x5A5AA5A5UL
#define AP_UPDATE_NO     0UL
#define AP_UPDATE_WAIT   1UL   /* App 通知 Boot 等固件 */
#define AP_UPDATE_READY  2UL   /* 固件已收齐，Boot 复位后搬运 */

typedef struct
{
    uint32_t magic;
    uint32_t magic_inv;
    uint32_t update;
    uint32_t app_crc32;
    uint32_t app_size;
} AppParam_t;

extern AppParam_t g_app_param;

uint8_t App_param_load(void);                                   
uint8_t App_param_save(void);                                   
void    App_param_mark_update(uint32_t app_size, uint32_t crc); 
void    App_param_clear_update(void);                           
void    App_param_dump(void);

#endif 
