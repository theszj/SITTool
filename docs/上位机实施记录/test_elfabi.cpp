/* test_elfabi.cpp —— ElfAbiProbe 单测（S14 / Q-02）
 * 编译：g++ -std=c++11 -o test_elfabi test_elfabi.cpp ../../SITTool/data/ElfAbiProbe.cpp -I ../../SITTool
 * 运行：在仓库根的 docs/上位机实施记录 下执行，真实 ELF 路径按相对路径传入
 */
#include <cstdio>
#include <cstring>
#include <vector>
#include "data/ElfAbiProbe.h"

static int g_pass = 0, g_fail = 0;
#define CHECK(cond) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
} while(0)

/* 造一个 20 字节的 ELF 头 */
static std::vector<uint8_t> makeElfHeader(int elfClass, bool bigEndian, int machine)
{
    std::vector<uint8_t> b(20, 0);
    b[0] = 0x7F; b[1] = 'E'; b[2] = 'L'; b[3] = 'F';
    b[4] = uint8_t(elfClass);          // EI_CLASS
    b[5] = uint8_t(bigEndian ? 2 : 1); // EI_DATA
    b[6] = 1;                          // EI_VERSION
    if (bigEndian)
    {
        b[18] = uint8_t((machine >> 8) & 0xFF);
        b[19] = uint8_t(machine & 0xFF);
    }
    else
    {
        b[18] = uint8_t(machine & 0xFF);
        b[19] = uint8_t((machine >> 8) & 0xFF);
    }
    return b;
}

int main()
{
    const int EM_386 = 3, EM_ARM = 40, EM_X86_64 = 62, EM_AARCH64 = 183;

    /* ---- T1: ELF64 + AArch64(L小端) -> LP64 ---- */
    {
        std::vector<uint8_t> h = makeElfHeader(2, false, EM_AARCH64);
        ElfAbiProbeResult r = elfProbeBuffer(h.data(), h.size());
        CHECK(r.ok);
        CHECK(r.elfClass == 2);
        CHECK(r.machine == EM_AARCH64);
        CHECK(r.bigEndian == false);
        CHECK(r.model == ElfModelLp64);
    }

    /* ---- T2: ELF64 + x86-64 -> LP64 ---- */
    {
        std::vector<uint8_t> h = makeElfHeader(2, false, EM_X86_64);
        ElfAbiProbeResult r = elfProbeBuffer(h.data(), h.size());
        CHECK(r.ok && r.model == ElfModelLp64 && r.machine == EM_X86_64);
    }

    /* ---- T3: ELF32 + ARM -> ILP32 ---- */
    {
        std::vector<uint8_t> h = makeElfHeader(1, false, EM_ARM);
        ElfAbiProbeResult r = elfProbeBuffer(h.data(), h.size());
        CHECK(r.ok);
        CHECK(r.elfClass == 1);
        CHECK(r.model == ElfModelIlp32);
    }

    /* ---- T4: ELF32 + i386 -> ILP32 ---- */
    {
        std::vector<uint8_t> h = makeElfHeader(1, false, EM_386);
        CHECK(elfProbeBuffer(h.data(), h.size()).model == ElfModelIlp32);
    }

    /* ---- T5: 大端机器号解析 ---- */
    {
        std::vector<uint8_t> h = makeElfHeader(2, true, 0x0102);
        ElfAbiProbeResult r = elfProbeBuffer(h.data(), h.size());
        CHECK(r.ok);
        CHECK(r.bigEndian == true);
        CHECK(r.machine == 0x0102);
    }

    /* ---- T6: 非 ELF / 太短 / 空 都被拒 ---- */
    {
        const uint8_t junk[32] = {0};
        CHECK(!elfProbeBuffer(junk, sizeof(junk)).ok);
        CHECK(!elfProbeBuffer(junk, 4).ok);
        CHECK(!elfProbeBuffer(nullptr, 0).ok);

        std::vector<uint8_t> h(20, 0);
        h[0] = 0x7F; h[1] = 'E'; h[2] = 'L'; h[3] = 'F';
        h[4] = 9;   // 非法 EI_CLASS
        CHECK(!elfProbeBuffer(h.data(), h.size()).ok);

        h[4] = 2; h[5] = 9;   // 非法 EI_DATA
        CHECK(!elfProbeBuffer(h.data(), h.size()).ok);
    }

    /* ---- T7: LP64 类型宽度（关键：long=8、long double=16） ---- */
    {
        CHECK(elfAbiTypeSize(0, ElfModelLp64) == 1);   // unsigned char
        CHECK(elfAbiTypeSize(1, ElfModelLp64) == 1);   // char
        CHECK(elfAbiTypeSize(3, ElfModelLp64) == 2);   // unsigned short
        CHECK(elfAbiTypeSize(9, ElfModelLp64) == 4);   // int
        CHECK(elfAbiTypeSize(13, ElfModelLp64) == 8);  // long  <-- 原实现给 4
        CHECK(elfAbiTypeSize(11, ElfModelLp64) == 8);  // unsigned long
        CHECK(elfAbiTypeSize(18, ElfModelLp64) == 8);  // long long
        CHECK(elfAbiTypeSize(21, ElfModelLp64) == 4);  // float
        CHECK(elfAbiTypeSize(22, ElfModelLp64) == 8);  // double
        CHECK(elfAbiTypeSize(23, ElfModelLp64) == 16); // long double <-- 原实现给 8
        CHECK(elfAbiTypeSize(24, ElfModelLp64) == 4);  // void（沿用占位 4）
    }

    /* ---- T8: ILP32 类型宽度（long=4、long double=8） ---- */
    {
        CHECK(elfAbiTypeSize(13, ElfModelIlp32) == 4);
        CHECK(elfAbiTypeSize(23, ElfModelIlp32) == 8);
        CHECK(elfAbiTypeSize(18, ElfModelIlp32) == 8);  // long long 仍是 8
        CHECK(elfAbiTypeSize(9, ElfModelIlp32) == 4);
    }

    /* ---- T9: 越界 typeInt -> 0 ---- */
    {
        CHECK(elfAbiTypeSize(-1, ElfModelLp64) == 0);
        CHECK(elfAbiTypeSize(25, ElfModelLp64) == 0);
        CHECK(elfAbiTypeSize(999, ElfModelLp64) == 0);
    }

    /* ---- T10: 模型状态：默认 LP64；非法值被忽略 ---- */
    {
        CHECK(elfTargetIntModel() == ElfModelLp64);
        elfSetTargetIntModel(ElfModelIlp32);
        CHECK(elfTargetIntModel() == ElfModelIlp32);
        elfSetTargetIntModel(99);                       // 非法，忽略
        CHECK(elfTargetIntModel() == ElfModelIlp32);
        elfSetTargetIntModel(ElfModelLp64);             // 复位
        CHECK(elfTargetIntModel() == ElfModelLp64);
    }

    /* ---- T11: 模型名非空 ---- */
    {
        CHECK(std::strlen(elfIntModelName(ElfModelLp64)) > 0);
        CHECK(std::strlen(elfIntModelName(ElfModelIlp32)) > 0);
        CHECK(std::strlen(elfIntModelName(99)) > 0);
    }

    /* ---- T12: 真实 ELF（若存在）应为 LP64 ---- */
    {
        const char *candidates[] = {
            "../../SITTool/configs/ElfFile/FCCCPU1_ELF/CPU1_CL.elf",
            "../../SITTool/configs/ElfFile/CL.elf",
        };
        bool tested = false;
        for (int i = 0; i < 2; i++)
        {
            ElfAbiProbeResult r = elfProbeFile(candidates[i]);
            if (!r.ok) continue;
            printf("  real elf: %s -> class=%d machine=%d model=%s\n",
                   candidates[i], r.elfClass, r.machine, elfIntModelName(r.model));
            CHECK(r.elfClass == 2);
            CHECK(r.model == ElfModelLp64);
            tested = true;
            break;
        }
        if (!tested)
        {
            printf("  (真实 ELF 未找到，跳过 T12 —— 不影响结论)\n");
        }
    }

    /* ---- T13: 不存在的文件 -> ok=false ---- */
    {
        CHECK(!elfProbeFile("no_such_file_12345.elf").ok);
        CHECK(!elfProbeFile(nullptr).ok);
    }

    printf("\n==== ElfAbiProbe: %d pass, %d fail ====\n", g_pass, g_fail);
    return g_fail > 0 ? 1 : 0;
}
