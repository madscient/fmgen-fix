// ---------------------------------------------------------------------------
//	YM2164 (OPP)
//	fmgen 0.08 (Copyright (C) cisc 1998, 2003) への追加実装。
//	fmgen 本体と同じ利用条件に従う (リポジトリ直下の readme.txt を参照)。
// ---------------------------------------------------------------------------

#include "headers.h"
#include "misc.h"
#include "opp.h"

namespace FM
{

//	チップは TL の整数の部分だけを比べるので、大きくなる向きは目標の 7/8 段上で止まる
OPP::OPP()
: ramp_(7)
{
	SetTimerBScale(2);
}

void OPP::Reset()
{
	fill_ = false;
	ramp_.Reset();
	OPM::Reset();
}

void OPP::SetReg(uint addr, uint data)
{
	if (fill_ && (addr < 0x08 || addr >= 0x20))
		return;

	if (addr < 0x08)
	{
		ramp_.SetSpeed(addr, data);
	}
	else if (addr == 0x09)
	{
		SetTest(data);
		if ((data & 0x10) && !fill_)
		{
			for (uint i=0; i<0x08; i++)
				SetReg(i, 0xff);
			for (uint i=0x20; i<0x100; i++)
				SetReg(i, 0xff);
		}
		fill_ = (data & 0x10) != 0;
	}
	else if ((addr & ~0x1fu) == 0x60)
	{
		uint slot = addr & 0x1f;
		if (ramp_.SetTL(slot, data))
			GetOperator(slot)->SetLevel(ramp_.GetLevel(slot));
	}
	else
	{
		OPM::SetReg(addr, data);
	}
}

void OPP::ClockLevel(uint ticks)
{
	for (; ticks>0; ticks--)
		ramp_.Clock([this](uint slot, uint level) { GetOperator(slot)->SetLevel(level); });
}

}	// namespace FM
