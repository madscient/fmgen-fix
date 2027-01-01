// ---------------------------------------------------------------------------
//	FM sound generator common timer module
//	Copyright (C) cisc 1998, 2000.
// ---------------------------------------------------------------------------
//	$Id: fmtimer.cpp,v 1.1 2000/09/08 13:45:56 cisc Exp $

#include "headers.h"
#include "fmtimer.h"

using namespace FM;

// ---------------------------------------------------------------------------
//	タイマー制御
//
void Timer::SetTimerControl(uint data)
{
	uint tmp = regtc ^ data;
	regtc = uint8(data);
	
	if (data & 0x10) 
		ResetStatus(1);
	if (data & 0x20) 
		ResetStatus(2);

	if (tmp & 0x01)
	{
		timera_count = (data & 1) ? timera : 0;
		// [FmGenEngine] 追加。始動でも、あふれと同じようにキーオンする。動いている間に
		// CSM のビットだけを立てたときは、次のあふれまで待つ
		if ((data & 1) && IsCSM())
			csm_pending_ = true;
	}
	if (tmp & 0x02)
		timerb_count = (data & 2) ? timerb : 0;
}

// ---------------------------------------------------------------------------
//	タイマーA 周期設定
//
void Timer::SetTimerA(uint addr, uint data)
{
	regta[addr & 1] = uint8(data);
	timera = (1024 - ((regta[0] << 2) + (regta[1] & 3))) * timer_step;
}

// ---------------------------------------------------------------------------
//	タイマーB 周期設定
//
void Timer::SetTimerB(uint data)
{
	regtb = uint8(data);
	timerb = (256 - data) * timer_step * timerb_scale_;
}

// ---------------------------------------------------------------------------
//	タイマー時間処理
//	[FmGenEngine] a と b は、タイマー A と B の単位で測った経過時間
//
bool Timer::Advance(long long a, long long b)
{
	bool event = false;

	if (timera_count)
	{
		long long count = timera_count - a;
		if (count <= 0)
		{
			event = true;
			if (IsCSM())
				csm_pending_ = true;

			while (count <= 0)
				count += timera;

			if (regtc & 4)
				SetStatus(1);
		}
		timera_count = int32(count);
	}
	if (timerb_count)
	{
		long long count = timerb_count - b;
		if (count <= 0)
		{
			event = true;
			while (count <= 0)
				count += timerb;

			if (regtc & 8)
				SetStatus(2);
		}
		timerb_count = int32(count);
	}
	return event;
}

bool Timer::Count(int32 us)
{
	return in_mix_ ? false : Advance((long long)us << 16, (long long)us << 12);
}

// ---------------------------------------------------------------------------
//	次にタイマーが発生するまでの時間を求める
//
int32 Timer::GetNextEvent()
{
	uint32 ta = ((timera_count + 0xffff) >> 16) - 1;
	uint32 tb = ((timerb_count + 0xfff) >> 12) - 1;
	return (ta < tb ? ta : tb) + 1;
}

// ---------------------------------------------------------------------------
//	タイマー基準値設定
//
void Timer::SetTimerBase(uint clock, uint ratio, uint unit)
{
	clock_ = clock;
	ratio_ = ratio;
	unit_ = unit;
	UpdateStep();
}

//	[FmGenEngine] 追加。タイマー A の 1 カウントは 1 サンプル、B は 16 サンプル
void Timer::UpdateStep()
{
	timer_step = in_mix_ ? int32(unit_ * 16) : int32(1000000. * 65536 / clock_);
}

void Timer::SetTimerInMix(bool on)
{
	in_mix_ = on;
	UpdateStep();
	SetTimerA(0, regta[0]);
	SetTimerB(regtb);
	timera_count = regtc & 1 ? timera : 0;
	timerb_count = regtc & 2 ? timerb : 0;
}

// ---------------------------------------------------------------------------
//	[FmGenEngine] 追加。CSM の鍵が変わる所で、合成を区切る
//
int Timer::BeginBlock(int nsamples)
{
	csm_key_ = csm_pending_ && IsCSM();
	csm_pending_ = false;
	if (csm_key_)
		return 1;
	if (in_mix_ && timera_count && IsCSM())
	{
		int step = ratio_ * 16;
		int left = (timera_count + step - 1) / step;
		if (left < nsamples)
			return left;
	}
	return nsamples;
}

void Timer::EndBlock(int nsamples)
{
	if (in_mix_)
		Advance((long long)ratio_ * 16 * nsamples, (long long)ratio_ * nsamples);
}
