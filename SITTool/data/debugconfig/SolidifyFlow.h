#pragma once

/*
	SolidifyFlow —— 软件固化四段式（S12）

	对应 00d S12 / 03 表 8（Word 5.2.2.3）：
	  负载 = 总字节数(4B) + 偏移量(4B) + 数据长度(4B, ≤1024) + 数据段(N)，**大端**
	  外层复用 0x33AA 命令帧（已带 当前包号 / 总包数 / 目标地址）

	流程四段（可追溯）：
	  ① 空间查询（0x10 地址查询 + 0x11 空间信息）→ 拿候选地址与可用容量
	  ② 预检（容量 / 片数 / 地址合法性）
	  ③ 分片写入（0x09，逐片停等）
	  ④ 校验回执（整轮结束判据）

	纯逻辑层：无 Qt、无 Q_OBJECT，可 g++ 独立测试。

	**关于 0x10/0x11**：回复字段构成**待飞控方给出**（03 §3.9）。本类只定义"请求侧"与
	"拿到字段后怎么用"，**不猜测回复字节布局**。解析函数留空并由上层标注"格式待确认"。
*/

#include <stdint.h>
#include <stddef.h>
#include <string>
#include <vector>

class SolidifyFlow
{
public:
	/* ---- 四阶段 ---- */
	enum Stage
	{
		StageIdle = 0,		// 未开始
		StageSpaceQuery,	// ① 空间查询
		StagePrecheck,		// ② 预检
		StageWriting,		// ③ 分片写入
		StageVerify,		// ④ 校验回执
		StageDone,			// 完成
		StageFailed			// 失败
	};

	/* 单次固化单片的固定上限（03 表 8：数据长度 ≤ 1024） */
	static const uint32_t kMaxDataPerFrag = 1024;
	/* 负载头长度：总字节数(4) + 偏移量(4) + 数据长度(4) */
	static const uint32_t kPayloadHeaderLen = 12;

	/* ---- 表 8 负载构造 ---- */
	/* 返回 kPayloadHeaderLen + dataLen 字节；参数非法（dataLen > 1024 或 data 为空且 dataLen>0）返回空 */
	static std::vector<uint8_t> buildPayload(uint32_t totalBytes, uint32_t offset,
	                                         const uint8_t *data, uint32_t dataLen);

	/* 只构造 12 B 头（无数据段），供"预检/空片"类报文使用 */
	static std::vector<uint8_t> buildHeader(uint32_t totalBytes, uint32_t offset, uint32_t dataLen);

	/* ---- 分片规划 ---- */
	/* 总片数；totalBytes==0 时返回 0 */
	static uint32_t fragmentCount(uint32_t totalBytes);
	/* 第 idx 片在完整映像中的字节偏移（idx 从 0 起） */
	static uint32_t fragmentOffset(uint32_t fragIdx);
	/* 第 idx 片的有效数据长度（末片可能不足 1024） */
	static uint32_t fragmentDataLen(uint32_t fragIdx, uint32_t totalBytes);

	/* ---- 预检（②） ---- */
	struct PrecheckResult
	{
		bool ok = false;
		std::string reason;		// 失败原因（UTF-8，给界面直接显示）
		uint32_t totalBytes = 0;
		uint32_t fragmentCount = 0;
	};

	/* capacityBytes：目标可用空间（来自 0x11；**格式未定**时传 0 → 跳过容量检查）
	   address：目标起始地址（0 视为未选定，直接判失败） */
	static PrecheckResult precheck(uint32_t totalBytes, uint32_t capacityBytes, uint32_t address);

	/* ---- 阶段名（日志用，UTF-8 中文） ---- */
	static const char *stageName(Stage s);
	/* 阶段序号 1..4（Idle/Done/Failed 返回 0） */
	static int stageOrdinal(Stage s);
};
