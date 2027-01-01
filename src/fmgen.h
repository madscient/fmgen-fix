// ---------------------------------------------------------------------------
//	FM Sound Generator
//	Copyright (C) cisc 1998, 2001.
// ---------------------------------------------------------------------------
//	$Id: fmgen.h,v 1.37 2003/08/25 13:33:11 cisc Exp $

#ifndef FM_GEN_H
#define FM_GEN_H

//#include "types.h"

// ---------------------------------------------------------------------------
//	出力サンプルの型
//
#define FM_SAMPLETYPE	int32				// int16 or int32

// ---------------------------------------------------------------------------
//	定数その１
//	静的テーブルのサイズ

#define FM_TLBITS		7

// ---------------------------------------------------------------------------

#define FM_TLENTS		(1 << FM_TLBITS)
#define FM_TLPOS		(FM_TLENTS/4)

//	サイン波の精度は 2^(1/256)
#define FM_CLENTS		(0x1000 * 2)	// sin + TL + LFO

// ---------------------------------------------------------------------------

namespace FM
{	
	//	Types ----------------------------------------------------------------
	typedef FM_SAMPLETYPE	Sample;
	typedef int32 			ISample;

	enum OpType { typeN=0, typeM=1 };

	void StoreSample(ISample& dest, int data);

	class Chip;

	//	Operator -------------------------------------------------------------
	class Operator	// [FmGenEngine] データメンバに初期値を付けた
	{
	public:
		Operator();
		void	SetChip(Chip* chip) { chip_ = chip; }

		static void	MakeTimeTable(uint ratio);
		
		// [FmGenEngine] Calc / CalcL / CalcFB / CalcFBL を 1 つにまとめた。mod は位相に足す値
		template<bool lfo> ISample Calc(int mod);
		template<bool lfo> ISample CalcFB(uint fb);
		template<bool lfo> ISample CalcN(uint noise);
		void	Prepare();
		// [FmGenEngine] 追加。鍵はレジスタと CSM の 2 つ。どちらかが入っていれば鳴る
		enum { keyreg = 1, keycsm = 2 };
		void	SetKey(uint key, bool on);
		void	SetCSM(bool on);
		void	Reset();
		int		IsOn();

		void	SetDT(uint dt);
		void	SetDT2(uint dt2);
		void	SetMULTI(uint multi);
		void	SetTL(uint tl);
		void	SetLevel(uint level);	// [FmGenEngine] 追加。TL を 1/8 段の単位で、すぐに変える
		void	SetKS(uint ks);
		void	SetAR(uint ar);
		void	SetDR(uint dr);
		void	SetSR(uint sr);
		void	SetRR(uint rr);
		void	SetSL(uint sl);
		void	SetSSGEC(uint ssgec);
		void	SetFNum(uint fnum);
		void	SetPitch(int pitch);	// [FmGenEngine] SetDPBN を置き換え
		void	SetMode(bool modulator);
		void	SetAMON(bool on);
		void	SetMS(uint ms);
		void	Mute(bool);
		// [FmGenEngine] 追加。LFO の PM と AM が替わる前に計算されるか (OPM)
		void	SetLFOOrder(bool pm, bool am) { pmlast_ = pm; amlast_ = am; }

//		static void SetAML(uint l);
//		static void SetPML(uint l);

		int		Out() { return out_; }

		// [FmGenEngine] 追加。OPZ も使う、DT1 の量。keycode は 0-31
		static int	DT1(uint dt1, uint keycode) { return dttable[dt1 * 0x20 + keycode] / 2; }

		void	dbgStopPG() { pg_diff_ = 0; }
		
	private:
		Chip*	chip_ = 0;
		ISample	out_ = 0, out2_ = 0;

	//	Phase Generator ------------------------------------------------------
		template<bool lfo> void PGStep();

		uint	detune_ = 0;		// Detune
		uint	detune2_ = 0;	// DT2
		uint	multiple_ = 0;	// Multiple
		uint32	pg_count_ = 0;	// Phase 現在値
		uint32	pg_diff_ = 0;	// Phase 差分値	 ([FmGenEngine] 2^20 で 1 周)

		// [FmGenEngine] 追加 (opmpitch.h と opnpitch.h を参照)
		void	SetPM(int pm);
		void	UpdatePM();
		int		pitch_ = 0;		// OPM は KC・KF、OPN はブロック・F-Number
		int		pm_ = 0;		// pg_diff_ に入っている LFO の揺れ
		uint8	pmlast_ = 0, amlast_ = 0;

	//	Envelop Generator ---------------------------------------------------
		enum	EGPhase { next, attack, decay, sustain, release, off };

		// [FmGenEngine] 1 サンプルごとに進める形に置き換えた
		bool	TakeKey();
		void	EGCalc(bool key, bool tick, uint count);
		void	EGStep();
		uint	GetRate(EGPhase phase);
		int		GetLevel();
		uint	GetAM();
		// SSG-EG が、鳴り終わった後も減衰量を動かすか
		bool	IsSSGEG() { return (keyon_ && ssg_type_) || ssg_dir_ || inverted_; }
		void	EGUpdate();
		ISample LogToLin(uint a);


		OpType	type_ = typeN;		// OP の種類 (M, N...)
		uint	bn_ = 0;		// Block/Note
		int		eg_level_ = 0;	// EG の出力値
		int		eg_out_ = 0;		// EG+TL を合わせた出力値
		int		tl_out_ = 0;		// TL 分の出力値
		bool	ssg_dir_ = false;	// [FmGenEngine] SSG-EG の折り返しで変わる向き
		bool	inverted_ = false;	// [FmGenEngine] 上下を逆にして出す
		bool	steady_ = false;	// [FmGenEngine] 時計が進むか、鍵か設定が変わるまで、EG は変わらない

		uint	key_scale_rate_ = 0;		// key scale rate
		EGPhase	eg_phase_ = off;
		uint	ams_ = 31;
		uint	ms_ = 0;

		uint	tl_ = 0;			// Total Level	 ([FmGenEngine] 1/8 段の単位にした。0-1023)
		uint	ar_ = 0;			// Attack Rate   (0-63)
		uint	dr_ = 0;			// Decay Rate    (0-63)
		uint	sr_ = 0;			// Sustain Rate  (0-63)
		uint	sl_ = 0;			// Sustain Level (0-127)
		uint	rr_ = 0;			// Release Rate  (0-63)
		uint	ks_ = 0;			// Keyscale      (0-3)
		uint	ssg_type_ = 0;	// SSG-Type Envelop Control

		// [FmGenEngine] 鍵は、EG が進むときに 1 サンプルに 1 度だけ見る
		uint8	keys_ = 0;			// 今の鍵
		uint8	pressed_ = 0;		// 前に見てから入った鍵。すぐに離しても、1 サンプルは鳴らす
		uint8	released_ = 0;		// 前に見てから離した鍵
		bool	again_ = false;		// 前に見てから離して、また入れた。鳴らし直す
		uint8	late_ = 0;			// 1 サンプル遅れて伝わる鍵 (OPM の M1 と OPN の S1)
		uint8	last_keys_ = 0;		// 1 サンプル前の鍵
		bool	last_again_ = false;
		uint8	key_work_ = 0;		// 鍵の変化が EG に伝わり終わるまでの、残りのサンプルの数
		bool	keyon_ = false;		// EG に伝わった鍵
		bool	csm_ = false;		// TL を出力に足さない
		bool	amon_ = false;		// enable Amplitude Modulation
		bool	param_changed_ = false;	// パラメータが更新された
		bool	mute_ = false;

	//	Tables ---------------------------------------------------------------
		static const int8 dttable[256];

		static uint	sinetable[1024];
		static int32 cltable[FM_CLENTS];

		static bool tablehasmade;
		static void MakeTable();



	//	friends --------------------------------------------------------------
		friend class Channel4;
		friend void __stdcall FM_NextPhase(Operator* op);

	public:
		int		dbgopout_ = 0;
		int		dbgpgout_ = 0;
		static const int32* dbgGetClTable() { return cltable; }
		static const uint* dbgGetSineTable() { return sinetable; }
	};
	
	//	4-op Channel ---------------------------------------------------------
	class Channel4	// [FmGenEngine] データメンバに初期値を付けた
	{
	public:
		Channel4();
		void SetChip(Chip* chip);
		void SetType(OpType type);
		
		ISample Calc();
		ISample CalcL();
		ISample CalcN(uint noise);
		ISample CalcLN(uint noise);
		void SetFNum(uint fnum);
		void SetFB(uint fb);
		void SetKCKF(uint kc, uint kf);
		void SetAlgorithm(uint algo);
		int Prepare();
		void KeyControl(uint key);
		void SetCSMKey(bool on);	// [FmGenEngine] 追加
		void SetCSM(bool on);	// [FmGenEngine] 追加
		void Reset();
		void SetMS(uint ms);
		void Mute(bool);
		void Refresh();
		void SetPMV();	// [FmGenEngine] 追加
		void UpdatePM();	// [FmGenEngine] 追加

		// [FmGenEngine] 追加。最後に計算した出力の、オペレータごとの分。変調に使うものは 0。
		// OPM は、左右で組み合わせるサンプルが違う
		ISample OutM1() { return outm1_; }
		ISample OutM2() { return outm2_; }
		ISample OutC1() { return outc1_; }
		ISample OutC2() { return outc2_; }

		void dbgStopPG() { for (int i=0; i<4; i++) op[i].dbgStopPG(); }
		
	private:
		static const uint8 fbtable[8];
		uint	fb = 31;			// 31 は fbtable[0] (フィードバックなし)
		ISample	outm1_ = 0, outm2_ = 0, outc1_ = 0, outc2_ = 0;
		template<bool lfo, bool noisy> ISample CalcAll(uint noise);
		int		algo_ = 0;
		Chip*	chip_ = 0;

	public:
		Operator op[4];
	};

	//	Chip resource
	class Chip	// [FmGenEngine] データメンバに初期値を付けた
	{
	public:
		Chip();
		void	SetRatio(uint ratio);
		// [FmGenEngine] 追加。LFO の値。OPM のチップは、オペレータを順に計算する途中で値を替える。
		// 替わる前に計算するもののために、1 サンプル前の値も持つ (添字の 1)
		void	SetLFO(int pm, uint am) { pm_[1] = pm_[0]; pm_[0] = pm; am_[1] = am_[0]; am_[0] = am; }
		void	SetPMV(OpType type, uint pms);
		int		GetPMV(uint last) { return pmv_[last]; }
		uint	GetAM(uint last) { return am_[last]; }

		uint	GetRatio() { return ratio_; }
		// [FmGenEngine] 追加。全スロットの位相を 0 に戻し続ける (テストレジスタ)
		void	SetPGHold(bool hold) { pg_hold_ = hold; }
		bool	GetPGHold() { return pg_hold_; }

		// [FmGenEngine] 追加。EG の時計。チップに 1 つで、全スロットが同じ時計で動く。
		// 合成する 1 サンプルごとに Clock を、合成を省くときは省いた数だけ Skip を呼ぶ
		void	Clock();
		uint	Skip(uint nsamples);	// 進んだチップのサンプルの数を返す
		uint	GetTicks() { return ticks_; }	// Clock で進んだチップのサンプルの数
		// 今から back サンプル前に、時計が進んだか。count は、そのときの値
		bool	GetEGTime(uint back, uint& count);

	private:
		uint	ratio_ = 0;
		int		pmv_[2] = {};
		int		pm_[2] = {};
		uint	am_[2] = {};

		uint	pos_ = 0;			// チップのサンプルの端数
		uint	ticks_ = 0;
		uint	eg_div_ = 0;		// 3 サンプルの中の位置
		uint	eg_count_ = 0;
		bool	pg_hold_ = false;
	};
}

#endif // FM_GEN_H
