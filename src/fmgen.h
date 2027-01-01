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

#define FM_LFOBITS		8					// 変更不可
#define FM_TLBITS		7

// ---------------------------------------------------------------------------

#define FM_TLENTS		(1 << FM_TLBITS)
#define FM_LFOENTS		(1 << FM_LFOBITS)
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
		// hold: 鍵が入ったサンプルで EG を進めない
		void	SetCSMKey(bool on, bool hold);
		void	Reset();
		int		IsOn();

		void	SetDT(uint dt);
		void	SetDT2(uint dt2);
		void	SetMULTI(uint multi);
		void	SetTL(uint tl, bool csm);
		void	SetLevel(uint level);	// [FmGenEngine] 追加。TL を 1/8 段の単位で、すぐに変える
		void	SetKS(uint ks);
		void	SetAR(uint ar);
		void	SetDR(uint dr);
		void	SetSR(uint sr);
		void	SetRR(uint rr);
		void	SetSL(uint sl);
		void	SetSSGEC(uint ssgec);
		void	SetFNum(uint fnum);
		void	SetPitch(int pitch);	// [FmGenEngine] SetDPBN を置き換え (OPM 系)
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

		void	dbgStopPG() { pg_diff_ = 0; pg_diff_lfo_ = 0; }
		
	private:
		Chip*	chip_ = 0;
		ISample	out_ = 0, out2_ = 0;

	//	Phase Generator ------------------------------------------------------
		uint32	PGCalc();
		uint32	PGCalcL();

		uint	dp_ = 0;		// ΔP
		uint	detune_ = 0;		// Detune
		uint	detune2_ = 0;	// DT2
		uint	multiple_ = 0;	// Multiple
		uint32	pg_count_ = 0;	// Phase 現在値
		uint32	pg_diff_ = 0;	// Phase 差分値
		int32	pg_diff_lfo_ = 0;	// Phase 差分値 >> x

		// [FmGenEngine] 追加。OPM 系 (typeM) の音程 (opmpitch.h を参照)
		void	SetPM(int pm);
		void	UpdatePM();
		int		pitch_ = 0;		// KC・KF
		int		pm_ = 0;		// pg_diff_ に入っている LFO の揺れ
		uint8	pmlast_ = 0, amlast_ = 0;

	//	Envelop Generator ---------------------------------------------------
		enum	EGPhase { next, attack, decay, sustain, release, off };
		
		void	KeyOn();
		void	KeyOff();
		void	UpdateKey();	// [FmGenEngine] 追加
		void	EGCalc(uint count);
		void	EGStep();
		void	EGStepM();		// [FmGenEngine] 追加
		void	ShiftPhase(EGPhase nextphase);
		void	SSGShiftPhase(int mode);
		void	SetEGRate(uint);
		void	UpdateEGRate();
		void	EGUpdate();
		int		FBCalc(int fb);
		ISample LogToLin(uint a);

		
		OpType	type_ = typeN;		// OP の種類 (M, N...)
		uint	bn_ = 0;		// Block/Note
		int		eg_level_ = 0;	// EG の出力値
		int		eg_last_ = 0;	// 1 サンプル前の eg_level_ (OPM)
		int		eg_level_on_next_phase_ = 0;	// 次の eg_phase_ に移る値
		int		eg_out_ = 0;		// EG+TL を合わせた出力値
		int		tl_out_ = 0;		// TL 分の出力値
//		int		pm_depth_;		// PM depth
//		int		am_depth_;		// AM depth
		int		eg_rate_ = 0;
		int		ssg_offset_ = 0;
		int		ssg_vector_ = 0;
		int		ssg_phase_ = 0;


		uint	key_scale_rate_ = 0;		// key scale rate
		EGPhase	eg_phase_ = off;
		uint*	ams_ = 0;
		uint	ms_ = 0;
		
		uint	tl_ = 0;			// Total Level	 ([FmGenEngine] 1/8 段の単位にした。0-1023)
		uint	tl_latch_ = 0;		// Total Level Latch (for CSM mode)
		uint	ar_ = 0;			// Attack Rate   (0-63)
		uint	dr_ = 0;			// Decay Rate    (0-63)
		uint	sr_ = 0;			// Sustain Rate  (0-63)
		uint	sl_ = 0;			// Sustain Level (0-127)
		uint	rr_ = 0;			// Release Rate  (0-63)
		uint	ks_ = 0;			// Keyscale      (0-3)
		uint	ssg_type_ = 0;	// SSG-Type Envelop Control

		uint8	keys_ = 0;
		bool	keyon_ = false;		// EG に伝わった鍵
		bool	late_ = false;		// 鍵が 1 サンプル遅れて伝わる (OPM の M1)
		bool	eg_hold_ = false;
		bool	amon_ = false;		// enable Amplitude Modulation
		bool	param_changed_ = false;	// パラメータが更新された
		bool	mute_ = false;
		
	//	Tables ---------------------------------------------------------------
		static uint32 multable[4][16];

		static const uint8 notetable[128];
		static const int8 dttable[256];
		static const int ssgenvtable[8][2][3][2];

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
		void SetCSMKey(bool on, bool hold);	// [FmGenEngine] 追加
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
		int*	pms = 0;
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
		void	SetAML(uint l);
		void	SetPML(uint l);
		void	SetPMV(int pmv) { pmv_[0] = pmv; }
		// [FmGenEngine] 追加。OPM の LFO。チップは、オペレータを順に計算する途中で値を替える。
		// 替わる前に計算するもののために、1 サンプル前の値も持つ (添字の 1)
		void	SetLFO(int pm, uint am) { pm_[1] = pm_[0]; pm_[0] = pm; am_[1] = am_[0]; am_[0] = am; }
		void	SetPMV(uint pms);
		int		GetPMV(uint last) { return pmv_[last]; }
		uint	GetAM(uint last) { return am_[last]; }

		uint32	GetMulValue(uint dt2, uint mul) { return multable_[dt2][mul]; }
		uint	GetAML() { return aml_; }
		uint	GetPML() { return pml_; }
		int		GetPMV() { return pmv_[0]; }
		uint	GetRatio() { return ratio_; }
		// [FmGenEngine] 追加。全スロットの位相を 0 に戻し続ける (テストレジスタ)
		void	SetPGHold(bool hold) { pg_hold_ = hold; }
		bool	GetPGHold() { return pg_hold_; }

		// [FmGenEngine] 追加。EG の時計。チップに 1 つで、全スロットが同じ時計で動く。
		// 合成する 1 サンプルごとに Clock を、合成を省くときは省いた数だけ Skip を呼ぶ
		void	Clock();
		uint	Skip(uint nsamples);	// 進んだチップのサンプルの数を返す
		uint	GetTicks() { return ticks_; }	// Clock で進んだチップのサンプルの数
		uint	GetEGTicks() { return eg_ticks_; }	// このサンプルで進んだ数
		uint	GetEGCount() { return eg_count_; }	// 進んだ後の値
		// Clock で進んだうちの、後ろから back 番目のサンプルで、時計が進んだか。count はその値
		bool	GetEGTime(uint back, uint& count);

	private:
		void	MakeTable();

		uint	ratio_ = 0;
		uint	aml_ = 0;
		uint	pml_ = 0;
		int		pmv_[2] = {};
		int		pm_[2] = {};
		uint	am_[2] = {};
		OpType	optype_ = typeN;
		uint32	multable_[4][16] = {};

		uint	pos_ = 0;			// チップのサンプルの端数
		uint	ticks_ = 0;
		uint	eg_div_ = 0;		// 3 サンプルの中の位置
		uint	eg_count_ = 0;
		uint	eg_ticks_ = 0;
		bool	pg_hold_ = false;
	};
}

#endif // FM_GEN_H
