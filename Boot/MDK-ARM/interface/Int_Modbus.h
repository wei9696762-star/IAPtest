#ifndef __INT_MODBUS_H
#define __INT_MODBUS_H

#include "main.h"

/* ===================== 帧格式参数 ===================== */
/* 帧结构：cmd(2) + len(2) + data(len) + reserve(4) + crc16(2)，全部小端 */
#define PROTO_MAX_DATA     256U                          /* 单帧最大数据 */
#define PROTO_OVERHEAD     10U                           /* cmd2 + len2 + reserve4 + crc2 */
#define PROTO_MAX_FRAME    (PROTO_OVERHEAD + PROTO_MAX_DATA)

/* ===================== 命令字 ===================== */
#define CMD_QUERY    0x0001U    /* 查询状态 */
#define CMD_ENTER    0x0002U    /* 请求进入升级 */
#define CMD_BEGIN    0x0003U    /* 开始传输：size + crc32 + version */
#define CMD_DATA     0x0004U    /* 数据分片：offset + size + bytes */
#define CMD_END      0x0005U    /* 传输结束 */
#define CMD_RESET    0x0006U    /* 请求复位 */
#define CMD_ACK      0x8000U    /* 下位机应答 */

/* ===================== 状态码 ===================== */
#define ST_OK        0U         /* 成功 */
#define ST_CRC_ERR   1U         /* CRC32 校验错 */
#define ST_CMD_ERR   2U         /* 未知命令 */
#define ST_PARAM_ERR 3U         /* 参数错误（长度、偏移、大小不对） */
#define ST_FLASH_ERR 4U         /* Flash 擦写失败 */
#define ST_STATE_ERR 5U         /* 状态不对（没收到 BEGIN 就发 DATA/END） */

/* ===================== 帧结构 ===================== */
typedef struct
{
    uint16_t cmd;
    uint16_t len;
    uint32_t reserve;
    uint8_t *data;      /* 指向 proto 内部缓冲，下一帧到来就失效 */
} proto_frame_t;

/* ===================== 接口 ===================== */
uint16_t proto_crc16(const uint8_t *buf, uint16_t len);
uint32_t proto_crc32(const uint8_t *buf, uint32_t len);
uint16_t proto_build(uint16_t cmd, const uint8_t *data, uint16_t len,
                     uint8_t *out, uint16_t cap);
uint16_t proto_build_ack(uint16_t req_cmd, uint16_t status, uint32_t detail,
                         uint8_t *out, uint16_t cap);

void     proto_rx_reset(void);
void     proto_rx_push(uint8_t byte);
int      proto_rx_take(proto_frame_t *frame);   /* 1=拿到帧  0=不够  -1=丢了一字节 */

#endif 
