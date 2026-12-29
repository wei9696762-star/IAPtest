#ifndef __APP_BOOTLOADER_H
#define __APP_BOOTLOADER_H

#include "main.h"
#include "Int_bootloader.h"
#include <stdio.h>
#include <string.h>
#include "stm32f1xx_hal_flash.h"
#include "stm32f1xx_hal_flash_ex.h"

#define BOOT_FW_VERSION   0x00010000UL   /* v1.0.0 */
#define PARAM_MAGIC       0x5A5AA5A5UL   /* 参数区有效标志 */
#define PARAM_UPDATE_NO   0UL            /* 不升级 */
#define PARAM_UPDATE_YES  1UL            /* 需要升级 */

/* Boot 主流程入口 */
void App_bootloader_run(void);

#endif
