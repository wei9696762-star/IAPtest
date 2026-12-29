#include "Int_bootloader.h"
#include <stdio.h>

typedef void (*pFunc)(void);

/* ============ 跳转到运行区 ============ */
void jump_to_app(void)
{
    uint32_t sp = *(volatile uint32_t *)(APP_ADDR);       /* App 向量表第 0 项：栈顶地址 */
    uint32_t pc = *(volatile uint32_t *)(APP_ADDR + 4);   /* 第 1 项：Reset_Handler 地址 */

    /* 校验 1：栈顶必须落在 RAM 里 */
    if ((sp & 0x2FFE0000) != 0x20000000)
    {
        printf("jump fail: bad sp 0x%08lX\r\n", (unsigned long)sp);
        return;
    }

    /* 校验 2：复位向量必须落在运行区 */
    if (pc < APP_ADDR || pc > (APP_ADDR + APP_SIZE))
    {
        printf("jump fail: bad pc 0x%08lX\r\n", (unsigned long)pc);
        return;
    }

    printf("jump to app 0x%08lX ...\r\n", (unsigned long)APP_ADDR);

    /* 关掉 Boot 用过的 USART1 中断和串口，避免带进 App 里乱触发 */
    NVIC_DisableIRQ(USART1_IRQn);
    NVIC_ClearPendingIRQ(USART1_IRQn);
    USART1->CR1 = 0;
    USART1->CR2 = 0;
    USART1->CR3 = 0;
    (void)USART1->SR;
    (void)USART1->DR;

    /* 关总中断、停 SysTick */
    __disable_irq();
    SysTick->CTRL = 0;
    SysTick->LOAD = 0;
    SysTick->VAL  = 0;

    /* 设置 App 的栈顶和中断向量表，然后跳到 App 的复位中断 */
    __set_MSP(sp);
    SCB->VTOR = APP_ADDR;

    ((pFunc)pc)();          /* 这一行之后不会返回 */
}
