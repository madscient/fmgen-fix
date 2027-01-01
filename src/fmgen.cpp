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
#include "opnpitch.h"

#define LOGNAME "fmgen"

// ---------------------------------------------------------------------------

#define FM_EG_BOTTOM 0x3ff	// [FmGenEngine] 955 から変更。チップの EG の端の値
#define FM_EG_SSGTURN 0x200	// [FmGenEngine] 追加。SSG-EG で折り返す所

// ---------------------------------------------------------------------------
//	Table/etc
//
namespace FM
{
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

}

namespace FM
{

// ---------------------------------------------------------------------------
//	チップ内で共通な部分
//
Chip::Chip()
{
}

//	クロック・サンプリングレート比を設定
void Chip::SetRatio(uint ratio)
{
	ratio_ = ratio;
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
	mute_ = false;
	tl_out_ = 0;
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
	tl_ = 127 * 8;
	eg_phase_ = off;
	eg_level_ = FM_EG_BOTTOM;
	// [FmGenEngine] 追加
	ssg_dir_ = inverted_ = false;
	keys_ = pressed_ = last_keys_ = 0;
	released_ = key_work_ = 0;
	again_ = last_again_ = false;
	keyon_ = false;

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

	tablehasmade = true;
}



//	[FmGenEngine] 追加。音程を設定。OPM 系は OPMPitch、OPN 系は OPNPitch の単位
inline void FM::Operator::SetPitch(int pitch)
{
	if (pitch_ == pitch)
		return;
	pitch_ = pitch; param_changed_ = true;
	PARAMCHANGE(1);
}

//	[FmGenEngine] 追加。音程に LFO の揺れ pm を入れて、1 サンプルに進む位相を決める。
//	OPM 系では、DT1 と KSR を決めるキーコードも、揺れを足した後の音程から取る。
//	チップの位相は 2^20 で 1 周、MUL は 0.5 倍を表すために 2 倍で持ち、後で半分にする。
//	その切り捨てまで合わせる
void FM::Operator::SetPM(int pm)
{
	pm_ = pm;
	uint step;
	if (type_ == typeM)
	{
		int pitch = OPMPitch::Add(pitch_, pm, detune2_);
		bn_ = OPMPitch::KeyCode(pitch);
		step = OPMPitch::Step(pitch);
	}
	else
	{
		bn_ = OPNPitch::KeyCode(pitch_);
		step = OPNPitch::Step(pitch_, ms_ & 7, pm);
	}
	step = (step + dttable[detune_ + bn_] / 2) & 0x1ffff;
	pg_diff_ = (step * (multiple_ ? multiple_ * 2 : 1) >> 1) & 0xfffff;
	key_scale_rate_ = bn_ >> (3-ks_);
}

//	[FmGenEngine] 追加
void FM::Operator::SetLevel(uint level)
{
	tl_ = level;
	tl_out_ = mute_ ? 0x3ff : tl_;
	EGUpdate();
}

//	[FmGenEngine] 追加。段階の速さ (0-63)
inline uint FM::Operator::GetRate(EGPhase phase)
{
	uint rate;
	switch (phase)
	{
	case attack:	rate = ar_; break;
	case decay:		rate = dr_; break;
	case sustain:	rate = sr_; break;
	case release:	rate = rr_; break;
	default:		rate = 0; break;
	}
	return rate ? Min(63, rate + key_scale_rate_) : 0;
}


//	準備
void Operator::Prepare()
{
	if (param_changed_)
	{
		// [FmGenEngine] AM の大きさ (1/8 段の単位) は、LFO の値の 4 倍をこれだけ右にずらしたもの
		static const uint8 amshift[2][4] =
		{
			{ 31, 5, 3, 2 }, // OPNA
			{ 31, 2, 1, 0 }, //	OPM
		};

		param_changed_ = false;
		//	PG Part
		SetPM(ms_ & 7 ? pm_ : 0);

		// EG Part
		tl_out_ = mute_ ? 0x3ff : csm_ ? 0 : tl_;
		steady_ = false;

		// LFO
		ams_ = amshift[type_][amon_ ? (ms_ >> 4) & 3 : 0];
		EGUpdate();

		dbgopout_ = 0;
	}
}

//	Block/F-Num
void Operator::SetFNum(uint f)
{
	SetPitch(f & OPNPitch::mask);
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

//	[FmGenEngine] 追加。SSG-EG の向きを入れた減衰量
inline int Operator::GetLevel()
{
	return inverted_ ? (FM_EG_SSGTURN - eg_level_) & 0x3ff : eg_level_;
}

inline void Operator::EGUpdate()
{
	eg_out_ = Min(tl_out_ + GetLevel(), 0x3ff) << (1 + 2);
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

//	[FmGenEngine] 追加。次のサンプルの鍵を取り出す
inline bool FM::Operator::TakeKey()
{
	if (!key_work_)
		return keys_ != 0;
	key_work_--;
	uint8 keys = keys_ | pressed_;
	bool key = ((keys & ~late_) | (last_keys_ & late_)) != 0;
	bool again = late_ ? last_again_ : again_;
	last_keys_ = keys;
	last_again_ = again_;
	pressed_ = released_ = 0;
	again_ = false;
	if (again && key && keyon_)
	{
		eg_level_ = GetLevel();
		eg_phase_ = release;
		ssg_dir_ = inverted_ = false;
		keyon_ = false;
	}
	return key;
}

//	[FmGenEngine] EG をチップの 1 サンプル分進める。元の EGCalc と ShiftPhase を置き換えた。
//	チップは、鍵・段階・向き・減衰量の次の値を、どれも今の値から同時に決める。段階は
//	1 サンプルごとに見直し、減衰量は時計の進むサンプル (tick) にだけ変わる。
//	段階が変わるサンプルでは減衰が進まず、行き過ぎた分は戻らない
void FM::Operator::EGCalc(bool key, bool tick, uint count)
{
	// SSG-EG は、bit0 が 1 なら 1 回で終わり、bit1 が 1 なら折り返しで向きが変わる。
	// bit2 は最初の向き。終わった後に、いちばん大きい音で止まるのは B と D
	bool ssg = ssg_type_ != 0;
	bool turn = ssg && eg_level_ >= FM_EG_SSGTURN;
	bool start = key && !keyon_;
	bool restart = start || (keyon_ && turn && !(ssg_type_ & 1));
	bool hold = ssg && key && ((ssg_type_ & 7) == 3 || (ssg_type_ & 7) == 5);

	if (start || (turn && !(ssg_type_ & 3)))
		pg_count_ = 0;

	// 離したときは、聞こえている大きさから減衰する
	int level = keyon_ && !key ? GetLevel() : eg_level_;
	bool bottom = level >= (ssg ? FM_EG_SSGTURN : 0x3f0);
	EGPhase phase = restart ? attack : eg_phase_;
	uint rate = GetRate(phase);
	int inc = 0, diff = 0;
	if (tick)
	{
		// OPN の時計は 12 ビットで、0 を飛ばして 1〜4095 を回る。rate 2〜7 では、下位のビットが
		// 効く所まで数えない。
		// OPM の速い側は、時計のいちばん下の桁だけが、先に次の値になっている
		if (type_ == typeN)
			count = count % 4095 + 1;
		inc = EGIncrement(rate, count, type_ == typeM ? count ^ 1 : count);
	}

	if (phase == attack)
	{
		// rate 62 からは、始まるときに一度に最大になる。アタックの途中で 62 以上に
		// 変えると、進まなくなる
		if (restart && rate >= 62)
			level = 0;
		else if (!restart && level == 0)
			phase = decay;
		else if (inc && key && level && rate < 62 && eg_phase_ == attack)
			diff = -(((level + 1) * inc + 15) >> 4);
	}
	// SL は一致だけを見る。通り過ぎた所に SL を書き換えると、そのまま減り続ける
	else if (phase == decay && level >> 4 == int(sl_) >> 1)
		phase = sustain;
	else if (!bottom)
		diff = ssg ? inc * 4 : inc;

	// CSM の鍵は、外してある TL を、減衰量に OR で入れる
	if (csm_ && (last_keys_ & keycsm))
		level |= tl_;

	if (!restart)
	{
		if (eg_phase_ != attack && bottom && !hold)
		{
			phase = off;
			level = FM_EG_BOTTOM;
		}
		else if (!key)
			phase = release;
	}

	bool dir = ssg && keyon_ && ssg_dir_;
	if (turn && keyon_ && (ssg_type_ & 2))
		dir = (ssg_type_ & 1) || !dir;
	ssg_dir_ = dir;
	inverted_ = key && dir != ((ssg_type_ & 4) != 0);

	keyon_ = key;
	eg_phase_ = phase;
	eg_level_ = (level + diff) & 0x3ff;
	EGUpdate();

	// 次のサンプルで、段階や向きが変わることがあるか
	if (IsSSGEG() || (last_keys_ & keycsm))
		steady_ = false;
	else if (phase == attack)
		steady_ = key && eg_level_ != 0;
	else if (phase == off)
		steady_ = true;
	else
		steady_ = eg_level_ < (ssg ? FM_EG_SSGTURN : 0x3f0) && (phase != decay || eg_level_ >> 4 != int(sl_) >> 1);
}

//	[FmGenEngine] 前のサンプルから今のサンプルまでの、EG の変化。鍵が入ったかどうかで結果が
//	変わるので、出力を計算する直前に進める
inline void FM::Operator::EGStep()
{
	for (uint n = chip_->GetTicks(); n > 0; n--)
	{
		uint count;
		bool tick = chip_->GetEGTime(n, count);
		if (steady_ && !key_work_ && (!tick || eg_phase_ == off))
			continue;
		bool key = TakeKey();
		EGCalc(key, tick, count);
	}
}

//	[FmGenEngine] 追加。揺れを、Chip::SetPMV で決めた値にする
inline void FM::Operator::UpdatePM()
{
	int pm = chip_->GetPMV(pmlast_);
	if (pm_ != pm)
		SetPM(pm);
}

//	PG 計算
//	[FmGenEngine] 出力を計算した後に、次のサンプルの位相まで進める
template<bool lfo>
inline void FM::Operator::PGStep()
{
	dbgpgout_ = pg_count_;
	if (chip_->GetPGHold())
		pg_count_ = 0;
	if (lfo)
		UpdatePM();
	pg_count_ += pg_diff_ * (chip_->GetRatio() << (FM_PGBITS - FM_RATIOBITS));
}

//	[FmGenEngine] 追加。AM の大きさ。eg_out_ と同じ単位
inline uint FM::Operator::GetAM()
{
	return (chip_->GetAM(amlast_) * 4 >> ams_) << (1 + 2);
}

//	OP 計算
//	[FmGenEngine] LFO の有無とフィードバックで 4 つに分かれていたものをまとめた
template<bool lfo>
inline FM::ISample FM::Operator::Calc(int mod)
{
	EGStep();
	int pgin = int(pg_count_ >> (20+FM_PGBITS-FM_OPSINBITS)) + mod;
	out2_ = out_;
	out_ = LogToLin(eg_out_ + SINE(pgin) + (lfo ? GetAM() : 0));
	PGStep<lfo>();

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
	EGStep();
	int eg = (eg_out_ + (lfo ? GetAM() : 0)) >> (1 + 2);
	int lv = (0xff - (Min(eg, 0x3ff) >> 2)) << 3;
	out2_ = out_;
	out_ = eg < 0x3fe ? lv ^ ((noise & 1) - 1) : noise & 1 ? 0 : -8;
	PGStep<lfo>();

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

//	[FmGenEngine] 追加。LFO の値から、チャンネルの揺れを決める。OPM は音程に足す量 (KF の単位)、
//	OPN は LFO の位置のまま
inline void Chip::SetPMV(OpType type, uint ms)
{
	for (int i=0; i<2; i++)
		pmv_[i] = type == typeM ? OPMPitch::PM(pm_[i], ms) : ms ? pm_[i] : 0;
}

//	[FmGenEngine] 追加。LFO の値から、このチャンネルの揺れを決める
inline void Channel4::SetPMV()
{
	chip_->SetPMV(op[0].type_, op[0].ms_ & 7);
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
void Channel4::SetCSMKey(bool on)
{
	UpdatePM();
	for (int i=0; i<4; i++)
		op[i].SetKey(Operator::keycsm, on);
}

//	[FmGenEngine] 追加。CSM の間、OPN のチップは TL を出力に足さない
void Channel4::SetCSM(bool on)
{
	for (int i=0; i<4; i++)
		op[i].SetCSM(on);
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
