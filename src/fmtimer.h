// ---------------------------------------------------------------------------
//	FM sound generator common timer module
//	Copyright (C) cisc 1998, 2000.
// ---------------------------------------------------------------------------
//	$Id: fmtimer.h,v 1.2 2003/04/22 13:12:53 cisc Exp $

#ifndef FM_TIMER_H
#define FM_TIMER_H

// ---------------------------------------------------------------------------

namespace FM
{
	class Timer	// [FmGenEngine] データメンバに初期値を付けた
	{
	public:
		void	Reset();
		bool	Count(int32 us);
		int32	GetNextEvent();

		// [FmGenEngine] 追加。on にすると、合成 (Mix) が 1 サンプルごとにタイマーを進める。
		// Count と GetNextEvent は使えなくなる。Init の後に呼ぶ
		void	SetTimerInMix(bool on);
	
	protected:
		virtual void SetStatus(uint bit) = 0;
		virtual void ResetStatus(uint bit) = 0;

		// [FmGenEngine] ratio / unit は、合成の 1 サンプルの間にチップが進むサンプルの数
		void	SetTimerBase(uint clock, uint ratio, uint unit);
		void	SetTimerA(uint addr, uint data);
		void	SetTimerB(uint data);
		void	SetTimerBScale(uint n) { timerb_scale_ = n; }	// [FmGenEngine] 追加。B の 1 カウントを n 倍にする
		void	SetTimerControl(uint data);

		// [FmGenEngine] 追加。CSM のキーオン。タイマー A の始動とあふれで 1 サンプルだけ
		// 鍵が入る。合成する側は、区間に分けて次の順に呼ぶ:
		//	n = BeginBlock(残りの数)、IsCSMKey() のとおりに鍵を動かす、n サンプル合成、EndBlock(n)
		int		BeginBlock(int nsamples);
		void	EndBlock(int nsamples);
		bool	IsCSMKey() { return csm_key_; }
		virtual bool IsCSM() = 0;		// CSM のモードか
		
		uint8	status = 0;
		uint8	regtc = 0;
	
	private:
		bool	Advance(long long a, long long b);
		void	UpdateStep();

		uint8	regta[2] = {};
		uint8	regtb = 0;
		
		int32	timera = 0, timera_count = 0;
		int32	timerb = 0, timerb_count = 0;
		int32	timer_step = 0;
		uint	timerb_scale_ = 1;

		bool	in_mix_ = false;
		uint	clock_ = 0, ratio_ = 0, unit_ = 1;
		bool	csm_pending_ = false;	// 次の合成の頭で、CSM の鍵を入れる
		bool	csm_key_ = false;
	};

// ---------------------------------------------------------------------------
//	初期化
//
inline void Timer::Reset()
{
	timera_count = 0;
	timerb_count = 0;
	csm_pending_ = false;
}

} // namespace FM

#endif // FM_TIMER_H
