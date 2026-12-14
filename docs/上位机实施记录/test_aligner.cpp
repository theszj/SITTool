/* test_aligner.cpp —— TimeAligner 纯逻辑单测（S11）
 * 编译：g++ -std=c++11 -o test_aligner test_aligner.cpp ../SITTool/data/debugconfig/TimeAligner.cpp -I ../SITTool
 */
#include <cstdio>
#include <cmath>
#include <vector>
#include "data/debugconfig/TimeAligner.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int g_pass = 0, g_fail = 0;
#define CHECK(cond) do { \
    if (cond) { g_pass++; } \
    else { g_fail++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); } \
} while(0)
#define CHECK_NEAR(a, b, eps) CHECK(std::fabs((a) - (b)) < (eps))

/* 生成正弦序列 */
static void makeSine(uint16_t startSeq, int count, double amp, double period,
                     std::vector<uint16_t> &seqs, std::vector<double> &vals)
{
    seqs.clear(); vals.clear();
    for (int i = 0; i < count; i++)
    {
        seqs.push_back(startSeq + i);
        vals.push_back(amp * std::sin(2.0 * M_PI * i / period));
    }
}

int main()
{
    /* ---- T1: 完美对齐 k=0 ---- */
    {
        std::vector<uint16_t> sA, sB;
        std::vector<double> vA, vB;
        makeSine(100, 200, 1.0, 50, sA, vA);
        makeSine(100, 200, 1.0, 50, sB, vB);  // 完全相同

        std::vector<TimeAligner::Candidate> cs = TimeAligner::compute(sA, vA, sB, vB, 30);
        CHECK(!cs.empty());
        // 最优候选应该是 k=0
        CHECK(cs[0].k == 0);
        CHECK_NEAR(cs[0].correlation, 1.0, 0.01);
        CHECK_NEAR(cs[0].residual, 0.0, 0.01);
        CHECK(cs[0].pairCount == 200);
    }

    /* ---- T2: 已知平移 k=5 ---- */
    {
        std::vector<uint16_t> sA, sB;
        std::vector<double> vA, vB;
        makeSine(100, 200, 1.0, 50, sA, vA);
        makeSine(105, 200, 1.0, 50, sB, vB);  // B 的 pktSeq 比 A 大 5

        // seqA[i] == seqB[j] + k  →  100+i == 105+j+k  →  k = -5 when j=i
        // 不对：B 从 105 开始，所以 B 的 seqB[j] = 105+j
        // 要匹配 seqA[i] = seqB[j] + k  →  100+i = 105+j+k
        // 当 i=j 时：100 = 105+k  →  k = -5
        std::vector<TimeAligner::Candidate> cs = TimeAligner::compute(sA, vA, sB, vB, 30);
        CHECK(!cs.empty());
        CHECK(cs[0].k == -5);
        CHECK_NEAR(cs[0].correlation, 1.0, 0.01);
    }

    /* ---- T3: k=+3（A 落后 B）---- */
    {
        std::vector<uint16_t> sA, sB;
        std::vector<double> vA, vB;
        makeSine(100, 200, 1.0, 50, sA, vA);
        makeSine(97, 200, 1.0, 50, sB, vB);   // B 的 pktSeq 比 A 小 3

        // seqA[i] = 100+i, seqB[j] = 97+j
        // 匹配：100+i = 97+j+k  →  i=j 时 k=3
        std::vector<TimeAligner::Candidate> cs = TimeAligner::compute(sA, vA, sB, vB, 30);
        CHECK(!cs.empty());
        CHECK(cs[0].k == 3);
        CHECK_NEAR(cs[0].correlation, 1.0, 0.01);
    }

    /* ---- T4: 反相序列 —— k=0 时相关系数 ≈ -1，半周期移位后 ≈ +1 ---- */
    {
        std::vector<uint16_t> sA, sB;
        std::vector<double> vA, vB;
        makeSine(100, 200, 1.0, 50, sA, vA);
        makeSine(100, 200, -1.0, 50, sB, vB);  // 反相

        std::vector<TimeAligner::Candidate> cs = TimeAligner::compute(sA, vA, sB, vB, 30);
        CHECK(!cs.empty());
        // k=0 处相关系数 ≈ -1
        for (size_t i = 0; i < cs.size(); i++)
        {
            if (cs[i].k == 0)
            {
                CHECK_NEAR(cs[i].correlation, -1.0, 0.01);
                break;
            }
        }
        // 排序后 cs[0] 应是正相关最优（反相波移半周期后同相）
        CHECK(cs[0].correlation > 0.9);
    }

    /* ---- T5: 无关序列相关系数 ≈ 0 ---- */
    {
        std::vector<uint16_t> sA, sB;
        std::vector<double> vA, vB;
        makeSine(100, 200, 1.0, 50, sA, vA);
        // 不同频率的正弦 → 低相关
        makeSine(100, 200, 1.0, 7, sB, vB);

        std::vector<TimeAligner::Candidate> cs = TimeAligner::compute(sA, vA, sB, vB, 5);
        CHECK(!cs.empty());
        // 相关系数应该比完美对齐低很多
        CHECK(std::fabs(cs[0].correlation) < 0.5);
    }

    /* ---- T6: 同一数据两次计算结果一致 ---- */
    {
        std::vector<uint16_t> sA, sB;
        std::vector<double> vA, vB;
        makeSine(100, 150, 1.0, 50, sA, vA);
        makeSine(103, 150, 1.0, 50, sB, vB);

        std::vector<TimeAligner::Candidate> c1 = TimeAligner::compute(sA, vA, sB, vB, 30);
        std::vector<TimeAligner::Candidate> c2 = TimeAligner::compute(sA, vA, sB, vB, 30);
        CHECK(c1.size() == c2.size());
        for (size_t i = 0; i < c1.size(); i++)
        {
            CHECK(c1[i].k == c2[i].k);
            CHECK_NEAR(c1[i].correlation, c2[i].correlation, 1e-15);
            CHECK_NEAR(c1[i].residual, c2[i].residual, 1e-15);
        }
    }

    /* ---- T7: 基准机自身 k=0 ---- */
    {
        std::vector<uint16_t> sA;
        std::vector<double> vA;
        makeSine(100, 100, 1.0, 50, sA, vA);

        std::vector<TimeAligner::Candidate> cs = TimeAligner::compute(sA, vA, sA, vA, 30);
        CHECK(!cs.empty());
        CHECK(cs[0].k == 0);
        CHECK_NEAR(cs[0].correlation, 1.0, 0.001);
        CHECK_NEAR(cs[0].residual, 0.0, 0.001);
    }

    /* ---- T8: 带噪声的对齐 ---- */
    {
        std::vector<uint16_t> sA, sB;
        std::vector<double> vA, vB;
        makeSine(100, 200, 1.0, 50, sA, vA);
        makeSine(102, 200, 1.0, 50, sB, vB);
        // 加噪声（注意：i 必须用 int，size_t 减 1 会溢出）
        for (int i = 0; i < (int)vB.size(); i++)
        {
            vB[i] += 0.05 * ((i % 3) - 1);  // 确定性"噪声"
        }

        std::vector<TimeAligner::Candidate> cs = TimeAligner::compute(sA, vA, sB, vB, 30);
        CHECK(!cs.empty());
        CHECK(cs[0].k == -2);
        CHECK(cs[0].correlation > 0.9);  // 噪声不大，相关系数仍高
    }

    /* ---- T9: 空输入 ---- */
    {
        std::vector<uint16_t> sA, sB;
        std::vector<double> vA, vB;
        std::vector<TimeAligner::Candidate> cs = TimeAligner::compute(sA, vA, sB, vB, 10);
        CHECK(cs.empty());
    }

    /* ---- T10: 残差计算正确 ---- */
    {
        std::vector<uint16_t> sA = {1, 2, 3, 4, 5};
        std::vector<double> vA = {1.0, 2.0, 3.0, 4.0, 5.0};
        std::vector<uint16_t> sB = {1, 2, 3, 4, 5};
        std::vector<double> vB = {1.1, 2.1, 3.1, 4.1, 5.1};  // 每点差 0.1

        double corr, res; int n;
        CHECK(TimeAligner::evaluate(sA, vA, sB, vB, 0, corr, res, n));
        CHECK(n == 5);
        CHECK_NEAR(res, 0.1, 0.001);  // RMS of 0.1 diffs
        CHECK_NEAR(corr, 1.0, 0.001); // 完全线性相关
    }

    printf("\n==== TimeAligner: %d pass, %d fail ====\n", g_pass, g_fail);
    return g_fail > 0 ? 1 : 0;
}
