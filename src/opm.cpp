// ---------------------------------------------------------------------------
//	OPM interface
//	Copyright (C) cisc 1998, 2003.
// ---------------------------------------------------------------------------
//	$Id: opm.cpp,v 1.26 2003/08/25 13:53:08 cisc Exp $

#include "headers.h"
#include "misc.h"
#include "opm.h"
#include "fmgeninl.h"

//#define LOGNAME "opm"

namespace FM
{

// ---------------------------------------------------------------------------
//	構築
//
OPM::OPM()
: lfo_(128, 14)
{
	for (int i=0; i<8; i++)
	{
		ch[i].SetChip(&chip);
		ch[i].SetType(typeM);
	}
	// [FmGenEngine] チップは、M1・M2・C1・C2 の順に 8 つずつ計算する。LFO の値は、その途中で
	// 替わる。PM は 24 番目 (チャンネル 8 の C1)、AM は 17 番目 (チャンネル 1 の C1) から新しい
	for (uint i=0; i<32; i++)
		GetOperator(i)->SetLFOOrder(i < 23, i < 16);
}

// ---------------------------------------------------------------------------
//	初期化
//
bool OPM::Init(uint c, uint rf, bool ip)
{
	if (!SetRate(c, rf, ip))
		return false;
	
	Reset();

	SetVolume(0);
	SetChannelMask(0);
	return true;
}

// ---------------------------------------------------------------------------
//	再設定
//
bool OPM::SetRate(uint c, uint r, bool)
{
	clock = c;
	pcmrate = r;
	rate = r;

	RebuildTimeTable();
	
	return true;
}

// ---------------------------------------------------------------------------
//	チャンネルマスクの設定
//
void OPM::SetChannelMask(uint mask)
{
	for (int i=0; i<8; i++)
		ch[i].Mute(!!(mask & (1 << i)));
}

// ---------------------------------------------------------------------------
//	リセット
//
void OPM::Reset()
{
	int i;
	for (i=0x0; i<0x100; i++) SetReg(i, 0);
	SetReg(0x19, 0x80);
	Timer::Reset();
	
	status = 0;
	left_ = right_ = 0;
	
	for (i=0; i<8; i++)
		ch[i].Reset();
}

// ---------------------------------------------------------------------------
//	設定に依存するテーブルの作成
//
void OPM::RebuildTimeTable()
{
	uint fmclock = clock / 64;

	assert(fmclock < (0x80000000 >> FM_RATIOBITS));
	rateratio = ((fmclock << FM_RATIOBITS) + rate/2) / rate;
	SetTimerBase(fmclock, rateratio, 1 << FM_RATIOBITS);
	
//	FM::MakeTimeTable(rateratio);
	chip.SetRatio(rateratio);
}

// ---------------------------------------------------------------------------
//	音量設定
//
void OPM::SetVolume(int db)
{
	db = Min(db, 20);
	if (db > -192)
		fmvolume = int(16384.0 * pow(10, db / 40.0));
	else
		fmvolume = 0;
}

// ---------------------------------------------------------------------------
//	ステータスフラグ設定
//
void OPM::SetStatus(uint bits)
{
	if (!(status & bits))
	{
		status |= bits;
		Intr(true);
	}
}

// ---------------------------------------------------------------------------
//	ステータスフラグ解除
//
void OPM::ResetStatus(uint bits)
{
	if (status & bits)
	{
		status &= ~bits;
		if (!status)
			Intr(false);
	}
}

// ---------------------------------------------------------------------------
//	[FmGenEngine] テストレジスタ。SetReg から分けた
//
void OPM::SetTest(uint data)
{
	regtest = data;		// bit1 は LFO を頭で止める (ClockLFO)
	chip.SetPGHold((data & 8) != 0);	// phase reset
}

// ---------------------------------------------------------------------------
//	レジスタアレイにデータを設定
//
void OPM::SetReg(uint addr, uint data)
{
	if (addr >= 0x100)
		return;
	
	int c = addr & 7;
	switch (addr & 0xff)
	{
	case 0x01:					// TEST
		SetTest(data);
		break;
		
	case 0x08:					// KEYON
		ch[data & 7].KeyControl(data >> 3);
		break;
		
	case 0x10: case 0x11:		// CLKA1, CLKA2
		SetTimerA(addr, data);
		break;

	case 0x12:					// CLKB
		SetTimerB(data);
		break;

	case 0x14:					// CSM, TIMER
		SetTimerControl(data);
		break;
	
	case 0x18:					// LFRQ(lfo freq)
		lfo_.SetFreq(data);
		break;

	case 0x19:					// PMD/AMD
		data & 0x80 ? lfo_.SetPMD(data) : lfo_.SetAMD(data);
		break;

	case 0x1b:					// CT, W(lfo waveform)
		lfo_.SetWave(data);
		break;

								// RL, FB, Connect
	case 0x20: case 0x21: case 0x22: case 0x23:
	case 0x24: case 0x25: case 0x26: case 0x27:
		ch[c].SetFB((data >> 3) & 7);
		ch[c].SetAlgorithm(data & 7);
		pan[c] = (data >> 6) & 3;
		break;
		
								// KC
	case 0x28: case 0x29: case 0x2a: case 0x2b:
	case 0x2c: case 0x2d: case 0x2e: case 0x2f:
		kc[c] = data;
		ch[c].SetKCKF(kc[c], kf[c]);
		break;
		
								// KF
	case 0x30: case 0x31: case 0x32: case 0x33:
	case 0x34: case 0x35: case 0x36: case 0x37:
		kf[c] = data >> 2;
		ch[c].SetKCKF(kc[c], kf[c]);
		break;
		
								// PMS, AMS
	case 0x38: case 0x39: case 0x3a: case 0x3b:
	case 0x3c: case 0x3d: case 0x3e: case 0x3f:
		ch[c].SetMS((data << 4) | (data >> 4));
		break;
	
	case 0x0f:			// NE/NFRQ (noise)
		noise_.SetFreq(data);
		noiseon_ = (data & 0x80) != 0;
		break;
		
	default:
		if (addr >= 0x40)
			OPM::SetParameter(addr, data);
		break;
	}
}


//	[FmGenEngine] 追加。SetParameter から分けた
Operator* OPM::GetOperator(uint slot)
{
	const static uint8 slottable[4] = { 0, 2, 1, 3 };
	return &ch[slot & 7].op[slottable[(slot >> 3) & 3]];
}

// ---------------------------------------------------------------------------
//	パラメータセット
//
void OPM::SetParameter(uint addr, uint data)
{
	const static uint8 sltable[16] = 
	{
		  0,   4,   8,  12,  16,  20,  24,  28,
		 32,  36,  40,  44,  48,  52,  56, 124,
	};
	Operator* op = GetOperator(addr & 0x1f);

	switch ((addr >> 5) & 7)
	{
	case 2:	// 40-5F DT1/MULTI
		op->SetDT((data >> 4) & 0x07);
		op->SetMULTI(data & 0x0f);
		break;
		
	case 3: // 60-7F TL
		// [FmGenEngine] CSM の間も、すぐに反映する
		op->SetTL(data & 0x7f, false);
		break;
		
	case 4: // 80-9F KS/AR
		op->SetKS((data >> 6) & 3);
		op->SetAR((data & 0x1f) * 2);
		break;
		
	case 5: // A0-BF DR/AMON(D1R/AMS-EN)
		op->SetDR((data & 0x1f) * 2);
		op->SetAMON((data & 0x80) != 0);
		break;
		
	case 6: // C0-DF SR(D2R), DT2
		op->SetSR((data & 0x1f) * 2);
		op->SetDT2((data >> 6) & 3);
		break;
		
	case 7:	// E0-FF SL(D1L)/RR
		op->SetSL(sltable[(data >> 4) & 15]);
		op->SetRR((data & 0x0f) * 4 + 2);
		break;
	}
}

//	[FmGenEngine] LFO と乱数器を、チップの ticks サンプル分だけ進める。元の LFO は 8 サンプルごと
void OPM::ClockLFO(uint ticks)
{
	for (; ticks>0; ticks--)
	{
		noise_.Clock();
		lfo_.Clock(noise_, (regtest & 2) != 0);
	}
	chip.SetLFO(lfo_.GetPM(), lfo_.GetAM() >> 7);
}

// ---------------------------------------------------------------------------
//	[FmGenEngine] 追加。DAC (YM3012) に送る、指数 3 ビット・仮数 10 ビットの形にする。
//	大きい音ほど、下の桁が落ちる。その前の足し算は 18 ビットで、越えると符号が反転する
//
static inline int ToDAC(int s)
{
	s = int(uint(s) << 14) >> 14;
	s = Limit(s, 0x7fff, -0x8000);
	int a = s < 0 ? ~s : s;
	int shift = 0;
	while ((a >> shift) > 0x1ff)
		shift++;
	return s & -(1 << shift);
}

// ---------------------------------------------------------------------------
//	合成 (stereo)
//
void OPM::Mix(Sample* buffer, int nsamples)
{
	// [FmGenEngine] CSM の鍵が変わる所で区切る
	while (nsamples > 0)
	{
		bool held = IsCSMKey();
		int n = BeginBlock(nsamples);
		if (held || IsCSMKey())
		{
			for (int i=0; i<8; i++)
				ch[i].SetCSMKey(IsCSMKey(), false);
		}
		MixBlock(buffer, n);
		EndBlock(n);
		buffer += n * 2;
		nsamples -= n;
	}
}

//	[FmGenEngine] チップは 32 個のオペレータを M1・M2・C1・C2 の順に、それぞれチャンネル 1 から
//	足していき、左右を半サンプルずらして DAC に送る。和を区切る位置は、右が最後の 1 つ
//	(チャンネル 8 の C2) の手前、左が 16 番目 (チャンネル 8 の M2) の手前になる。区切りより
//	後ろの分は、次のサンプルに入る
void OPM::MixBlock(Sample* buffer, int nsamples)
{
	// bit 0 - active, bit 1 - lfo
	int active[8];
	int any = 0;
	for (int i=0; i<8; i++)
		any |= active[i] = ch[i].Prepare();
	if (noiseon_)
		any |= active[7] |= 1;

	if (!(any & 1))
	{
		// 鳴っていない間も、EG の時計と LFO とノイズ、OPP の TL の動きは進む
		uint ticks = chip.Skip(nsamples);
		ClockLFO(ticks);
		ClockLevel(ticks);
		left_ = right_ = 0;
		return;
	}

	Sample* limit = buffer + nsamples * 2;
	for (Sample* dest = buffer; dest < limit; dest+=2)
	{
		chip.Clock();
		ClockLFO(chip.GetTicks());
		ClockLevel(chip.GetTicks());

		ISample l = left_, r = right_;
		left_ = right_ = 0;
		for (int i=0; i<8; i++)
		{
			if (!(active[i] & 1))
				continue;
			if (i == 7 && noiseon_)
				any & 2 ? ch[i].CalcLN(noise_.GetBit()) : ch[i].CalcN(noise_.GetBit());
			else
				any & 2 ? ch[i].CalcL() : ch[i].Calc();
			if (pan[i] & 1)
			{
				l += ch[i].OutM1();
				(i == 7 ? left_ : l) += ch[i].OutM2();
				left_ += ch[i].OutC1() + ch[i].OutC2();
			}
			if (pan[i] & 2)
			{
				r += ch[i].OutM1() + ch[i].OutM2() + ch[i].OutC1();
				(i == 7 ? right_ : r) += ch[i].OutC2();
			}
		}
		StoreSample(dest[0], (ToDAC(l) * fmvolume) >> 14);
		StoreSample(dest[1], (ToDAC(r) * fmvolume) >> 14);
	}
}

}	// namespace FM

