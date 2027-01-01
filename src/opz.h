// ---------------------------------------------------------------------------
//	YM2414 (OPZ)
//	fmgen 0.08 (Copyright (C) cisc 1998, 2003) への追加実装。
//	fmgen 本体と同じ利用条件に従う (リポジトリ直下の readme.txt を参照)。
// ---------------------------------------------------------------------------

#ifndef FM_OPZ_H
#define FM_OPZ_H

#include "fmgen.h"
#include "fmtimer.h"
#include "tlramp.h"

namespace FM
{
	//	OPZ のオペレータ
	//	OPM とは別のもの。エンベロープは 12 ビットで 1 サンプルごとに進み、位相と正弦の表も
	//	4 倍細かい。出力は 16 ビットで、OPM の 4 倍の大きさになる
	class OPZOperator
	{
	public:
		//	エンベロープの時計。チップに 1 つ。3 サンプルで 1 つ進む
		struct EGClock
		{
			bool	tick;		// 進むサンプルか
			uint	step;		// 時計の値の下位 2 ビット
			uint	shift;		// 時計の値の、いちばん下の 1 の位置 + 1
		};

		void	Reset();

		//	レジスタ。番地は slot の +0
		void	Set40(uint data);		// DT1・MUL (固定周波数では RANGE・FREQ)
		void	Set40Ex(uint data);		// 波形・FINE
		void	Set80(uint data, bool ex);	// KS・固定周波数・AR
		void	SetA0(uint data);		// D1R・AMS-EN
		void	SetC0(uint data);		// DT2・D2R
		void	SetC0Ex(uint data);		// EG シフト・リバーブ
		void	SetE0(uint data);		// D1L・RR
		void	SetLevel(uint level) { tl_ = level; }		// TL。1/8 段の単位 (0-1023)
		void	SetPitch(int pitch) { pitch_ = pitch; changed_ = true; }	// OPMPitch の単位

		uint	ClockPhase(bool hold);
		//	1 サンプル進める。mod は位相に足す値 (4096 で 1 周)。戻り値は 16 ビットの出力
		int		Calc(int mod, uint am, bool hold);
		//	エンベロープを 1 サンプル進める。Calc の後に呼ぶ。ex は 15h の bit0
		//	戻り値は、このサンプルでキーオンしたか
		bool	ClockEG(const EGClock& clock, bool key, bool reverb, bool ex);
		//	リバーブに切り替わる大きさまで下がったか
		bool	IsReverbLevel() const;
		int		Out() const { return out_; }		// 最後に計算した出力
		//	EG シフトが掛かっていると、減衰しきっても音が残る
		bool	IsOff() const { return phase_ == release && level_ == bottom && !key_ && !egshift_ && !out_; }

	private:
		enum Phase { attack, decay, sustain, release };
		enum { bottom = 0xfff };

		void	Prepare();
		uint	GetRate(Phase phase, bool reverb, bool ex) const;

		//	レジスタの値
		uint8	dt1_ = 0, mul_ = 0;
		uint8	wave_ = 0, fine_ = 0;
		uint8	ks_ = 0, ar_ = 0;
		bool	fix_ = false;
		uint8	dr_ = 0;
		bool	amon_ = false;
		uint8	dt2_ = 0, sr_ = 0;
		uint8	egshift_ = 0, revrate_ = 0;
		bool	revlevel_ = false;
		uint8	sl_ = 0, rr_ = 0;
		uint	tl_ = 0;
		int		pitch_ = 0;

		//	pitch_ などから決まる値
		bool	changed_ = true;
		uint	step_ = 0;				// 位相の増分。2^20 で 1 周
		uint	keycode_ = 0;

		uint	pg_ = 0;
		uint	level_ = bottom;		// 減衰量 (0-4095、96 dB)
		Phase	phase_ = release;
		bool	key_ = false;
		int		out_ = 0;

		//	正弦と指数の表。正弦は波形ごとに 1 周 4096 で、対数の大きさと符号 (bit15)
		struct Table
		{
			Table();
			uint16	sine[8][4096];
			uint16	power[1024];
		};
		static const Table& GetTable();
	};

	//	YM2414 (OPZ)
	//	使い方は OPM と同じ。CSM は無い。LFO とノイズはまだ実装していない
	class OPZ : public Timer
	{
	public:
		OPZ();
		virtual ~OPZ() {}

		bool	Init(uint clock, uint rate, bool = false);
		bool	SetRate(uint clock, uint rate, bool = false);
		void	Reset();

		void	SetReg(uint addr, uint data);
		uint	ReadStatus() { return status & 0x03; }

		void	Mix(Sample* buffer, int nsamples);

		void	SetVolume(int db);
		void	SetChannelMask(uint mask) { mask_ = mask; }

	private:
		struct Channel
		{
			OPZOperator	op[4];		// M1・M2・C1・C2
			uint8	alg = 0, fb = 0;
			bool	pan = false;	// 20h の bit7
			uint8	kc = 0, kf = 0;
			uint8	move = 0;		// 30h の bit1-0
			uint8	key = 0;		// bit0 から M1・M2・C1・C2
			bool	keym1 = false;	// M1 の鍵。1 サンプル遅れて届く
			uint	on = 0;			// 前のサンプルでキーオンしたオペレータ
			bool	reverb[2] = {};	// M1・C1 と、M2・C2
			int		m1old = 0;		// M1 の、2 つ前のサンプルの出力

			bool	IsOff() const;
		};

		virtual void Intr(bool) {}
		void	SetStatus(uint bit);
		void	ResetStatus(uint bit);
		bool	IsCSM() { return false; }

		void	SetPitch(Channel& ch);
		OPZOperator::EGClock	GetEGClock(bool tick) const;
		void	Step();

		uint	clock_ = 1;
		uint	rate_ = 1;
		unsigned long long	frac_ = 0;		// チップのサンプルに満たない、残りの時間
		int		fmvolume = 0;
		uint	mask_ = 0;

		uint8	regtest_ = 0;			// 09h
		uint8	reg0a_ = 0, reg15_ = 0;
		uint	eg_timer_ = 0;
		uint	eg_sub_ = 2;
		TLRamp	ramp_;

		Channel	ch_[8];
		int		left_ = 0, right_ = 0;	// 次のサンプルの左右の和に回る分
		int		out_[2] = {};			// いちばん新しいサンプル
	};
}

#endif // FM_OPZ_H
