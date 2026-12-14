/* test_replay.cpp —— ReplayVarDataSource 纯逻辑单测（S10）
 * 编译：g++ -std=c++11 -o test_replay test_replay.cpp ../SITTool/data/ReplayVarDataSource.cpp -I ../SITTool
 * 运行：test_replay.exe
 */
#include <cstdio>
#include <cstring>
#include <cassert>
#include <vector>
#include "data/ReplayVarDataSource.h"
#include "data/debugconfig/DebugRecorder.h"

static int g_pass = 0, g_fail = 0;
#define CHECK(cond) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
} while(0)

/* 构造 .bin 格式（与 DebugRecorder::toBinary 相同） */
static std::vector<uint8_t> makeBin(const std::vector<RecordEntry> &entries)
{
    std::vector<uint8_t> out(10 + entries.size() * 8);
    out[0]='D'; out[1]='R'; out[2]='B'; out[3]='1';
    DebugRecorder::writeBE16(&out[4], 1);
    DebugRecorder::writeBE32(&out[6], (uint32_t)entries.size());
    for (size_t i = 0; i < entries.size(); i++)
    {
        uint8_t *p = &out[10 + i * 8];
        DebugRecorder::writeBE16(p, entries[i].pktSeq);
        DebugRecorder::writeBE16(p + 2, entries[i].slot);
        DebugRecorder::writeBE32(p + 4, entries[i].value);
    }
    return out;
}

int main()
{
    /* ---- T1: 空加载 ---- */
    {
        ReplayVarDataSource src;
        CHECK(!src.isLoaded());
        CHECK(src.totalSteps() == 0);
        CHECK(src.currentStep() == -1);
        CHECK(!src.hasData(0));
        quint32 v;
        CHECK(!src.readSlot(0, 0, v));
        CHECK(src.isGap(0, 0));
    }

    /* ---- T2: 基本加载与步进 ---- */
    {
        std::vector<RecordEntry> es = {
            {1, 0, 100}, {1, 1, 200},     // pktSeq=1: slot0=100, slot1=200
            {2, 0, 110},                  // pktSeq=2: slot0=110 (slot1 缺口)
            {3, 0, 120}, {3, 1, 220},     // pktSeq=3: slot0=120, slot1=220
        };
        std::vector<uint8_t> bin = makeBin(es);
        ReplayVarDataSource src;
        CHECK(src.loadFromBinary(bin.data(), bin.size()));
        CHECK(src.isLoaded());
        CHECK(src.totalSteps() == 3);
        CHECK(src.totalEntries() == 5);
        CHECK(!src.hasData(0));  // 未开始

        // 步进到 step 0
        CHECK(src.stepForward());
        CHECK(src.currentStep() == 0);
        CHECK(src.hasData(0));
        CHECK(src.currentPktSeq() == 1);
        quint32 v;
        CHECK(src.readSlot(0, 0, v) && v == 100);
        CHECK(src.readSlot(0, 1, v) && v == 200);
        CHECK(!src.isGap(0, 0));
        CHECK(!src.isGap(0, 1));

        // 步进到 step 1（slot1 缺口）
        CHECK(src.stepForward());
        CHECK(src.currentStep() == 1);
        CHECK(src.currentPktSeq() == 2);
        CHECK(src.readSlot(0, 0, v) && v == 110);
        CHECK(src.readSlot(0, 1, v) && v == 200);  // 上次值
        CHECK(!src.isGap(0, 0));
        CHECK(src.isGap(0, 1));  // 缺口

        // 步进到 step 2
        CHECK(src.stepForward());
        CHECK(src.currentStep() == 2);
        CHECK(src.readSlot(0, 0, v) && v == 120);
        CHECK(src.readSlot(0, 1, v) && v == 220);
        CHECK(!src.isGap(0, 1));

        // 到末尾
        CHECK(src.atEnd());
        CHECK(!src.stepForward());  // 不能再步进
        CHECK(src.currentStep() == 2);  // 不变
    }

    /* ---- T3: rewind 后可重新播放 ---- */
    {
        std::vector<RecordEntry> es = {{1, 0, 42}, {2, 0, 43}};
        std::vector<uint8_t> bin = makeBin(es);
        ReplayVarDataSource src;
        CHECK(src.loadFromBinary(bin.data(), bin.size()));
        CHECK(src.stepForward());
        CHECK(src.stepForward());
        CHECK(src.atEnd());

        src.rewind();
        CHECK(src.currentStep() == -1);
        CHECK(!src.hasData(0));

        CHECK(src.stepForward());
        CHECK(src.currentStep() == 0);
        quint32 v;
        CHECK(src.readSlot(0, 0, v) && v == 42);
    }

    /* ---- T4: seekTo 跳步 ---- */
    {
        std::vector<RecordEntry> es = {
            {1, 0, 10}, {2, 0, 20}, {3, 0, 30}, {4, 0, 40},
        };
        std::vector<uint8_t> bin = makeBin(es);
        ReplayVarDataSource src;
        CHECK(src.loadFromBinary(bin.data(), bin.size()));

        CHECK(src.seekTo(2));  // 跳到 step 2 (pktSeq=3)
        CHECK(src.currentStep() == 2);
        CHECK(src.currentPktSeq() == 3);
        quint32 v;
        CHECK(src.readSlot(0, 0, v) && v == 30);

        CHECK(src.seekTo(0));  // 回到 step 0
        CHECK(src.readSlot(0, 0, v) && v == 10);

        CHECK(!src.seekTo(4));  // 越界
        CHECK(!src.seekTo(-1));
    }

    /* ---- T5: 从未出现的 slot ---- */
    {
        std::vector<RecordEntry> es = {{1, 0, 100}};
        std::vector<uint8_t> bin = makeBin(es);
        ReplayVarDataSource src;
        CHECK(src.loadFromBinary(bin.data(), bin.size()));
        CHECK(src.stepForward());
        quint32 v;
        CHECK(!src.readSlot(0, 5, v));   // slot 5 从未出现
        CHECK(src.isGap(0, 5));
    }

    /* ---- T6: 同一文件加载两次结果一致 ---- */
    {
        std::vector<RecordEntry> es = {
            {1, 0, 111}, {1, 1, 222},
            {2, 0, 333},
        };
        std::vector<uint8_t> bin = makeBin(es);

        ReplayVarDataSource a, b;
        CHECK(a.loadFromBinary(bin.data(), bin.size()));
        CHECK(b.loadFromBinary(bin.data(), bin.size()));

        // 同步步进，逐步比较
        while (a.stepForward() && b.stepForward())
        {
            CHECK(a.currentStep() == b.currentStep());
            CHECK(a.currentPktSeq() == b.currentPktSeq());
            for (quint16 s = 0; s < 10; s++)
            {
                quint32 va = 0, vb = 0;
                bool ra = a.readSlot(0, s, va);
                bool rb = b.readSlot(0, s, vb);
                CHECK(ra == rb);
                if (ra && rb) CHECK(va == vb);
                CHECK(a.isGap(0, s) == b.isGap(0, s));
            }
        }
    }

    /* ---- T7: 损坏数据被拒 ---- */
    {
        ReplayVarDataSource src;
        uint8_t bad1[] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00};
        CHECK(!src.loadFromBinary(bad1, sizeof(bad1)));  // magic 错

        uint8_t bad2[] = {'D','R','B','1', 0x00, 0x02, 0x00, 0x00, 0x00, 0x00}; // version=2
        CHECK(!src.loadFromBinary(bad2, sizeof(bad2)));

        uint8_t bad3[] = {'D','R','B','1', 0x00, 0x01, 0x00, 0x00, 0x00, 0x05, 0x00}; // len 不匹配
        CHECK(!src.loadFromBinary(bad3, sizeof(bad3)));

        CHECK(!src.loadFromBinary(nullptr, 0));
        CHECK(!src.loadFromBinary(bad1, 3));  // 太短
    }

    printf("\n==== ReplayVarDataSource: %d pass, %d fail ====\n", g_pass, g_fail);
    return g_fail > 0 ? 1 : 0;
}
