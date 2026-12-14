#ifndef TS_NVM_H
#define TS_NVM_H

/*
 * TsNvm.h —— A/B 双槽文件存储（TS05，纯 C++，无 Qt）
 *
 * 布局（00 号文 D6 / §3 目录树）：
 *   <dir>/nvm_a.bin   槽 A：完整配置块（12 B 头 + 负载 + 2 B CRC）
 *   <dir>/nvm_b.bin   槽 B
 *   <dir>/active.txt  生效指针（slot / seq / crc），**重启后才被 TS06 读取**
 *   <dir>/boot.seq    上电序号（TS06 用，本步不碰）
 *
 * 提交顺序（少一步就会出现"写坏了但上位机以为成功"）：
 *   写**另一槽** → 回读逐字节比对 → 写 active.txt（临时文件 + 改名）。
 * active.txt 不动 = 掉电后仍用旧配置，这是"落盘 ≠ 生效"的落点。
 *
 * 半写开关（setAbortAfterBytes）只给 TS16 故障注入用：>=0 时槽文件只写
 * 这么多字节就中止，模拟写盘中途掉电；默认 -1 = 关闭。
 */

#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

#include "TsTypes.h"

namespace ts
{

class Nvm
{
public:
	Nvm();

	/* 建目录（可多级）并读 active.txt；active.txt 不存在视为首次上电，不算失败 */
	Result open(const std::string &dir, std::string &err);

	void setAbortAfterBytes(int n) { m_abortAfter = n; }

	char activeSlot() const { return m_activeSlot; }		/* 'a'/'b'，无有效指针时为 0 */
	uint32_t activeSeq() const { return m_activeSeq; }
	uint16_t activeCrc() const { return m_activeCrc; }

	/* 写另一槽 + 回读 + 提交 active；任一步失败都返回 ErrIo 且 active 不动 */
	Result commit(const uint8_t *blob, size_t len, uint32_t seq, uint16_t crc,
				  std::string &err);

	/* 整槽读回（TS06 启动读用；TS05 用于回读校验） */
	Result readSlot(char slot, std::vector<uint8_t> &out, std::string &err) const;
	bool slotExists(char slot) const;

	/* TS19b-3：sitdbg 核心用的两个原语。
	   writeSlotRaw 按槽号原样写，不附加头、不回读、不动 active ——
	   核心自己拥有 16 B 槽头，也自己做回读比对（nvm.c:213-226）；
	   这个槽文件对核心只是字节容器。
	   eraseSlot 删一个槽文件；不存在不算错。 */
	Result writeSlotRaw(char slot, const uint8_t *data, size_t len, std::string &err);
	Result eraseSlot(char slot, std::string &err);

	/* 清 NVM：删三个文件（不存在不算错），并清掉内存里的 active 指针 */
	Result clearAll(std::string &err);

	/* boot.seq：每次上电 +1（TS06）。文件缺失视为 0。 */
	Result loadBootSeq(uint32_t &seq, std::string &err) const;
	Result bumpBootSeq(uint32_t &seq, std::string &err);

	std::string dir() const { return m_dir; }
	std::string slotPath(char slot) const;
	std::string activePath() const;
	std::string bootPath() const;
	char otherSlot() const;

private:
	Result writeSlot(char slot, const uint8_t *data, size_t len, std::string &err);
	Result writeActive(char slot, uint32_t seq, uint16_t crc, std::string &err);
	void parseActive();

	std::string m_dir;
	char m_activeSlot;		/* 0 = 无 */
	uint32_t m_activeSeq;
	uint16_t m_activeCrc;
	int m_abortAfter;
};

} /* namespace ts */

#endif /* TS_NVM_H */
