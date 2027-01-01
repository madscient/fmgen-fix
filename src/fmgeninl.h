// ---------------------------------------------------------------------------
//	FM Sound Generator
//	Copyright (C) cisc 1998, 2003.
// ---------------------------------------------------------------------------
//	$Id: fmgeninl.h,v 1.26 2003/06/12 13:14:36 cisc Exp $

#ifndef FM_GEN_INL_H
#define FM_GEN_INL_H

// ---------------------------------------------------------------------------
//	定数その２
//	
#define FM_PI			3.14159265358979323846

#define FM_SINEPRESIS	2			// EGとサイン波の精度の差  0(低)-2(高)


#define FM_OPSINBITS	10
#define FM_OPSINENTS	(1 << FM_OPSINBITS)

#define FM_EGCBITS		18			// eg の count のシフト値
#define FM_LFOCBITS		14

#ifdef FM_TUNEBUILD
 #define FM_PGBITS		2
 #define FM_RATIOBITS	0
#else
 #define FM_PGBITS		9		
 #define FM_RATIOBITS	7			// 8-12 くらいまで？
#endif

#define FM_EGBITS		16

//extern int paramcount[];
//#define PARAMCHANGE(i) paramcount[i]++;
#define PARAMCHANGE(i)

namespace FM
{

// ---------------------------------------------------------------------------
//	Operator
//
//	キーオン
inline void Operator::KeyOn()
{
	if (eg_phase_ == off || eg_phase_ == release)
	{
		if (param_changed_)		// [FmGenEngine] 追加。今の音程の KSR でアタックの速さを決める
			Prepare();
		// [FmGenEngine] 追加。鍵が入るサンプルでは、減衰は進まない
		if (type_ == typeM)
			eg_level_ = eg_last_;
		ssg_phase_ = -1;
		ShiftPhase(attack);
		EGUpdate();
		pg_count_ = 0;
	}
}

//	キーオフ
inline void	Operator::KeyOff()
{
	// [FmGenEngine] 追加。離したサンプルでは、アタックは進まない
	if (type_ == typeM && eg_phase_ == attack)
	{
		eg_level_ = eg_last_;
		EGUpdate();
	}
	ShiftPhase(release);
}

//	[FmGenEngine] 追加。late_ なら、次のサンプルを計算した後に Channel4 が伝える
inline void Operator::SetKey(uint key, bool on)
{
	UpdateKey();
	keys_ = on ? keys_ | key : keys_ & ~key;
	if (!late_)
		UpdateKey();
}

//	[FmGenEngine] 追加。鍵の変化を EG に伝える
inline void Operator::UpdateKey()
{
	bool on = keys_ != 0;
	if (keyon_ == on)
		return;
	keyon_ = on;
	on ? KeyOn() : KeyOff();
}

inline void Operator::SetCSMKey(bool on, bool hold)
{
	eg_hold_ = hold && on && !keys_;
	SetKey(keycsm, on);
}

//	オペレータは稼働中か？
inline int Operator::IsOn()
{
	return eg_phase_ != off || keyon_ != (keys_ != 0) || eg_last_ != eg_level_;
}

//	Detune (0-7)
inline void Operator::SetDT(uint dt)
{
	detune_ = dt * 0x20, param_changed_ = true;
	PARAMCHANGE(4);
}

//	DT2 (0-3)
inline void Operator::SetDT2(uint dt2)
{
	detune2_ = dt2 & 3, param_changed_ = true;
	PARAMCHANGE(5);
}

//	Multiple (0-15)
inline void Operator::SetMULTI(uint mul)	
{ 
	multiple_ = mul, param_changed_ = true;
	PARAMCHANGE(6);
}

//	Total Level (0-127) (0.75dB step)
inline void Operator::SetTL(uint tl, bool csm)
{
	if (!csm)
	{
		tl_ = tl * 8, param_changed_ = true;
		PARAMCHANGE(7);
	}
	tl_latch_ = tl * 8;
}

//	Attack Rate (0-63)
inline void Operator::SetAR(uint ar)
{
	ar_ = ar; 
	param_changed_ = true;
	PARAMCHANGE(8);
}

//	Decay Rate (0-63)
inline void Operator::SetDR(uint dr)
{ 
	dr_ = dr; 
	param_changed_ = true;
	PARAMCHANGE(9);
}

//	Sustain Rate (0-63)
inline void Operator::SetSR(uint sr)		
{ 
	sr_ = sr;
	param_changed_ = true;
	PARAMCHANGE(10);
}

//	Sustain Level (0-127)
inline void Operator::SetSL(uint sl)		
{ 
	sl_ = sl; 
	param_changed_ = true;
	PARAMCHANGE(11);
}

//	Release Rate (0-63)
inline void Operator::SetRR(uint rr)		
{ 
	rr_ = rr; 
	param_changed_ = true;
	PARAMCHANGE(12);
}

//	Keyscale (0-3)
inline void Operator::SetKS(uint ks)		
{ 
	ks_ = ks; 
	param_changed_ = true; 
	PARAMCHANGE(13);
}

//	SSG-type Envelop (0-15)
inline void Operator::SetSSGEC(uint ssgec)	
{ 
	if (ssgec & 8)
		ssg_type_ = ssgec; 
	else
		ssg_type_ = 0;
}

inline void Operator::SetAMON(bool amon)		
{ 
	amon_ = amon;  
	param_changed_ = true;
	PARAMCHANGE(14);
}

inline void Operator::Mute(bool mute)
{
	mute_ = mute;
	param_changed_ = true;
	PARAMCHANGE(15);
}

inline void Operator::SetMS(uint ms)
{
	ms_ = ms;
	param_changed_ = true;
	PARAMCHANGE(16);
}

// ---------------------------------------------------------------------------
//	4-op Channel

//	オペレータの種類 (LFO) を設定
inline void Channel4::SetType(OpType type)
{
	for (int i=0; i<4; i++)
		op[i].type_ = type;
	op[0].late_ = type == typeM;	// [FmGenEngine] 追加
}

//	セルフ・フィードバックレートの設定 (0-7)
inline void Channel4::SetFB(uint feedback)
{
	fb = fbtable[feedback];
}

//	OPNA 系 LFO の設定
inline void Channel4::SetMS(uint ms)
{
	op[0].SetMS(ms);
	op[1].SetMS(ms);
	op[2].SetMS(ms);
	op[3].SetMS(ms);
}

//	チャンネル・マスク
inline void Channel4::Mute(bool m)
{
	for (int i=0; i<4; i++)
		op[i].Mute(m);
}

//	内部パラメータを再計算
inline void Channel4::Refresh()
{
	for (int i=0; i<4; i++)
		op[i].param_changed_ = true;
	PARAMCHANGE(3);
}

inline void Channel4::SetChip(Chip* chip)
{
	chip_ = chip;
	for (int i=0; i<4; i++)
		op[i].SetChip(chip);
}

// ---------------------------------------------------------------------------
//
//
inline void StoreSample(Sample& dest, ISample data)
{
	if (sizeof(Sample) == 2)
		dest = (Sample) Limit(dest + data, 0x7fff, -0x8000);
	else
		dest += data;
}


// ---------------------------------------------------------------------------
//	AM のレベルを設定
inline void Chip::SetAML(uint l)
{
	aml_ = l & (FM_LFOENTS - 1);
}

//	PM のレベルを設定
inline void Chip::SetPML(uint l)
{
	pml_ = l & (FM_LFOENTS - 1);
}

// ---------------------------------------------------------------------------
//	[FmGenEngine] 追加。チップの時間を進める。EG の時計は、チップの 3 サンプルで 1 進む
inline void Chip::Clock()
{
	pos_ += ratio_;
	ticks_ = pos_ >> FM_RATIOBITS;
	pos_ &= (1 << FM_RATIOBITS) - 1;

	eg_ticks_ = 0;
	for (uint n = ticks_; n > 0; n--)
	{
		if (++eg_div_ == 3)
		{
			eg_div_ = 0;
			eg_count_++;
			eg_ticks_++;
		}
	}
}

inline bool Chip::GetEGTime(uint back, uint& count)
{
	int pos = int(eg_div_) - int(back);
	count = eg_count_ - (pos < 0 ? (2 - pos) / 3 : 0);
	return pos % 3 == 0;
}

inline uint Chip::Skip(uint nsamples)
{
	unsigned long long t = pos_ + (unsigned long long)ratio_ * nsamples;
	pos_ = uint(t) & ((1 << FM_RATIOBITS) - 1);
	uint ticks = uint(t >> FM_RATIOBITS);
	eg_div_ += ticks;
	eg_count_ += eg_div_ / 3;
	eg_div_ %= 3;
	return ticks;
}


}

#endif // FM_GEN_INL_H
