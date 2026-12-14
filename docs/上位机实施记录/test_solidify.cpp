/* test_solidify.cpp —— SolidifyFlow 纯逻辑单测（S12）
 * 编译：g++ -std=c++11 -o test_solidify test_solidify.cpp ../../SITTool/data/debugconfig/SolidifyFlow.cpp -I ../../SITTool
 */
#include <cstdio>
#include <cstring>
#include <vector>
#include "data/debugconfig/SolidifyFlow.h"

static int g_pass = 0, g_fail = 0;
#define CHECK(cond) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
} while(0)

static uint32_t be32(const std::vector<uint8_t> &v, size_t off)
{
    return (uint32_t(v[off]) << 24) | (uint32_t(v[off+1]) << 16) |
           (uint32_t(v[off+2]) << 8) | uint32_t(v[off+3]);
}

int main()
{
    /* ---- T1: 负载头字段与大小 ---- */
    {
        const uint8_t data[4] = {0xAA, 0xBB, 0xCC, 0xDD};
        std::vector<uint8_t> p = SolidifyFlow::buildPayload(4096, 1024, data, 4);

        CHECK(p.size() == 12 + 4);                 // 12 B 头 + 4 B 数据
        CHECK(be32(p, 0) == 4096);                 // 总字节数
        CHECK(be32(p, 4) == 1024);                 // 偏移量
        CHECK(be32(p, 8) == 4);                    // 数据长度
        CHECK(p[12] == 0xAA && p[13] == 0xBB && p[14] == 0xCC && p[15] == 0xDD);
    }

    /* ---- T2: 大端序（不能是小端） ---- */
    {
        std::vector<uint8_t> p = SolidifyFlow::buildHeader(0x01020304u, 0x0A0B0C0Du, 0x00000400u);
        CHECK(p.size() == 12);
        CHECK(p[0] == 0x01 && p[1] == 0x02 && p[2] == 0x03 && p[3] == 0x04);
        CHECK(p[4] == 0x0A && p[5] == 0x0B && p[6] == 0x0C && p[7] == 0x0D);
        CHECK(p[8] == 0x00 && p[9] == 0x00 && p[10] == 0x04 && p[11] == 0x00);
    }

    /* ---- T3: 单片超 1024 被拒 ---- */
    {
        std::vector<uint8_t> big(1025, 0x55);
        std::vector<uint8_t> p = SolidifyFlow::buildPayload(4096, 0, big.data(), 1025);
        CHECK(p.empty());
    }

    /* ---- T4: 越过映像末尾被拒 ---- */
    {
        const uint8_t d[8] = {0};
        std::vector<uint8_t> p = SolidifyFlow::buildPayload(100, 95, d, 8);  // 95+8 > 100
        CHECK(p.empty());

        std::vector<uint8_t> ok = SolidifyFlow::buildPayload(100, 92, d, 8); // 92+8 == 100
        CHECK(ok.size() == 20);
    }

    /* ---- T5: dataLen=0 且 data=nullptr 合法（空片头） ---- */
    {
        std::vector<uint8_t> p = SolidifyFlow::buildPayload(4096, 0, nullptr, 0);
        CHECK(p.size() == 12);
        CHECK(be32(p, 8) == 0);
    }

    /* ---- T6: dataLen>0 但 data=nullptr 被拒 ---- */
    {
        std::vector<uint8_t> p = SolidifyFlow::buildPayload(4096, 0, nullptr, 4);
        CHECK(p.empty());
    }

    /* ---- T7: 分片数（含整除与末片） ---- */
    {
        CHECK(SolidifyFlow::fragmentCount(0) == 0);
        CHECK(SolidifyFlow::fragmentCount(1) == 1);
        CHECK(SolidifyFlow::fragmentCount(1024) == 1);
        CHECK(SolidifyFlow::fragmentCount(1025) == 2);
        CHECK(SolidifyFlow::fragmentCount(2048) == 2);
        CHECK(SolidifyFlow::fragmentCount(2049) == 3);
        CHECK(SolidifyFlow::fragmentCount(512 * 1024) == 512);   // 512 KB 映像
    }

    /* ---- T8: 每片偏移与长度，末片不足 ---- */
    {
        const uint32_t total = 2049;   // 3 片：1024 + 1024 + 1

        CHECK(SolidifyFlow::fragmentOffset(0) == 0);
        CHECK(SolidifyFlow::fragmentOffset(1) == 1024);
        CHECK(SolidifyFlow::fragmentOffset(2) == 2048);

        CHECK(SolidifyFlow::fragmentDataLen(0, total) == 1024);
        CHECK(SolidifyFlow::fragmentDataLen(1, total) == 1024);
        CHECK(SolidifyFlow::fragmentDataLen(2, total) == 1);     // 末片 1 字节
        CHECK(SolidifyFlow::fragmentDataLen(3, total) == 0);     // 越界返回 0
    }

    /* ---- T9: 所有片首尾相接、总长等于映像长度 ---- */
    {
        const uint32_t total = 3000;
        const uint32_t n = SolidifyFlow::fragmentCount(total);

        uint32_t sum = 0;
        uint32_t expectOff = 0;
        bool contiguous = true;
        for (uint32_t i = 0; i < n; i++)
        {
            if (SolidifyFlow::fragmentOffset(i) != expectOff) contiguous = false;
            const uint32_t len = SolidifyFlow::fragmentDataLen(i, total);
            if (len == 0 || len > SolidifyFlow::kMaxDataPerFrag) contiguous = false;
            sum += len;
            expectOff += len;
        }
        CHECK(contiguous);
        CHECK(sum == total);
    }

    /* ---- T10: 预检 —— 空映像 ---- */
    {
        SolidifyFlow::PrecheckResult r = SolidifyFlow::precheck(0, 0, 0x1000);
        CHECK(!r.ok);
        CHECK(r.reason.find("为空") != std::string::npos);
    }

    /* ---- T11: 预检 —— 地址未选 ---- */
    {
        SolidifyFlow::PrecheckResult r = SolidifyFlow::precheck(4096, 0, 0);
        CHECK(!r.ok);
        CHECK(r.reason.find("地址") != std::string::npos);
    }

    /* ---- T12: 预检 —— 超容量 ---- */
    {
        SolidifyFlow::PrecheckResult r = SolidifyFlow::precheck(8192, 4096, 0x1000);
        CHECK(!r.ok);
        CHECK(r.reason.find("超过") != std::string::npos);
    }

    /* ---- T13: 预检 —— capacityBytes=0 视为容量未知，跳过 ---- */
    {
        SolidifyFlow::PrecheckResult r = SolidifyFlow::precheck(8192, 0, 0x1000);
        CHECK(r.ok);
        CHECK(r.totalBytes == 8192);
        CHECK(r.fragmentCount == 8);
    }

    /* ---- T14: 预检 —— 正常 ---- */
    {
        SolidifyFlow::PrecheckResult r = SolidifyFlow::precheck(4096, 65536, 0x1000);
        CHECK(r.ok);
        CHECK(r.fragmentCount == 4);
    }

    /* ---- T15: 阶段名与序号 ---- */
    {
        CHECK(SolidifyFlow::stageOrdinal(SolidifyFlow::StageSpaceQuery) == 1);
        CHECK(SolidifyFlow::stageOrdinal(SolidifyFlow::StagePrecheck) == 2);
        CHECK(SolidifyFlow::stageOrdinal(SolidifyFlow::StageWriting) == 3);
        CHECK(SolidifyFlow::stageOrdinal(SolidifyFlow::StageVerify) == 4);
        CHECK(SolidifyFlow::stageOrdinal(SolidifyFlow::StageIdle) == 0);
        CHECK(SolidifyFlow::stageOrdinal(SolidifyFlow::StageDone) == 0);

        CHECK(std::strstr(SolidifyFlow::stageName(SolidifyFlow::StageSpaceQuery), "空间查询") != nullptr);
        CHECK(std::strstr(SolidifyFlow::stageName(SolidifyFlow::StageWriting), "分片写入") != nullptr);
    }

    /* ---- T16: 逐片构造负载，能从负载还原出完整映像 ---- */
    {
        std::vector<uint8_t> image(2500);
        for (size_t i = 0; i < image.size(); i++) image[i] = uint8_t(i * 7 + 3);

        std::vector<uint8_t> rebuilt(image.size(), 0);
        const uint32_t n = SolidifyFlow::fragmentCount(uint32_t(image.size()));
        bool ok = true;

        for (uint32_t i = 0; i < n; i++)
        {
            const uint32_t off = SolidifyFlow::fragmentOffset(i);
            const uint32_t len = SolidifyFlow::fragmentDataLen(i, uint32_t(image.size()));
            std::vector<uint8_t> p = SolidifyFlow::buildPayload(uint32_t(image.size()), off, &image[off], len);
            if (p.empty()) { ok = false; break; }

            // 从负载头还原
            const uint32_t t = be32(p, 0);
            const uint32_t o = be32(p, 4);
            const uint32_t l = be32(p, 8);
            if (t != image.size() || o != off || l != len) { ok = false; break; }
            if (p.size() != 12 + len) { ok = false; break; }

            for (uint32_t k = 0; k < len; k++) rebuilt[o + k] = p[12 + k];
        }
        CHECK(ok);
        CHECK(rebuilt == image);

        // 累计负载字节数 = 映像长度 + 片数×12
        uint32_t wire = 0;
        for (uint32_t i = 0; i < n; i++)
            wire += 12 + SolidifyFlow::fragmentDataLen(i, uint32_t(image.size()));
        CHECK(wire == image.size() + n * 12);
    }

    printf("\n==== SolidifyFlow: %d pass, %d fail ====\n", g_pass, g_fail);
    return g_fail > 0 ? 1 : 0;
}
