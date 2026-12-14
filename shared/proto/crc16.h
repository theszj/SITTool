/*
 * crc16.h —— CRC-16/CCITT-FALSE（poly 0x1021, init 0xFFFF, 无反射, 无 xorout）
 *
 * 用途：配置块 NvmConfigBlock 与分片 FragHeader 的校验（03 号文 3.1.4 / 3.2.2）。
 * 约束：本文件只依赖 <stdint.h>/<stddef.h>，上位机（Qt）与目标机（sitdbg）共用同一份，
 *       禁止包含任何平台头，禁止动态分配。
 * 参考向量："123456789" -> 0x29B1
 */

#ifndef CRC16_CCITT_H
#define CRC16_CCITT_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define CRC16_CCITT_POLY   0x1021u
#define CRC16_CCITT_INIT   0xFFFFu
#define CRC16_CCITT_XOROUT 0x0000u

/* 一次性计算整块数据的 CRC */
uint16_t crc16_ccitt(const void *data, size_t len);

/* 流式累加单字节：分片/逐字段校验时用，第一次调用传 CRC16_CCITT_INIT */
uint16_t crc16_ccitt_update(uint16_t crc, uint8_t byte);

/* 流式累加整块：返回新的中间值与（不含 xorout），首次调用传 CRC16_CCITT_INIT */
uint16_t crc16_ccitt_update_block(uint16_t crc, const void *data, size_t len);

#ifdef __cplusplus
}
#endif

#endif /* CRC16_CCITT_H */
