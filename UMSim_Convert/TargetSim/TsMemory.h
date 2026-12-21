#ifndef TS_MEMORY_H
#define TS_MEMORY_H

/*
 * TsMemory.h —— 目标机仿真内存（纯 C++，无 Qt）
 *
 * 设计：
 *   · 4 KB 分页稀疏存储：只有写过/预置过的页才占内存；
 *   · **按目标机字节序（大端）**读写：readU16/32/64 与 writeU16/32/64 都走大端；
 *   · 未映射页读 0，并累加 unmappedReads（用于发现"配置地址写错"）；
 *   · 写任意地址都会按需分配页（目标机没有 MMU 保护，仿真也不做）；
 *   · 单线程使用：一个实例一个 Memory，UI 只读快照，不直接读它。
 */

#include <stdint.h>
#include <stddef.h>
#include <map>
#include <vector>

namespace ts
{

class Memory
{
public:
	explicit Memory(uint32_t pageSize = 4096);

	void clear();

	uint8_t readU8(uint32_t addr);
	uint16_t readU16(uint32_t addr);
	uint32_t readU32(uint32_t addr);
	uint64_t readU64(uint32_t addr);

	void writeU8(uint32_t addr, uint8_t v);
	void writeU16(uint32_t addr, uint16_t v);
	void writeU32(uint32_t addr, uint32_t v);
	void writeU64(uint32_t addr, uint64_t v);

	/* 原始字节读写（调用方保证 dst/src 有效）；返回实际处理的字节数。
	   地址空间末尾会截断，不跨 4 GB 回绕。 */
	size_t readBytes(uint32_t addr, uint8_t *dst, size_t len);
	size_t writeBytes(uint32_t addr, const uint8_t *src, size_t len);

	/* TS19g-1：非分配读写（仅访问已映射页；任一字节未映射即返回 false，
	   不建页、不改 m_pages 树结构、不写 m_unmappedReads）。启动期 premapRange
	   完成后页表冻结，可供控制律钩子与调试任务线程无锁并发访问。 */
	bool readMapped(uint32_t addr, uint8_t *dst, size_t len) const;
	bool writeMapped(uint32_t addr, const uint8_t *src, size_t len);

	/* TS19b-3：预建页、不写内容。目标机上变量没有"页分配"这回事，
	   但仿真的 pageForWrite 会在首次写时 new 一块 —— 钩子路径不允许分配，
	   所以上电时按配置把 [addr, addr+width) 整段先建出来（对应 Q-15）。 */
	void premapRange(uint32_t addr, uint32_t width);

	bool isMapped(uint32_t addr) const;

	/* 未映射读的次数（按"缺失页段"计：一次跨两页的读可能 +2） */
	uint32_t unmappedReads() const;
	size_t pageCount() const;
	void resetStats();

private:
	uint8_t *pageForWrite(uint32_t addr);

	uint32_t m_pageSize;
	std::map<uint32_t, std::vector<uint8_t> > m_pages;
	uint32_t m_unmappedReads;
};

} /* namespace ts */

#endif /* TS_MEMORY_H */
