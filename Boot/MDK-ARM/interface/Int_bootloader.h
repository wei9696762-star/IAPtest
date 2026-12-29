#ifndef __INT_BOOTLOADER_H
#define __INT_BOOTLOADER_H

#include "main.h"

/* Flash 分区（芯片 STM32F103C8T6，总共 64KB） */
#define BOOT_ADDR        0x08000000UL   /* Boot 区    12KB */
#define BOOT_SIZE        0x00003000UL

#define PARAM_ADDR       0x08003000UL   /* 参数区      1KB */
#define PARAM_SIZE       0x00000400UL

#define APP_ADDR         0x08003400UL   /* 运行区     23KB */
#define APP_SIZE         0x00005C00UL

#define STORAGE_ADDR     0x08009000UL   /* 存储区     28KB */
#define STORAGE_SIZE     0x00007000UL

#define PARAM_MAGIC      0x5A5AA5A5UL   /* 参数区有效标志 */
#define PARAM_UPDATE_NO    0UL          /* 不升级 */
#define PARAM_UPDATE_WAIT  1UL          /* 等待上位机传固件 */
#define PARAM_UPDATE_READY 2UL          /* 固件已收齐，待搬运 */

void jump_to_app(void);

#endif
