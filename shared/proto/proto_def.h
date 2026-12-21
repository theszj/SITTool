/*
 * proto_def.h  —  W5000 调试链路协议常量（唯一真相源）
 *
 * 适用：上位机 SITTool（Qt/C++） 与 目标机驻留程序 sitdbg（纯 C）
 * 约束：
 *   1) 本文件只允许依赖 <stdint.h>/<stddef.h>，不得包含 Qt、STL、平台头；
 *   2) 凡是"飞控方尚未冻结"的取值，一律写成带 _UNRESOLVED 后缀的哨兵，
 *      并在配套宏里标注其为未冻结，禁止在业务代码里直接使用未冻结常量；
 *   3) 字段宽度、偏移、长度只在本文件定义，业务代码禁止再写魔数，
 *      也禁止用 sizeof(字段) 推导偏移（原因见 04 号文 D2）。
 *
 * 出处：docs/技术实现改进方案/03-三程序实现步骤与测试方案.md（3.1.4 / 3.2.2 / 3.3.1 / 3.4.2）
 *       docs/技术实现改进方案/02-重点攻破-目标机驻留程序.md（5.1～5.9）
 */

#ifndef SIT_PROTO_DEF_H
#define SIT_PROTO_DEF_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ==========================================================================
 * 0. 静态断言（C / C++ 通用）
 * ========================================================================== */

#define SIT_JOIN2_(a, b) a##b
#define SIT_JOIN2(a, b) SIT_JOIN2_(a, b)
#if defined(__cplusplus)
#  define SIT_STATIC_ASSERT(cond, msg) static_assert(cond, msg)
#else
#  define SIT_STATIC_ASSERT(cond, msg) \
       typedef char SIT_JOIN2(sit_static_assert_, __LINE__)[(cond) ? 1 : -1]
#endif

/* ==========================================================================
 * 1. 命令帧（上位机 → 目标机）与应答帧（目标机 → 上位机）
 *    现网取值：帧头 0x33AA、应答头 0x44AA、帧尾 0x55AA（沿用既有实现）
 * ========================================================================== */

#define SIT_HEAD_CMD_REQ        0x33AAu   /* 上位机下发帧帧头                    */
#define SIT_HEAD_CMD_ACK        0x44AAu   /* 目标机应答帧帧头（请求-应答通道）     */
#define SIT_TAIL_CMD            0x55AAu   /* 帧尾                                  */

/* 周期回传帧帧头：02 号文 5.7 明确"取值待冻结"，此处给哨兵，
 * 严禁在未冻结状态下用于实际收发（U12 接入前必须替换为实值）。 */
#define SIT_HEAD_TX_FRAME_UNRESOLVED  0xFFFFu
#define SIT_HEAD_TX_FRAME             SIT_HEAD_TX_FRAME_UNRESOLVED
#define SIT_TX_HEAD_IS_FROZEN         0

/* ==========================================================================
 * 2. 字段宽度开关（04 号文待确认第 1 项已定：单行开关，默认 1 字节）
 *    切回 2 字节只改 SIT_PROTO_FIELD_WIDTH_1BYTE 一行；
 *    改动后必须重跑"帧字节对拍"（U2 判据）。
 * ========================================================================== */

#ifndef SIT_PROTO_FIELD_WIDTH_1BYTE
#  define SIT_PROTO_FIELD_WIDTH_1BYTE 1
#endif

#if SIT_PROTO_FIELD_WIDTH_1BYTE
typedef uint8_t  sit_cmd_t;               /* 命令类型   */
typedef uint8_t  sit_cpuid_t;             /* 目标 CPU 号 */
#  define SIT_W_CMD_TYPE   1
#  define SIT_W_CPU_ID     1
#else
typedef uint16_t sit_cmd_t;
typedef uint16_t sit_cpuid_t;
#  define SIT_W_CMD_TYPE   2
#  define SIT_W_CPU_ID     2
#endif

/* ==========================================================================
 * 3. 命令帧字段宽度与偏移
 *    帧结构（沿用既有实现）：
 *      帧头(2) 包长(4) 命令类型(W) 目标CPU号(W) 当前包号(4) 总包数(4)
 *      目标地址(4) 负载(N) 校验(4) 帧尾(2)
 *    注意：
 *      · 包长字段的**值 = 整帧字节数**（含帧头与帧尾），既有解析按此判定；
 *      · 校验字段现网为 4 字节负载异或；配置块与回传帧改 CRC16，命令帧
 *        是否一并改由飞控方定（03 号文 3.1.4 备选），故此处宽度保持 4。
 * ========================================================================== */

#define SIT_W_HEAD          2
#define SIT_W_FRAME_LEN     4
#define SIT_W_PKT_NO        4
#define SIT_W_PKT_TOTAL     4
#define SIT_W_ADDR          4
#define SIT_W_CHECKSUM      4
#define SIT_W_TAIL          2

#define SIT_OFF_HEAD        ((uint16_t)0)
#define SIT_OFF_LEN         ((uint16_t)(SIT_OFF_HEAD     + SIT_W_HEAD))
#define SIT_OFF_CMD         ((uint16_t)(SIT_OFF_LEN      + SIT_W_FRAME_LEN))
#define SIT_OFF_CPU         ((uint16_t)(SIT_OFF_CMD      + SIT_W_CMD_TYPE))
#define SIT_OFF_PKT_NO      ((uint16_t)(SIT_OFF_CPU      + SIT_W_CPU_ID))
#define SIT_OFF_PKT_TOTAL   ((uint16_t)(SIT_OFF_PKT_NO   + SIT_W_PKT_NO))
#define SIT_OFF_ADDR        ((uint16_t)(SIT_OFF_PKT_TOTAL+ SIT_W_PKT_TOTAL))
#define SIT_OFF_PAYLOAD     ((uint16_t)(SIT_OFF_ADDR     + SIT_W_ADDR))

/* 不含负载时的固定开销（= 帧头..目标地址 + 校验 + 帧尾） */
#define SIT_CMD_FRAME_FIXED \
    (SIT_OFF_PAYLOAD + SIT_W_CHECKSUM + SIT_W_TAIL)

#define SIT_CMD_FRAME_MAX_PAYLOAD  1400   /* 单包 UDP 载荷上限（03 号文 3.2.2） */

/* ==========================================================================
 * 4. 命令类型取值（03 号文 3.3.1）
 *    DEPRECATED：保留枚举以防历史脚本/日志解析报错，但禁止新代码下发。
 * ========================================================================== */

#define SIT_CMD_RUN             0x01   /* 运行                                */
#define SIT_CMD_STOP            0x02   /* DEPRECATED：改离散量 DIF_ATT         */
#define SIT_CMD_RESET           0x03   /* DEPRECATED：改离散量 DIF_RESET       */
#define SIT_CMD_RESET_AND_STOP  0x04   /* DEPRECATED：改离散量组合             */
#define SIT_CMD_READ_DATA       0x05   /* DEPRECATED：改周期回传帧             */
#define SIT_CMD_WRITE_DATA      0x06   /* DEPRECATED：改配置块 writes[]        */
#define SIT_CMD_TIME_ELAPSED    0x07
#define SIT_CMD_STRUCTURE       0x08   /* 构型                                 */
#define SIT_CMD_SOLIDIFY        0x09   /* 固化                                 */
#define SIT_CMD_ADDR_QUERY      0x10   /* 新增：回填地址候选集（回复字段待给）  */
#define SIT_CMD_SPACE_INFO      0x11   /* 新增：空间信息（同上）               */
#define SIT_CMD_CFG_DOWNLOAD    0x12   /* 新增：配置分片下发（承制方提案）      */
#define SIT_CMD_CFG_ACK         0x13   /* 新增：分片确认 / 整包回执            */
#define SIT_CMD_DEBUG_STATUS    0x14   /* 新增：调试状态（主动查询/上报）       */
#define SIT_CMD_CANCEL_STRUCTURE 0x15  /* 新增：取消构型（U53，上位机命令）     */

/* 0x10～0x15 为承制方提案，取值空间是否已被飞控方占用：待确认（04 号文第九节第 6 项） */
#define SIT_CMD_PROPOSAL_FROZEN 0

/* ==========================================================================
 * 5. 周期回传帧 TxFrame（02 号文 5.7；64B 一包、按组轮转）
 *    frame_head(2) pkt_seq(2) group_id(1) flags(1) payload(≤56) checksum(2)
 *    checksum 口径未冻结：0 = 负载异或（与现网一致），1 = CRC16-CCITT
 * ========================================================================== */

#define SIT_TX_PAYLOAD_MAX     56	/*最多 14 个 u32 槽*/
#define SIT_TX_FRAME_LEN       (2 + 2 + 1 + 1 + SIT_TX_PAYLOAD_MAX + 2)   /* = 64  head(2) + pkt_seq(2) + group(1) + flags(1) + 最多 14 个 u32 槽 + 校验(2) */
#define SIT_TX_SLOT_BYTES      4
#define SIT_TX_SLOTS_PER_PKT   (SIT_TX_PAYLOAD_MAX / SIT_TX_SLOT_BYTES)   /* = 14   */

/* flags 位定义 */
#define SIT_TXF_INCOMPLETE     0x01u   /* 本周期后置段未收齐（按已收子集组帧）    */
#define SIT_TXF_DEGRADED       0x02u   /* 降级运行（存在未登记程序点）            */
#define SIT_TXF_CFG_SEQ_LSB    0x80u   /* 设备当前生效 config_seq 的最低位        */

#define SIT_TX_CHECKSUM_MODE   0       /* 0=异或 1=CRC16，待冻结                  */

#pragma pack(push, 1)
typedef struct sit_tx_frame_header {
    uint16_t frame_head;
    uint16_t pkt_seq;          /* 宽度待冻结（02 号文 5.7 注） */
    uint8_t  group_id;
    uint8_t  flags;
} sit_tx_frame_header_t;
#pragma pack(pop)

/* ==========================================================================
 * 6. 配置下发分片头 FragHeader（03 号文 3.2.2，16B，仅传输阶段存在）
 *    魔法数与 03 号文同名宏；取值为承制方内部约定（与命令帧头区分即可），
 *    非甲方参数，两端同步修改。
 * ========================================================================== */

#define SIT_FRAG_MAGIC         0x4652u   /* 'F','R' —— 承制方内部约定，非甲方参数 */
#define SIT_FRAG_MAX_CNT       16        /* 与目标机 s_recvMask 位宽绑定，改一处必须同改两端 */
#define SIT_FRAG_PAYLOAD_MAX   1400

#pragma pack(push, 1)
typedef struct sit_frag_header {
    uint16_t frag_magic;
    uint32_t total_len;        /* 完整配置字节数 */
    uint16_t frag_idx;         /* 0 .. frag_cnt-1 */
    uint16_t frag_cnt;         /* 总片数          */
    uint32_t frag_off;         /* 本片在完整配置中的偏移 */
    uint16_t frag_crc;         /* 本片载荷 CRC16  */
} sit_frag_header_t;
#pragma pack(pop)

SIT_STATIC_ASSERT(sizeof(sit_frag_header_t) == 16, "FragHeader must be 16 bytes");
SIT_STATIC_ASSERT(sizeof(sit_tx_frame_header_t) == 6, "TxFrameHeader must be 6 bytes");

/* ==========================================================================
 * 7. 配置块 NvmConfigBlock 头部（02 号文 5.1；字段序见 03 号文 3.1.4）
 *    magic(4) version(2) payload_len(2) seq(4) | 负载 ... | crc16(2)
 *    版本必须与 waves[] 字段变更同批升级（03 号文 3.1.4 表）
 * ========================================================================== */

#define SIT_CFG_MAGIC          0x574B4331u   /* "WKC1" */
#define SIT_CFG_VERSION        2             /* v1→v2：waves[] 加 targetType/targetWidth，尾部加 goMode/autoGoCycle */
#define SIT_CFG_MAX_LEN        8192          /* 估算 5～8KB，随字段冻结而变（03 号文 3.1.1） */

#define SIT_CFG_OFF_MAGIC        ((uint16_t)0)
#define SIT_CFG_OFF_VERSION      ((uint16_t)(SIT_CFG_OFF_MAGIC   + 4))
#define SIT_CFG_OFF_PAYLOAD_LEN  ((uint16_t)(SIT_CFG_OFF_VERSION + 2))
#define SIT_CFG_OFF_SEQ          ((uint16_t)(SIT_CFG_OFF_PAYLOAD_LEN + 2))
#define SIT_CFG_HEAD_LEN         ((uint16_t)(SIT_CFG_OFF_SEQ + 4))   /* = 12 */

#define SIT_CFG_PTS_MAX         16   /* points[] 上限，待飞控方确认 */
#define SIT_CFG_SAMPLES_MAX     1024
#define SIT_CFG_WRITES_MAX      256
#define SIT_CFG_WAVES_MAX       32

/* ==========================================================================
 * 8. 变量类型枚举（02 号文 5.8，上位机与目标机共用）
 * ========================================================================== */

typedef enum sit_var_type {
    SIT_TYPE_U8   = 0,
    SIT_TYPE_U16  = 1,
    SIT_TYPE_U32  = 2,
    SIT_TYPE_I8   = 3,
    SIT_TYPE_I16  = 4,
    SIT_TYPE_I32  = 5,
    SIT_TYPE_F32  = 6,
    SIT_TYPE_F64  = 7,      /* 占 2 槽 */
    SIT_TYPE_BOOL = 8,
    SIT_TYPE_ARRAY = 9,     /* 占 N 槽 */
    SIT_TYPE_STRUCT = 10    /* 占 N 槽 */
} sit_var_type_t;

/* 由类型得字节宽度；未知类型返回 0（调用方必须当作错误处理） */
static inline uint8_t sit_type_width(uint8_t t)
{
    switch (t) {
    case SIT_TYPE_U8:
    case SIT_TYPE_I8:
    case SIT_TYPE_BOOL:  return 1;
    case SIT_TYPE_U16:
    case SIT_TYPE_I16:   return 2;
    case SIT_TYPE_U32:
    case SIT_TYPE_I32:
    case SIT_TYPE_F32:   return 4;
    case SIT_TYPE_F64:   return 8;
    default:             return 0;
    }
}

/* 是否浮点目标（决定写入/注入路径，见 03 号文 3.1.5） */
static inline int sit_type_is_float(uint8_t t)
{
    return (t == SIT_TYPE_F32 || t == SIT_TYPE_F64) ? 1 : 0;
}

/* ==========================================================================
 * 9. CPU 编号与端口映射（03 号文 3.2.1）
 *    cpuId 一律指**协议 CPU 号**；端口列表下标只在构造通信对象时用一次，
 *    两者不得混用（04 号文 D1）。
 * ========================================================================== */

#define SIT_CPU_COUNT        8
#define SIT_CPU_FIRST        0
#define SIT_CPU_LAST         5        /* 0x00～0x05 参与；0x06/0x07 = BFCC，无以太网 */
#define SIT_CPU_PORT_BASE    20001    /* cpuId n → 端口 20001+n */

#define SIT_CPU_IS_ACTIVE(id)  ((id) >= SIT_CPU_FIRST && (id) <= SIT_CPU_LAST)

/* ==========================================================================
 * 10. 字节序（03 号文 3.1.4：与 5.2.2.1 命令帧一致，现网大端）
 * ========================================================================== */

#define SIT_PROTO_BIG_ENDIAN  1

/* ==========================================================================
 * 11. 配置下发回执 CfgAck（03 §4.3.3 建议结构，字段值_UNRESOLVED 待飞控方冻结）
 *     作为 0x44AA 应答帧 cmdType=0x13 的负载收发
 *     布局（大端）：ackMagic(2) cpuId(1) result(1) fragIdx(2) seq(4) crc(2) = 12B
 *     注意：线上的 CfgAck 字节序为大端，读写必须手工逐字节操作，
 *           **禁止 memcpy 结构体**（U09 教训：x86 小端落盘会静默反字节序）。
 * ========================================================================== */

#define SIT_CFG_ACK_MAGIC       0x4B41u   /* 'K','A' —— 承制方内部约定 _UNRESOLVED */
#define SIT_CFG_ACK_LEN         12
#define SIT_CFG_ACK_FRAG_COMMIT 0xFFFFu   /* 整包回执的 fragIdx 哨兵 */

/* result 码 */
#define SIT_CFG_ACK_OK          0
#define SIT_CFG_ACK_CRC         1
#define SIT_CFG_ACK_VER         2
#define SIT_CFG_ACK_NVM_WRITE   3
#define SIT_CFG_ACK_TOO_LARGE   4
#define SIT_CFG_ACK_BUSY        5

#pragma pack(push, 1)
typedef struct sit_cfg_ack {
    uint16_t ack_magic;
    uint8_t  cpu_id;
    uint8_t  result;
    uint16_t frag_idx;
    uint32_t seq;
    uint16_t crc;
} sit_cfg_ack_t;
#pragma pack(pop)

SIT_STATIC_ASSERT(sizeof(sit_cfg_ack_t) == 12, "CfgAck must be 12 bytes");

/* ==========================================================================
 * 12. 调试状态帧（0x14）负载 v1 —— 承制方提案 U40，字段表见
 *     docs/上位机实施记录/U40-0x14调试状态帧字段提案.md
 *
 *     作为 0x44AA 应答帧 cmdType=0x14 的负载收发；请求同为 0x33AA/0x14，
 *     负载 1 字节 mode（0=单次查询 1=启周期上报 2=停），空负载等价 mode=0。
 *
 *     布局（大端，29 B）：
 *       magic(2) ver(1) cpuId(1) state(1) flags(1) goState(1) bpUsed(1) bpLimit(1)
 *       unregMask(2) missMask(2) bootSeq(4) configSeq(4) cycleCounter(4)
 *       txDrop(2) crc(2)
 *
 *     同 CfgAck：读写必须手工逐字节，**禁止 memcpy 结构体**。
 * ========================================================================== */

#define SIT_DBG_STATUS_MAGIC  0x4453u   /* 'D','S' —— 承制方内部约定 */
#define SIT_DBG_STATUS_VER    1
#define SIT_DBG_STATUS_LEN    29
#define SIT_DBG_BP_NA         0xFFu     /* bpUsed/bpLimit 的"不适用"哨兵 */

/* state */
#define SIT_DBG_STATE_BOOT      0
#define SIT_DBG_STATE_READY     1
#define SIT_DBG_STATE_RUN       2
#define SIT_DBG_STATE_DEGRADED  3
#define SIT_DBG_STATE_SAFE_MODE 4
#define SIT_DBG_STATE_FAULT     5

/* flags 位 */
#define SIT_DBG_FLAG_CONFIG_VALID 0x01u
#define SIT_DBG_FLAG_DEGRADED     0x02u
#define SIT_DBG_FLAG_SAFE_MODE    0x04u
#define SIT_DBG_FLAG_NVM_ERR      0x08u
#define SIT_DBG_FLAG_PRE_ERR      0x10u
#define SIT_DBG_FLAG_HOOK_ERR     0x20u
#define SIT_DBG_FLAG_GO_ACTIVE    0x40u

/* go_state */
#define SIT_DBG_GO_NONE   0
#define SIT_DBG_GO_AUTO   1
#define SIT_DBG_GO_MANUAL 2

/* 请求 mode */
#define SIT_DBG_REQ_QUERY   0
#define SIT_DBG_REQ_START   1
#define SIT_DBG_REQ_STOP    2

#pragma pack(push, 1)
typedef struct sit_dbg_status {
    uint16_t st_magic;
    uint8_t  ver;
    uint8_t  cpu_id;
    uint8_t  state;
    uint8_t  flags;
    uint8_t  go_state;
    uint8_t  bp_used;
    uint8_t  bp_limit;
    uint16_t unreg_mask;
    uint16_t miss_mask;
    uint32_t boot_seq;
    uint32_t config_seq;
    uint32_t cycle_counter;
    uint16_t tx_drop;
    uint16_t crc;
} sit_dbg_status_t;
#pragma pack(pop)

SIT_STATIC_ASSERT(sizeof(sit_dbg_status_t) == 29, "DebugStatus must be 29 bytes");

/* ==========================================================================
 * 13. sitdbg 核心常量（TS19 v2.8；Q-26 / Q-46 / Q-52 追加，未改动上面任何取值）
 *
 *     这些量不进线上字节流，但两端必须同源：
 *       · R0~R5 是承制方内部约定（协议表 29 D-06），偏移与容量只在本文件定；
 *       · trigger_cycle 判据上位机编译期也要用同一个公式（Q-46）。
 *     追加原则：只加不改；改任何一项都要同步协议 V0.2 与上位机编译端。
 * ========================================================================== */

/* 程序点上限：unregMask / missMask 均为 u16，故上限 16（协议表 22） */
#define SIT_PP_MAX              SIT_CFG_PTS_MAX            /* 16            */

/* 交换区容量（Q-52 静态核算口径；02 号文 272 行"512 量级"） */
#define SIT_R0_LEN              8                          /* 魔数+布局版本 */
#define SIT_R1_LEN              32                         /* 协议表 23     */
#define SIT_R2_CAP              512                        /* 采集槽         */
#define SIT_R3_CAP              SIT_CFG_WRITES_MAX         /* 256 写回槽     */
#define SIT_R4_CAP              SIT_CFG_WAVES_MAX          /* 32 波形槽      */
#define SIT_R4_SLOT_LEN         48                         /* P-01：8 字节对齐 */
#define SIT_R5_LEN              32                         /* 协议 5.4      */

/* 组表：每包 14 个 4 B 字（协议 5.7） */
#define SIT_GROUP_WORDS_MAX     SIT_TX_SLOTS_PER_PKT       /* 14            */
#define SIT_GROUP_MAX \
    ((SIT_R2_CAP + SIT_TX_SLOTS_PER_PKT - 1) / SIT_TX_SLOTS_PER_PKT)  /* 37 */

/* 核心发送缓冲（TxFrame 64 / 0x14 应答 26+29 / 0x13 应答 26+12） */
#define SIT_TX_BUF_MAX          128

/* TxFrame flags 补位（Q-26：原文件只有 0x01/0x02/0x80） */
#define SIT_TXF_SEQLOCK_DROP    0x04u  /* R2 多字写时 seqlock 冲突，本拍丢弃 */

/* trigger_cycle 上限（协议表 22 为 u16，编译期拒绝 > 65535，Q-19） */
#define SIT_DBG_TRIGGER_MAX     65535u

/* ---- Q-46 定案：n 拍命中条件，1 起算，首拍 k=1 必命中 ----
 * 参数 k 为拍号（>=1），n 为 trigger_cycle；n<=1 表示每拍。
 * 上位机编译期与此处必须引用同一宏，禁止各自写取模。 */
#define SIT_DBG_TRIGGER_HIT(k, n) \
    (((n) <= 1u) ? 1 : ((((uint32_t)(k) - 1u) % (uint32_t)(n)) == 0u))

/* ---- 19b-3a 追加：0x12 的整包负载上限 ----
 * 配置分片帧的负载 = FragHeader(16 B) + 分片数据(<= SIT_FRAG_PAYLOAD_MAX 1400)
 *                     = 最多 1416 B，
 * 它会**合法地超过** SIT_CMD_FRAME_MAX_PAYLOAD(1400) —— 1400 限的是分片数据，
 * 不含 16 B 分片头。所以解码器只能对 SIT_CMD_CFG_DOWNLOAD 放宽到本宏，
 * 其余命令仍按 1400 拒。
 *
 * 症状（修复前）：每一片都被解码器判"负载过大"→ 不回 0x13 → 上位机
 * "分片确认超时"（00 §一 已把这条件列为最大风险，此处是它在核心侧的落点）。 */
#define SIT_FRAG_HDR_LEN            16u
#define SIT_CFG_FRAME_MAX_PAYLOAD   (SIT_CMD_FRAME_MAX_PAYLOAD + (int)SIT_FRAG_HDR_LEN)

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* SIT_PROTO_DEF_H */
