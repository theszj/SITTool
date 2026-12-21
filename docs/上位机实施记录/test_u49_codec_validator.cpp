#include <assert.h>
#include <stdio.h>
#include <string>
#include <vector>

#include "../../SITTool/data/debugconfig/DebugConfig.h"
#include "../../SITTool/data/debugconfig/DebugConfigCodec.h"
#include "../../SITTool/data/debugconfig/DebugConfigTableModel.h"
#include "../../SITTool/data/debugconfig/DebugConfigValidator.h"

static int g_checks = 0;

static void checkTrue(bool cond, const char *name)
{
	++g_checks;
	if (!cond)
	{
		fprintf(stderr, "FAIL: %s\n", name);
		assert(cond);
	}
}

static bool hasErrorCode(const std::vector<DcError> &errs, DcErrorCode code, const char *field)
{
	for (size_t i = 0; i < errs.size(); ++i)
	{
		if (errs[i].code == code && std::string(errs[i].field ? errs[i].field : "") == field)
		{
			return true;
		}
	}
	return false;
}

static DebugConfig makeBaseWaveCfg(uint8_t waveType)
{
	DebugConfig cfg;
	cfg.cpuId = 0;
	cfg.goMode = DC_GO_AUTO;
	cfg.autoGoCycle = 0;

	PpItem pp;
	pp.ppId = 0;
	pp.addr = 0x00001000u;
	pp.enable = true;
	pp.prio = 4;
	pp.dutyMask = DC_DUTY_INJECT;
	cfg.points.push_back(pp);

	WaveItem w;
	w.waveType = waveType;
	w.targetType = SIT_TYPE_I32;
	w.targetWidth = 4;
	w.amp = 0x000A0000u; /* 10.0 in Q16.16 */
	w.freq = 1u;
	w.freqEnd = 10u;
	w.startCycle = 1u;
	w.endCycle = 1000u;
	w.targetAddr = 0x0000FC88u;
	w.injectMode = DC_INJECT_REPLACE;
	w.ppId = 0;
	w.slot = 0;
	cfg.waves.push_back(w);
	return cfg;
}

int main()
{
	/* 1. waveAmpToText / waveTextToAmp 工程量与 0x 互转 */
	uint32_t q16 = 0;
	checkTrue(DebugConfigCodec::waveTextToAmp("10", q16) && q16 == 0x000A0000u, "amp 10 -> 0x000A0000");
	checkTrue(DebugConfigCodec::waveAmpToText(0x000A0000u) == "10", "amp 0x000A0000 -> 10");

	checkTrue(DebugConfigCodec::waveTextToAmp("1.5", q16) && q16 == 0x00018000u, "amp 1.5 -> 0x00018000");
	checkTrue(DebugConfigCodec::waveAmpToText(0x00018000u) == "1.5", "amp 0x00018000 -> 1.5");

	checkTrue(DebugConfigCodec::waveTextToAmp("-5.25", q16) && q16 == (uint32_t)(-344064), "amp -5.25");
	checkTrue(DebugConfigCodec::waveAmpToText(q16) == "-5.25", "amp -5.25 roundtrip");

	checkTrue(DebugConfigCodec::waveTextToAmp("0", q16) && q16 == 0u, "amp 0 -> 0");
	checkTrue(DebugConfigCodec::waveAmpToText(0u) == "0", "amp 0 text");

	checkTrue(DebugConfigCodec::waveTextToAmp("-32768", q16) && q16 == 0x80000000u, "amp -32768 min");
	checkTrue(DebugConfigCodec::waveAmpToText(0x80000000u) == "-32768", "amp -32768 roundtrip");

	checkTrue(DebugConfigCodec::waveTextToAmp("32767.9999", q16), "amp 32767.9999 valid");
	checkTrue(DebugConfigCodec::waveAmpToText(q16) == "32767.9999", "amp 32767.9999 roundtrip");

	checkTrue(DebugConfigCodec::waveTextToAmp("0x000A0000", q16) && q16 == 0x000A0000u, "amp hex 0x000A0000");
	checkTrue(DebugConfigCodec::waveTextToAmp("0x0000000A", q16) && q16 == 0x0000000Au, "amp hex small");
	{
		uint32_t back = 0;
		const std::string s = DebugConfigCodec::waveAmpToText(0x0000000Au);
		checkTrue(DebugConfigCodec::waveTextToAmp(s, back) && back == 0x0000000Au, "amp small LSB roundtrip");
	}

	/* 非法 / 超限 / 下溢输入拒绝 */
	checkTrue(!DebugConfigCodec::waveTextToAmp("", q16), "reject empty amp");
	checkTrue(!DebugConfigCodec::waveTextToAmp("abc", q16), "reject non-number amp");
	checkTrue(!DebugConfigCodec::waveTextToAmp("32768", q16), "reject 32768 overflow");
	checkTrue(!DebugConfigCodec::waveTextToAmp("-32769", q16), "reject -32769 underflow");
	checkTrue(!DebugConfigCodec::waveTextToAmp("1e-7", q16), "reject nonzero sub-LSB underflow");

	/* 2. encodeWaves / decodeWaves 往返无损 */
	{
		DebugConfig cfg = makeBaseWaveCfg(DC_WAVE_SWEEP);
		cfg.waves[0].amp = 0x000A8000u; /* 10.5 */
		const std::vector<DcRow> rows = DebugConfigCodec::encodeWaves(cfg);
		checkTrue(rows.size() == 1 && rows[0].cells[3] == "10.5", "encodeWaves amp=10.5");

		std::vector<WaveItem> decoded;
		checkTrue(DebugConfigCodec::decodeWaves(rows, decoded), "decodeWaves ok");
		checkTrue(decoded.size() == 1 && decoded[0].amp == 0x000A8000u, "decodeWaves amp exact");
	}

	/* 3. DebugConfigTableModel::errorMessage 聚合查询 */
	{
		DebugConfigTableModel m;
		DcCellError e1 = { 4, 0, 4, "errA" };
		DcCellError e2 = { 4, 0, 4, "errB" };
		DcCellError e3 = { 4, 0, 4, "errA" };
		m.addError(e1);
		m.addError(e2);
		m.addError(e3);
		checkTrue(m.hasError(4, 0, 4), "model hasError");
		checkTrue(m.errorMessage(4, 0, 4) == "errA；errB", "model errorMessage dedup join");
		checkTrue(m.errorMessage(4, 0, 5).empty(), "model errorMessage empty for clean cell");
	}

	/* 4. DebugConfigValidator：阶跃 / 三角 / 扫频校验 */
	{
		DcValidateOptions opts;
		opts.maxWaveFreqHz = 50u;

		/* 阶跃波允许 freq=0, freqEnd=0, endCycle=DC_CYCLE_ALWAYS_VALID */
		DebugConfig stepCfg = makeBaseWaveCfg(DC_WAVE_STEP);
		stepCfg.waves[0].freq = 0u;
		stepCfg.waves[0].freqEnd = 0u;
		stepCfg.waves[0].endCycle = DC_CYCLE_ALWAYS_VALID;
		std::vector<DcError> errs = validateDebugConfig(stepCfg, opts);
		checkTrue(errs.empty(), "step wave freq=0 always_valid ok");

		/* 三角波 50Hz ok, 51Hz 报错 */
		DebugConfig triCfg = makeBaseWaveCfg(DC_WAVE_TRI);
		triCfg.waves[0].freq = 50u;
		triCfg.waves[0].freqEnd = 0u;
		triCfg.waves[0].endCycle = DC_CYCLE_ALWAYS_VALID;
		errs = validateDebugConfig(triCfg, opts);
		checkTrue(errs.empty(), "tri wave 50Hz always_valid ok");

		triCfg.waves[0].freq = 51u;
		errs = validateDebugConfig(triCfg, opts);
		checkTrue(hasErrorCode(errs, DC_E_WAVE_FREQ_INVALID, "freq"), "tri wave 51Hz rejected");

		/* 扫频 1->10 Hz 有限周期 ok；一直有效与超上限报错 */
		DebugConfig sweepCfg = makeBaseWaveCfg(DC_WAVE_SWEEP);
		errs = validateDebugConfig(sweepCfg, opts);
		checkTrue(errs.empty(), "sweep 1..10Hz finite ok");

		sweepCfg.waves[0].endCycle = DC_CYCLE_ALWAYS_VALID;
		errs = validateDebugConfig(sweepCfg, opts);
		checkTrue(hasErrorCode(errs, DC_E_SWEEP_ENDCYCLE_INFINITE, "endCycle"), "sweep always_valid rejected");

		sweepCfg.waves[0].endCycle = 1000u;
		sweepCfg.waves[0].freqEnd = 51u;
		errs = validateDebugConfig(sweepCfg, opts);
		checkTrue(hasErrorCode(errs, DC_E_WAVE_FREQ_INVALID, "freqEnd"), "sweep freqEnd 51Hz rejected");
	}

	printf("U49_CODEC_VALIDATOR_TESTS: %d/%d\n", g_checks, g_checks);
	return 0;
}
