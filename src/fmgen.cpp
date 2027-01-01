// ---------------------------------------------------------------------------
//	FM Sound Generator - Core Unit
//	Copyright (C) cisc 1998, 2003.
// ---------------------------------------------------------------------------
//	$Id: fmgen.cpp,v 1.49 2003/09/02 14:51:04 cisc Exp $
// ---------------------------------------------------------------------------
//	参考:
//		FM sound generator for M.A.M.E., written by Tatsuyuki Satoh.
//
// 	謎:
//		OPNB の CSM モード(仕様がよくわからない)
//
//	制限:
//		・AR!=31 で SSGEC を使うと波形が実際と異なる可能性あり
//
//	謝辞:
//		Tatsuyuki Satoh さん(fm.c)
//		Hiromitsu Shioya さん(ADPCM-A)
//		DMP-SOFT. さん(OPNB)
//		KAJA さん(test program)
//		ほか掲示板等で様々なご助言，ご支援をお寄せいただいた皆様に
// ---------------------------------------------------------------------------

#include "headers.h"
#include "misc.h"
#include "fmgen.h"
#include "fmgeninl.h"
#include "opmpitch.h"

#define LOGNAME "fmgen"

// ---------------------------------------------------------------------------

#define FM_EG_BOTTOM 0x3ff	// [FmGenEngine] 955 から変更。チップの EG の端の値

// ---------------------------------------------------------------------------
//	Table/etc
//
namespace FM
{
	const uint8 Operator::notetable[128] =
	{
		 0,  0,  0,  0,  0,  0,  0,  1,  2,  3,  3,  3,  3,  3,  3,  3, 
		 4,  4,  4,  4,  4,  4,  4,  5,  6,  7,  7,  7,  7,  7,  7,  7, 
		 8,  8,  8,  8,  8,  8,  8,  9, 10, 11, 11, 11, 11, 11, 11, 11, 
		12, 12, 12, 12, 12, 12, 12, 13, 14, 15, 15, 15, 15, 15, 15, 15, 
		16, 16, 16, 16, 16, 16, 16, 17, 18, 19, 19, 19, 19, 19, 19, 19, 
		20, 20, 20, 20, 20, 20, 20, 21, 22, 23, 23, 23, 23, 23, 23, 23, 
		24, 24, 24, 24, 24, 24, 24, 25, 26, 27, 27, 27, 27, 27, 27, 27, 
		28, 28, 28, 28, 28, 28, 28, 29, 30, 31, 31, 31, 31, 31, 31, 31, 
	};
	
	const int8 Operator::dttable[256] =
	{
		  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
		  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
		  0,  0,  0,  0,  2,  2,  2,  2,  2,  2,  2,  2,  4,  4,  4,  4,
		  4,  6,  6,  6,  8,  8,  8, 10, 10, 12, 12, 14, 16, 16, 16, 16,
		  2,  2,  2,  2,  4,  4,  4,  4,  4,  6,  6,  6,  8,  8,  8, 10,
		 10, 12, 12, 14, 16, 16, 18, 20, 22, 24, 26, 28, 32, 32, 32, 32,
		  4,  4,  4,  4,  4,  6,  6,  6,  8,  8,  8, 10, 10, 12, 12, 14,
		 16, 16, 18, 20, 22, 24, 26, 28, 32, 34, 38, 40, 44, 44, 44, 44,
		  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
		  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,
		  0,  0,  0,  0, -2, -2, -2, -2, -2, -2, -2, -2, -4, -4, -4, -4,
		 -4, -6, -6, -6, -8, -8, -8,-10,-10,-12,-12,-14,-16,-16,-16,-16,
		 -2, -2, -2, -2, -4, -4, -4, -4, -4, -6, -6, -6, -8, -8, -8,-10,
		-10,-12,-12,-14,-16,-16,-18,-20,-22,-24,-26,-28,-32,-32,-32,-32,
		 -4, -4, -4, -4, -4, -6, -6, -6, -8, -8, -8,-10,-10,-12,-12,-14,
		-16,-16,-18,-20,-22,-24,-26,-28,-32,-34,-38,-40,-44,-44,-44,-44,
	};

	const int Operator::ssgenvtable[8][2][3][2] =
	{
		1, 1,  1, 1,  1, 1,		// 08 
		0, 1,  1, 1,  1, 1,		// 08 56~
		0, 1,  2, 0,  2, 0,		// 09
		0, 1,  2, 0,  2, 0,		// 09
		1,-1,  0, 1,  1,-1,		// 10
		0, 1,  1,-1,  0, 1,		// 10 60~
		1,-1,  0, 0,  0, 0,		// 11
		0, 1,  0, 0,  0, 0,		// 11 60~
		2,-1,  2,-1,  2,-1,		// 12
		1,-1,  2,-1,  2,-1,		// 12 56~
		1,-1,  0, 0,  0, 0,		// 13
		1,-1,  0, 0,  0, 0,		// 13
		0, 1,  1,-1,  0, 1,		// 14
		1,-1,  0, 1,  1,-1,		// 14 60~
		0, 1,  2, 0,  2, 0,		// 15
		1,-1,  2, 0,  2, 0,		// 15 60~
	};

	// fixed equasion-based tables
	// [FmGenEngine] pmtable は OPNA だけにした。OPM の揺れは opmpitch.h で計算する
	int		pmtable[8][FM_LFOENTS];
	uint	amtable[2][4][FM_LFOENTS];

	static bool tablemade = false;
}

namespace FM
{

// ---------------------------------------------------------------------------
//	テーブル作成
//
void MakeLFOTable()
{
	if (tablemade)
		return;

	tablemade = true;
	
	int i;

	static const double pms[8] =
	{
		0, 1/360., 2/360., 3/360.,  4/360.,  6/360., 12/360.,  24/360.,	// OPNA
	};
	//		 3		 6,      12      30       60       240      420		/ 720
	//	1.000963
	//	lfofref[level * max * wave];
	//	pre = lfofref[level][pms * wave >> 8];
	static const uint8 amt[2][4] = 
	{
		{ 31, 6, 4, 3 }, // OPNA
		{ 31, 2, 1, 0 }, //	OPM
	};
	
	for (i=0; i<8; i++)
	{
		double pmb = pms[i];
		for (int j=0; j<FM_LFOENTS; j++)
		{
			double w = 0.6 * pmb * sin(2 * j * 3.14159265358979323846 / FM_LFOENTS) + 1;
			pmtable[i][j] = int(0x10000 * (w - 1));
		}
	}
	for (int type = 0; type < 2; type++)
	{
		for (i=0; i<4; i++)
		{
			for (int j=0; j<FM_LFOENTS; j++)
			{
				amtable[type][i][j] = (((j * 4) >> amt[type][i]) * 2) << 2;
			}
		}
	}
}


// ---------------------------------------------------------------------------
//	チップ内で共通な部分
//
Chip::Chip()
: ratio_(0), aml_(0), pml_(0), optype_(typeN)
{
}

//	クロック・サンプリングレート比に依存するテーブルを作成
void Chip::SetRatio(uint ratio)
{
	if (ratio_ != ratio)
	{
		ratio_ = ratio;
		MakeTable();
	}
}

void Chip::MakeTable()
{
	int h, l;
	
	// PG Part
	static const float dt2lv[4] = { 1.f, 1.414f, 1.581f, 1.732f };
	for (h=0; h<4; h++)
	{
		assert(2 + FM_RATIOBITS - FM_PGBITS >= 0);
		double rr = dt2lv[h] * double(ratio_) / (1 << (2 + FM_RATIOBITS - FM_PGBITS));
		for (l=0; l<16; l++)
		{
			int mul = l ? l * 2 : 1;
			multable_[h][l] = uint(mul * rr);
		}
	}
}


// ---------------------------------------------------------------------------
//	Operator
//
bool FM::Operator::tablehasmade = false;
uint FM::Operator::sinetable[1024];
int32 FM::Operator::cltable[FM_CLENTS];

//	構築
FM::Operator::Operator()
: chip_(0)
{
	if (!tablehasmade)
		MakeTable();

	// EG Part
	ar_ = dr_ = sr_ = rr_ = key_scale_rate_ = 0;
	ams_ = amtable[0][0];
	mute_ = false;
	tl_out_ = false;
	ssg_type_ = 0;

	// PG Part
	multiple_ = 0;
	detune_ = 0;
	detune2_ = 0;

	// LFO
	ms_ = 0;
	
//	Reset();
}

//	初期化
void FM::Operator::Reset()
{
	// EG part
	tl_ = tl_latch_ = 127 * 8;
	ShiftPhase(off);
	ssg_phase_ = 0;
	keys_ = 0;			// [FmGenEngine] 追加
	keyon_ = false;
	eg_hold_ = false;

	// PG part
	pg_count_ = 0;

	// OP part
	out_ = out2_ = 0;

	param_changed_ = true;
	PARAMCHANGE(0);
}

void Operator::MakeTable()
{
	// 対数テーブルの作成
	assert(FM_CLENTS >= 256);

	int* p = cltable;
	int i;
	for (i=0; i<256; i++)
	{
		int v = int(floor(pow(2., 13. - i / 256.)));
		v = (v + 2) & ~3;
		*p++ = v;
		*p++ = -v;
	}
	while (p < cltable + FM_CLENTS)
	{
		*p++ = p[-512] / 2;
	}

//	for (i=0; i<13*256; i++)
//		printf("%4d, %d, %d\n", i, cltable[i*2], cltable[i*2+1]);

	// サインテーブルの作成
	double log2 = log(2.);
	for (i=0; i<FM_OPSINENTS/2; i++)
	{
		double r = (i * 2 + 1) * FM_PI / FM_OPSINENTS;
		double q = -256 * log(sin(r)) / log2;
		uint s = (int) (floor(q + 0.5)) + 1;
//		printf("%d, %d\n", s, cltable[s * 2] / 8);
		sinetable[i]                  = s * 2 ;
		sinetable[FM_OPSINENTS / 2 + i] = s * 2 + 1;
	}

	::FM::MakeLFOTable();

	tablehasmade = true;
}



//	[FmGenEngine] 追加。OPM 系の音程を設定
inline void FM::Operator::SetPitch(int pitch)
{
	pitch_ = pitch; param_changed_ = true;
	PARAMCHANGE(1);
}

//	[FmGenEngine] 追加。OPM 系の音程に、LFO の揺れ pm を足す。DT1 と KSR を決めるキーコードも、
//	揺れを足した後の音程から取る。
//	チップの位相は 2^20 で 1 周、MUL は 0.5 倍を表すために 2 倍で持ち、後で半分にする。
//	その切り捨てまで合わせてから、fmgen の単位 (2^(20+PGBITS) で 1 周) に直す
void FM::Operator::SetPM(int pm)
{
	pm_ = pm;
	int pitch = OPMPitch::Add(pitch_, pm, detune2_);
	bn_ = OPMPitch::KeyCode(pitch);
	uint step = (OPMPitch::Step(pitch) + dttable[detune_ + bn_] / 2) & 0x1ffff;
	step = step * (multiple_ ? multiple_ * 2 : 1) >> 1;
	pg_diff_ = step * (chip_->GetRatio() << (FM_PGBITS - FM_RATIOBITS));
	key_scale_rate_ = bn_ >> (3-ks_);
}

//	[FmGenEngine] 追加
void FM::Operator::SetLevel(uint level)
{
	tl_ = tl_latch_ = level;
	tl_out_ = mute_ ? 0x3ff : tl_;
	EGUpdate();
}

//	[FmGenEngine] 追加。今の段階の速さを、今の KSR で決め直す
void FM::Operator::UpdateEGRate()
{
	switch (eg_phase_)
	{
	case attack:
		SetEGRate(ar_ ? Min(63, ar_ + key_scale_rate_) : 0);
		break;
	case decay:
		SetEGRate(dr_ ? Min(63, dr_ + key_scale_rate_) : 0);
		break;
	case sustain:
		SetEGRate(sr_ ? Min(63, sr_ + key_scale_rate_) : 0);
		break;
	case release:
		SetEGRate(Min(63, rr_ + key_scale_rate_));
		break;
	}
}


//	準備
void Operator::Prepare()
{
	if (param_changed_)
	{
		param_changed_ = false;
		//	PG Part
		if (type_ == typeM)
		{
			SetPM(ms_ & 7 ? pm_ : 0);
		}
		else
		{
			pg_diff_ = (dp_ + dttable[detune_ + bn_]) * chip_->GetMulValue(detune2_, multiple_);
			pg_diff_lfo_ = pg_diff_ >> 11;
			key_scale_rate_ = bn_ >> (3-ks_);
		}

		// EG Part
		tl_out_ = mute_ ? 0x3ff : tl_;
		
		if (eg_phase_ == decay)
			eg_level_on_next_phase_ = sl_ * 8;
		UpdateEGRate();

		// SSG-EG
		if (ssg_type_ && (eg_phase_ != release))
		{
			int m = ar_ >= ((ssg_type_ == 8 || ssg_type_ == 12) ? 56 : 60);

			assert(0 <= ssg_phase_ && ssg_phase_ <= 2);
			const int* table = ssgenvtable[ssg_type_ & 7][m][ssg_phase_];

			ssg_offset_ = table[0] * 0x200;
			ssg_vector_ = table[1];
		}
		// LFO
		ams_ = amtable[type_][amon_ ? (ms_ >> 4) & 3 : 0];
		EGUpdate();

		dbgopout_ = 0;
	}
}
//	envelop の eg_phase_ 変更
void Operator::ShiftPhase(EGPhase nextphase)
{
	switch (nextphase)
	{
	case attack:		// Attack Phase
		tl_ = tl_latch_;
		if (ssg_type_)
		{
			ssg_phase_ = ssg_phase_ + 1;
			if (ssg_phase_ > 2)
				ssg_phase_ = 1;
			
			int m = ar_ >= ((ssg_type_ == 8 || ssg_type_ == 12) ? 56 : 60);

			assert(0 <= ssg_phase_ && ssg_phase_ <= 2);
			const int* table = ssgenvtable[ssg_type_ & 7][m][ssg_phase_];

			ssg_offset_ = table[0] * 0x200;
			ssg_vector_ = table[1];
		}
		// [FmGenEngine] 62 以上なら一度に最大にする。次の段階には EGCalc で移る (SSG-EG は元のまま)
		if ((ar_ + key_scale_rate_) < 62 || !ssg_type_)
		{
			SetEGRate(ar_ ? Min(63, ar_ + key_scale_rate_) : 0);
			if (eg_rate_ >= 62)
				eg_level_ = 0;
			eg_phase_ = attack;
			break;
		}
	case decay:			// Decay Phase
		eg_level_ = 0;
		if (sl_)
		{
			eg_level_on_next_phase_ = ssg_type_ ? Min(sl_ * 8, 0x200) : sl_ * 8;

			SetEGRate(dr_ ? Min(63, dr_ + key_scale_rate_) : 0);
			eg_phase_ = decay;
			break;
		}
	case sustain:		// Sustain Phase
		// [FmGenEngine] SL を行き過ぎた分は戻さない (SSG-EG は元のまま)
		if (ssg_type_)
			eg_level_ = sl_ * 8;
		eg_level_on_next_phase_ = ssg_type_ ? 0x200 : 0x400;

		SetEGRate(sr_ ? Min(63, sr_ + key_scale_rate_) : 0);
		eg_phase_ = sustain;
		break;
	
	case release:		// Release Phase
		if (ssg_type_)
		{
			eg_level_ = eg_level_ * ssg_vector_ + ssg_offset_;
			ssg_vector_ = 1;
			ssg_offset_ = 0;
		}
		if (eg_phase_ == attack || (eg_level_ < FM_EG_BOTTOM)) //0x400/* && eg_phase_ != off*/))
		{
			eg_level_on_next_phase_ = 0x400;
			SetEGRate(Min(63, rr_ + key_scale_rate_));
			eg_phase_ = release;
			break;
		}
	case off:			// off
	default:
		eg_level_ = FM_EG_BOTTOM;
		eg_level_on_next_phase_ = FM_EG_BOTTOM;
		EGUpdate();
		SetEGRate(0);
		eg_phase_ = off;
		break;
	}
}

//	Block/F-Num
void Operator::SetFNum(uint f)
{
	dp_ = (f & 2047) << ((f >> 11) & 7);
	bn_ = notetable[(f >> 7) & 127];
	param_changed_ = true;
	PARAMCHANGE(2);
}

//	１サンプル合成

//	ISample を envelop count (2π) に変換するシフト量
#define IS2EC_SHIFT		((20 + FM_PGBITS) - 13)


// 入力: s = 20+FM_PGBITS = 29
#define Sine(s)	sinetable[((s) >> (20+FM_PGBITS-FM_OPSINBITS))&(FM_OPSINENTS-1)]
#define SINE(s) sinetable[(s) & (FM_OPSINENTS-1)]

inline FM::ISample Operator::LogToLin(uint a)
{
#if 1 // FM_CLENTS < 0xc00		// 400 for TL, 400 for ENV, 400 for LFO.
	return (a < FM_CLENTS) ? cltable[a] : 0;
#else
	return cltable[a];
#endif
}

inline void Operator::EGUpdate()
{
	if (!ssg_type_)
	{
		eg_out_ = Min(tl_out_ + eg_level_, 0x3ff) << (1 + 2);
	}
	else
	{
		eg_out_ = Min(tl_out_ + eg_level_ * ssg_vector_ + ssg_offset_, 0x3ff) << (1 + 2);
	}
}

inline void Operator::SetEGRate(uint rate)
{
	eg_rate_ = rate;
}

//	[FmGenEngine] 追加。EG の時計が count になったときの変化量 (0-8)
//	rate 48 より下は、4 減るごとに進む間隔が倍になる。48 からは毎回進み、4 増えるごとに量が
//	倍になる。どちらも 8 回で一巡し、rate の下位 2 ビットで、多く進む回が決まる (bit n が n 回目)。
//	rate 0・1 は進まない。fast は、48 からの側で見る時計の値
static inline int EGIncrement(uint rate, uint count, uint fast)
{
	static const uint8 slow[4] = { 0xaa, 0xba, 0xee, 0xfe };
	static const uint8 more[4] = { 0x00, 0x11, 0x55, 0x77 };
	if (rate >= 60)
		return 8;
	if (rate >= 48)
		return (1 << ((rate - 48) >> 2)) << ((more[rate & 3] >> (fast & 7)) & 1);
	uint shift = 11 - (rate >> 2);
	if (rate < 2 || (count & ((1 << shift) - 1)))
		return 0;
	return (slow[rate & 3] >> ((count >> shift) & 7)) & 1;
}

//	EG 計算
//	[FmGenEngine] 回数を自分で数えず、チップに 1 つの時計の値 (count) から決める。OPM では使わない
void FM::Operator::EGCalc(uint count)
{
	// 段階を移るかは、時計が進むときに、その時点の設定で決める
	if (eg_phase_ == attack && eg_level_ == 0)
		ShiftPhase(decay);
	// SL は一致だけを見る。通り過ぎた所に SL を書き換えると、そのまま減り続ける
	if (eg_phase_ == decay && !ssg_type_ && eg_level_ >> 4 == eg_level_on_next_phase_ >> 4)
		ShiftPhase(sustain);

	// OPN の時計は 12 ビットで、0 を飛ばして 1〜4095 を回る。rate 2〜7 では、下位のビットが
	// 効く所まで数えない。速い側は、次の値を見る
	uint timer = count % 4095 + 1;
	int inc = EGIncrement(eg_rate_, timer, timer + 1);
	if (!inc)
		return;

	if (eg_phase_ == attack)
	{
		// rate 62 からは、キーオンのときに一度に最大になる。アタックの途中で 62 以上に
		// 変えると、進まなくなる
		if (eg_rate_ < 62)
			eg_level_ -= ((eg_level_ + 1) * inc + 15) >> 4;
		EGUpdate();
	}
	else
	{
		if (!ssg_type_)
		{
			eg_level_ += inc;
			if (eg_phase_ == decay)
			{
				if (eg_level_ >= 0x400)
					ShiftPhase(off);
			}
			else if (eg_level_ >= eg_level_on_next_phase_)
				ShiftPhase(EGPhase(eg_phase_+1));
			EGUpdate();
		}
		else
		{
			eg_level_ += 4 * inc;
			if (eg_level_ >= eg_level_on_next_phase_)
			{
				EGUpdate();
				switch (eg_phase_)
				{
				case decay:
					ShiftPhase(sustain);
					break;
				case sustain:
					ShiftPhase(attack);
					break;
				case release:
					ShiftPhase(off);
					break;
				}
			}
		}
	}
}

inline void FM::Operator::EGStep()
{
	if (eg_hold_)
		return;
	for (uint n = chip_->GetEGTicks(); n > 0; n--)
		EGCalc(chip_->GetEGCount() - n + 1);
}

//	[FmGenEngine] 追加。OPM の EG。段階は 1 サンプルごとに見直し、減衰量は時計の進むサンプルに
//	変わる。その変化量は、見直す前の段階で決まる。出力を計算した後に呼ぶ
inline void FM::Operator::EGStepM()
{
	for (uint n = chip_->GetTicks(); n > 0; n--)
	{
		eg_last_ = eg_level_;
		if (eg_phase_ == off)
			return;

		EGPhase phase = eg_phase_;
		uint rate = eg_rate_;
		bool reached = eg_level_ >> 4 == int(sl_) >> 1;
		if (phase != attack && eg_level_ >= 0x3f0)
		{
			ShiftPhase(off);
			return;
		}
		if (phase == attack ? eg_level_ == 0 : phase == decay && reached)
		{
			eg_phase_ = EGPhase(phase + 1);
			UpdateEGRate();
		}

		// OPM の速い側は、時計のいちばん下の桁だけが、先に次の値になっている
		uint count;
		int inc = chip_->GetEGTime(n - 1, count) ? EGIncrement(rate, count, count ^ 1) : 0;
		if (!inc)
			continue;
		if (phase == attack)
		{
			// rate 62 からは、キーオンのときに一度に最大になる。アタックの途中で 62 以上に
			// 変えると、進まなくなる
			if (rate < 62 && eg_level_)
				eg_level_ -= ((eg_level_ + 1) * inc + 15) >> 4;
		}
		else if (phase != decay || !reached)
			eg_level_ += inc;
		EGUpdate();
	}
}

//	[FmGenEngine] 追加。揺れを、Chip::SetPMV で決めた値にする
inline void FM::Operator::UpdatePM()
{
	int pm = chip_->GetPMV(pmlast_);
	if (pm_ == pm)
		return;
	SetPM(pm);
	UpdateEGRate();
}

//	PG 計算
//	ret:2^(20+PGBITS) / cycle
inline uint32 FM::Operator::PGCalc()
{
	uint32 ret = pg_count_;
	if (chip_->GetPGHold())		// [FmGenEngine] 追加
		pg_count_ = 0;
	pg_count_ += pg_diff_;
	dbgpgout_ = ret;
	return ret;
}

inline uint32 FM::Operator::PGCalcL()
{
	uint32 ret = pg_count_;
	if (chip_->GetPGHold())		// [FmGenEngine] 追加
		pg_count_ = 0;
	if (type_ == typeM)
	{
		UpdatePM();
		pg_count_ += pg_diff_;
	}
	else
		pg_count_ += pg_diff_ + ((pg_diff_lfo_ * chip_->GetPMV()) >> 5);// & -(1 << (2+IS2EC_SHIFT)));
	dbgpgout_ = ret;
	return ret /* + pmv * pg_diff_;*/;
}

//	OP 計算
//	[FmGenEngine] LFO の有無とフィードバックで 4 つに分かれていたものをまとめた
template<bool lfo>
inline FM::ISample FM::Operator::Calc(int mod)
{
	uint32 pg = lfo ? PGCalcL() : PGCalc();
	if (type_ != typeM)
		EGStep();
	int pgin = int(pg >> (20+FM_PGBITS-FM_OPSINBITS)) + mod;
	out2_ = out_;
	out_ = LogToLin(eg_out_ + SINE(pgin) + (lfo ? ams_[type_ == typeM ? chip_->GetAM(amlast_) : chip_->GetAML()] : 0));
	if (type_ == typeM)
		EGStepM();

	dbgopout_ = out_;
	return out_;
}

//	OP (FB) 計算
//	Self Feedback の変調最大 = 4π
template<bool lfo>
inline FM::ISample FM::Operator::CalcFB(uint fb)
{
	return Calc<lfo>(fb < 31 ? (out_ + out2_) >> (fb + 2) : 0);
}

//	[FmGenEngine] OPM のノイズ。減衰量は 4 刻みで効き、AM も掛かる。noise & 1 ? lv : ~lv
//	減衰しきっていても、0 と -8 を取り続ける
template<bool lfo>
inline FM::ISample FM::Operator::CalcN(uint noise)
{
	lfo ? PGCalcL() : PGCalc();

	int eg = (eg_out_ + (lfo ? ams_[chip_->GetAM(amlast_)] : 0)) >> (1 + 2);
	int lv = (0xff - (Min(eg, 0x3ff) >> 2)) << 3;
	out2_ = out_;
	out_ = eg < 0x3fe ? lv ^ ((noise & 1) - 1) : noise & 1 ? 0 : -8;
	EGStepM();

	dbgopout_ = out_;
	return out_;
}

#undef Sine

// ---------------------------------------------------------------------------
//	4-op Channel
//
const uint8 Channel4::fbtable[8] = { 31, 7, 6, 5, 4, 3, 2, 1 };

Channel4::Channel4()
{
	SetAlgorithm(0);
	pms = pmtable[0];
}

// リセット
void Channel4::Reset()
{
	op[0].Reset();
	op[1].Reset();
	op[2].Reset();
	op[3].Reset();
}

//	Calc の用意
int Channel4::Prepare()
{
	op[0].Prepare();
	op[1].Prepare();
	op[2].Prepare();
	op[3].Prepare();
	
	pms = pmtable[op[0].ms_ & 7];
	int key = (op[0].IsOn() | op[1].IsOn() | op[2].IsOn() | op[3].IsOn()) ? 1 : 0;
	int lfo = op[0].ms_ & (op[0].amon_ | op[1].amon_ | op[2].amon_ | op[3].amon_ ? 0x37 : 7) ? 2 : 0;
	return key | lfo;
}

//	F-Number/BLOCK を設定
void Channel4::SetFNum(uint f)
{
	for (int i=0; i<4; i++)
		op[i].SetFNum(f);
}

//	KC/KF を設定
void Channel4::SetKCKF(uint kc, uint kf)
{
	// [FmGenEngine] 音程の計算を opmpitch.h に移した
	int pitch = OPMPitch::FromKC(kc, kf);
	for (int i=0; i<4; i++)
		op[i].SetPitch(pitch);
}

//	[FmGenEngine] 追加。OPM の LFO の値から、チャンネルの揺れを決める。単位は KF
inline void Chip::SetPMV(uint ms)
{
	pmv_[0] = OPMPitch::PM(pm_[0], ms);
	pmv_[1] = OPMPitch::PM(pm_[1], ms);
}

//	[FmGenEngine] 追加。LFO の値から、このチャンネルの揺れを決める
inline void Channel4::SetPMV()
{
	if (op[0].type_ == typeM)
		chip_->SetPMV(op[0].ms_ & 7);
	else
		chip_->SetPMV(pms[chip_->GetPML()]);
}

//	[FmGenEngine] 追加。鍵が入る前に、OPM の LFO の揺れを今の値にする。鳴っていない間は計算を
//	省いているので、古いまま残っている。アタックの速さ (KSR) が、これで決まる
inline void Channel4::UpdatePM()
{
	if (op[0].type_ != typeM || !(op[0].ms_ & 7))
		return;
	SetPMV();
	for (int i=0; i<4; i++)
		op[i].UpdatePM();
}

//	キー制御
void Channel4::KeyControl(uint key)
{
	UpdatePM();
	for (int i=0; i<4; i++)
		op[i].SetKey(Operator::keyreg, (key & (1 << i)) != 0);
}

//	[FmGenEngine] 追加。CSM の鍵
void Channel4::SetCSMKey(bool on, bool hold)
{
	UpdatePM();
	for (int i=0; i<4; i++)
		op[i].SetCSMKey(on, hold);
}

//	アルゴリズムを設定
void Channel4::SetAlgorithm(uint algo)
{
	algo_ = algo;
}

//	合成
//	[FmGenEngine] オペレータの間の遅れを、チップの計算の順に合わせた。
//	チップは 1 サンプルの間に M1・M2・C1・C2 の順に計算し、結果は 2 つ後のオペレータから
//	使える。M1 → M2、C1 → M2、C1 → C2 は間に合わないので、前のサンプルの値を使う。
//	op[] は M1・C1・M2・C2 の順 (OPN では S1・S2・S3・S4)
template<bool lfo, bool noisy>
inline ISample Channel4::CalcAll(uint noise)
{
	if (lfo)
		SetPMV();

	ISample pm1 = op[0].Out(), pc1 = op[1].Out();
	ISample m1 = op[0].CalcFB<lfo>(fb);
	op[0].UpdateKey();
	ISample c1, m2;
	int mod;			// C2 への入力
	switch (algo_)
	{
	case 0:
		c1 = op[1].Calc<lfo>(m1 >> 1);
		m2 = op[2].Calc<lfo>(pc1 >> 1);
		mod = m2 >> 1;
		break;
	case 1:
		c1 = op[1].Calc<lfo>(0);
		m2 = op[2].Calc<lfo>((pm1 + pc1) >> 1);
		mod = m2 >> 1;
		break;
	case 2:
		c1 = op[1].Calc<lfo>(0);
		m2 = op[2].Calc<lfo>(pc1 >> 1);
		mod = (m1 + m2) >> 1;
		break;
	case 3:
		c1 = op[1].Calc<lfo>(m1 >> 1);
		m2 = op[2].Calc<lfo>(0);
		mod = (pc1 + m2) >> 1;
		break;
	case 4:
		c1 = op[1].Calc<lfo>(m1 >> 1);
		m2 = op[2].Calc<lfo>(0);
		mod = m2 >> 1;
		break;
	case 5:
		c1 = op[1].Calc<lfo>(m1 >> 1);
		m2 = op[2].Calc<lfo>(pm1 >> 1);
		mod = m1 >> 1;
		break;
	case 6:
		c1 = op[1].Calc<lfo>(m1 >> 1);
		m2 = op[2].Calc<lfo>(0);
		mod = 0;
		break;
	default:
		c1 = op[1].Calc<lfo>(0);
		m2 = op[2].Calc<lfo>(0);
		mod = 0;
		break;
	}
	ISample c2 = noisy ? op[3].CalcN<lfo>(noise) : op[3].Calc<lfo>(mod);

	outm1_ = algo_ == 7 ? m1 : 0;
	outm2_ = algo_ >= 5 ? m2 : 0;
	outc1_ = algo_ >= 4 ? c1 : 0;
	outc2_ = c2;
	return outm1_ + outm2_ + outc1_ + outc2_;
}

ISample Channel4::Calc()				{ return CalcAll<false, false>(0); }
ISample Channel4::CalcL()				{ return CalcAll<true, false>(0); }
ISample Channel4::CalcN(uint noise)		{ return CalcAll<false, true>(noise); }
ISample Channel4::CalcLN(uint noise)	{ return CalcAll<true, true>(noise); }

}	// namespace FM
