#ifndef __APP_ESPWIFI_H
#define __APP_ESPWIFI_H

#include "main.h"


#define ESP_WIFI_SSID      "Yangon"      /* 手机热点  */
#define ESP_WIFI_PASS      "123456708"          /* 密码 */
#define ESP_SERVER_IP      "10.59.249.241"    /* 上位机(PC)的 IP */
#define ESP_SERVER_PORT    8081                /* 上位机 TCP 服务端口 */



void App_esp_init(void);      
void App_esp_start(void);    
void App_esp_rx_isr(void);    
void App_esp_err_isr(void);   

#endif 


