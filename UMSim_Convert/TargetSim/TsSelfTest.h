#ifndef TS_SELF_TEST_H
#define TS_SELF_TEST_H

/*
 * TsSelfTest.h —— 协议层自检（纯 C++，无 Qt、无网络）
 *
 * 用法：
 *   · 临时测试程序 main() 直接调 ts::runProtocolSelfTest(true)；
 *   · 正式程序通过 `UMSim_Convert.exe --selftest` 调用（main.cpp 已接入，
 *     在 QApplication 之前执行，不开窗口、不碰网络）。
 *
 * 返回失败项数（0 = 全过）。
 */

namespace ts
{

int runProtocolSelfTest(bool verbose);

} /* namespace ts */

#endif /* TS_SELF_TEST_H */
