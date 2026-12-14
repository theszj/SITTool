#pragma once

/*
	RunParams —— 上位机运行参数（阈值类）

	为什么要有这个文件：
		S07 把三类异常判定（下发分片超时 / 整包回执超时 / 回传中断）接进了运行路径，
		但判据写死在代码常量里（200 ms / 2000 ms / 3000 ms）。现场链路与实验室不同，
		每次调整都要改代码重编。00d 的 A-5 要求"走可配常量，不写死在判断处"，
		本模块就是那三个常量的落地处。

	设计约定：
	1) **纯 C++**（只用 stdint / string / vector），不依赖 Qt，可 g++ 独立编译与单元测试，
	   与 DcVarMapper、MiniXml 一致。
	2) **不碰文件**：调用方用 QFile 读成 std::string 再喂 rpParse。
	   路径编码问题留在 Qt 侧，本模块只关心值。
	3) **默认值与历史常量逐字一致**（200 / 2000 / 3000）：
	   配置缺失或解析失败时行为不变 —— 不能让"引入配置"变成"改变行为"。
	4) rpCurrent() 是进程级当前值：启动时读一次，运行中只读。改文件要重启才生效，
	   与"配置编译后才下发"的口径一致。
	5) 值域只做**工程合理性**约束（见 rpClamp），不是协议约束 —— 协议并未规定超时值。
*/

#include <stdint.h>
#include <string>
#include <vector>

struct RunParamsValues
{
	uint32_t fragTimeoutMs = 200;		// 下发单片的停等超时（等 ack）
	uint32_t commitTimeoutMs = 2000;	// 整包回执超时（等 CfgAck 的 0xFFFF）
	uint32_t rxTimeoutMs = 3000;		// 回传中断判定：连续多久没收到帧算断

	RunParamsValues() {}
};

/* 出厂默认值（与 S07 落地时的常量一致） */
RunParamsValues rpDefaults();

/* 解析 configs/RunParams.xml 的文本。
   · 只认根元素 <RunParams>，三个属性都可省；省掉的保持 out 里的原值
     （调用方先填 rpDefaults()，于是"没写"就等于"用默认"）
   · 属性存在但不是数字 → 返回 false 并给中文 error（配置写错要让人看见，不静默吞掉）
   · XML 语法错 / 根元素不对 → 返回 false
   成功时 error 清空。 */
bool rpParse(const std::string &xmlText, RunParamsValues &out, std::string &error);

/* 序列化（写回配置用；带一段约定注释） */
std::string rpSerialize(const RunParamsValues &v);

/* 值域钳制：越界按边界取值，并在 notes 里逐条记原因（notes 可为 nullptr）。
   范围为工程合理性，不是协议约束：
     fragTimeoutMs   [50, 5000]
     commitTimeoutMs [200, 60000]
     rxTimeoutMs     [500, 120000] */
RunParamsValues rpClamp(const RunParamsValues &in, std::vector<std::string> *notes);

/* 进程级当前值（启动时 rpSetCurrent 一次，其余地方只读） */
const RunParamsValues &rpCurrent();
void rpSetCurrent(const RunParamsValues &v);
