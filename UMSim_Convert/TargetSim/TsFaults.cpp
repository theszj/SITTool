#include "TsFaults.h"

namespace ts
{

FaultSwitches::FaultSwitches()
{
	reset();
}

void FaultSwitches::reset(int bpLimitDefault)
{
	dropRate.store(0);
	stopTxAfterSec.store(0);
	corruptCfg.store((int)FaultCorruptOff);
	bpLimit.store(clampBpLimit(bpLimitDefault));
	missPp.store(0);
	nvmHalfWrite.store(false);
	noAck.store(0);
	wrongSeq.store(false);
	ackDelayMs.store(0);
}

void FaultSwitches::apply(int dropRatePct, int stopTxSec, int corruptMode, int bpLimitVal,
						  uint32_t missMask, bool halfWrite, int noAckMode, bool wrongSeqOn,
						  int ackDelay)
{
	dropRate.store(dropRatePct < 0 ? 0 : (dropRatePct > 100 ? 100 : dropRatePct));
	stopTxAfterSec.store(stopTxSec < 0 ? 0 : stopTxSec);
	corruptCfg.store((corruptMode < 0 || corruptMode > (int)FaultCorruptLen) ? 0 : corruptMode);
	bpLimit.store(clampBpLimit(bpLimitVal));
	missPp.store(missMask);
	nvmHalfWrite.store(halfWrite);
	noAck.store((noAckMode < kFaultNoAckAll || noAckMode > 16) ? 0 : noAckMode);
	wrongSeq.store(wrongSeqOn);
	ackDelayMs.store(ackDelay < 0 ? 0 : ackDelay);
}

int FaultSwitches::clampBpLimit(int v)
{
	if (v < 0)
	{
		return 0;
	}
	if (v > kFaultBpLimitMax)
	{
		return kFaultBpLimitMax;
	}
	return v;
}

} /* namespace ts */
