#include "Int_Modbus.h"
#include <string.h>

/* 接收缓冲：来一个字节进一个 */
static uint8_t  rx_buf[PROTO_MAX_FRAME];
static uint16_t rx_len;

/* 取出的帧数据副本（因为 rx_buf 会被前移，不能直接指过去） */
static uint8_t  frame_buf[PROTO_MAX_DATA];

/* ---------------- 内部：从缓冲头丢掉 n 个字节 ---------------- */
static void rx_drop(uint16_t n)
{
    if (n >= rx_len)
    {
        rx_len = 0;
        return;
    }
    memmove(rx_buf, rx_buf + n, (size_t)(rx_len - n));
    rx_len = (uint16_t)(rx_len - n);
}

/* ---------------- CRC16-Modbus ---------------- */
uint16_t proto_crc16(const uint8_t *buf, uint16_t len)
{
    uint16_t crc = 0xFFFFU;
    uint16_t i;
    uint8_t  j;

    for (i = 0; i < len; i++)
    {
        crc ^= buf[i];
        for (j = 0; j < 8U; j++)
        {
            if (crc & 0x0001U)
            {
                crc = (uint16_t)((crc >> 1) ^ 0xA001U);
            }
            else
            {
                crc = (uint16_t)(crc >> 1);
            }
        }
    }
    return crc;
}

/* ---------------- CRC32 (poly 0xEDB88320, init/xorout 0xFFFFFFFF) ---------------- */
uint32_t proto_crc32(const uint8_t *buf, uint32_t len)
{
    uint32_t crc = 0xFFFFFFFFUL;
    uint32_t i;
    uint8_t  j;

    for (i = 0; i < len; i++)
    {
        crc ^= buf[i];
        for (j = 0; j < 8U; j++)
        {
            if (crc & 1UL)
            {
                crc = (crc >> 1) ^ 0xEDB88320UL;
            }
            else
            {
                crc >>= 1;
            }
        }
    }
    return crc ^ 0xFFFFFFFFUL;
}

/* ---------------- 组帧 ---------------- */
uint16_t proto_build(uint16_t cmd, const uint8_t *data, uint16_t len,
                     uint8_t *out, uint16_t cap)
{
    uint16_t total = (uint16_t)(PROTO_OVERHEAD + len);
    uint16_t crc;

    if (cap < total)
    {
        return 0;
    }

    out[0] = (uint8_t)(cmd & 0xFFU);
    out[1] = (uint8_t)(cmd >> 8);
    out[2] = (uint8_t)(len & 0xFFU);
    out[3] = (uint8_t)(len >> 8);

    if ((len > 0U) && (data != 0))
    {
        memcpy(&out[4], data, len);
    }

    /* reserve 4 字节填 0 */
    memset(&out[4 + len], 0, 4);

    crc = proto_crc16(out, (uint16_t)(total - 2U));
    out[total - 2U] = (uint8_t)(crc & 0xFFU);
    out[total - 1U] = (uint8_t)(crc >> 8);

    return total;
}

/* ---------------- 组 ACK：req_cmd(2) + status(2) + detail(4) ---------------- */
uint16_t proto_build_ack(uint16_t req_cmd, uint16_t status, uint32_t detail,
                         uint8_t *out, uint16_t cap)
{
    uint8_t payload[8];

    payload[0] = (uint8_t)(req_cmd & 0xFFU);
    payload[1] = (uint8_t)(req_cmd >> 8);
    payload[2] = (uint8_t)(status & 0xFFU);
    payload[3] = (uint8_t)(status >> 8);
    payload[4] = (uint8_t)(detail & 0xFFU);
    payload[5] = (uint8_t)((detail >> 8) & 0xFFU);
    payload[6] = (uint8_t)((detail >> 16) & 0xFFU);
    payload[7] = (uint8_t)((detail >> 24) & 0xFFU);

    return proto_build(CMD_ACK, payload, 8U, out, cap);
}

/* ---------------- 清空接收缓冲 ---------------- */
void proto_rx_reset(void)
{
    rx_len = 0;
}

/* ---------------- 塞入一个字节 ---------------- */
void proto_rx_push(uint8_t byte)
{
    if (rx_len >= PROTO_MAX_FRAME)
    {
        rx_drop(1);         /* 满了就丢最老的，保证永远能向前走 */
    }
    rx_buf[rx_len++] = byte;
}

/* ---------------- 尝试从缓冲头解出一帧 ---------------- */
/* 返回  1 = 拿到一帧（已从缓冲移除）
 *       0 = 数据不够，继续收
 *      -1 = 这一帧非法，已丢掉 1 个字节重新找起点
 */
int proto_rx_take(proto_frame_t *frame)
{
    uint16_t n;
    uint16_t need;
    uint16_t crc_calc;
    uint16_t crc_recv;
    uint16_t r;

    if (frame == 0)
    {
        return 0;
    }

    if (rx_len < PROTO_OVERHEAD)
    {
        return 0;
    }

    /* 先看长度字段合不合法 */
    n = (uint16_t)(rx_buf[2] | ((uint16_t)rx_buf[3] << 8));
    if (n > PROTO_MAX_DATA)
    {
        rx_drop(1);
        return -1;
    }

    need = (uint16_t)(PROTO_OVERHEAD + n);
    if (rx_len < need)
    {
        return 0;               /* 还没收完 */
    }

    /* 校验 CRC */
    crc_calc = proto_crc16(rx_buf, (uint16_t)(need - 2U));
    crc_recv = (uint16_t)(rx_buf[need - 2U] | ((uint16_t)rx_buf[need - 1U] << 8));

    if (crc_calc != crc_recv)
    {
        rx_drop(1);             /* 校验失败，丢 1 字节，下轮重新对齐 */
        return -1;
    }

    /* 填结构体 */
    frame->cmd = (uint16_t)(rx_buf[0] | ((uint16_t)rx_buf[1] << 8));
    frame->len = n;

    r = (uint16_t)(4U + n);     /* reserve 在数据后面 */
    frame->reserve = (uint32_t)rx_buf[r]
                   | ((uint32_t)rx_buf[r + 1U] << 8)
                   | ((uint32_t)rx_buf[r + 2U] << 16)
                   | ((uint32_t)rx_buf[r + 3U] << 24);

    if (n > 0U)
    {
        memcpy(frame_buf, &rx_buf[4], n);
    }
    frame->data = frame_buf;

    rx_drop(need);
    return 1;
}
