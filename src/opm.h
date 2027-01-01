// ---------------------------------------------------------------------------
//	OPM-like Sound Generator
//	Copyright (C) cisc 1998, 2003.
// ---------------------------------------------------------------------------
//	$Id: opm.h,v 1.14 2003/06/07 08:25:53 cisc Exp $

#ifndef FM_OPM_H
#define FM_OPM_H

#include "fmgen.h"
#include "fmtimer.h"
#include "psg.h"

// ---------------------------------------------------------------------------
//	class OPM
//	OPM に良く似た(?)音を生成する音源ユニット
//	
//	interface:
//	bool Init(uint clock, uint rate, bool);
//		初期化．このクラスを使用する前にかならず呼んでおくこと．
//		注意: 線形補完モードは廃止されました
//
//		clock:	OPM のクロック周波数(Hz)
//
//		rate:	生成する PCM の標本周波数(Hz)
//
//				
//		返値	初期化に成功すれば true
//
//	bool SetRate(uint clock, uint rate, bool)
//		クロックや PCM レートを変更する
//		引数等は Init と同様．
//	
//	void Mix(Sample* dest, int nsamples)
//		Stereo PCM データを nsamples 分合成し， dest で始まる配列に
//		加える(加算する)
//		・dest には sample*2 個分の領域が必要
//		・格納形式は L, R, L, R... となる．
//		・あくまで加算なので，あらかじめ配列をゼロクリアする必要がある
//		・FM_SAMPLETYPE が short 型の場合クリッピングが行われる.
//		・この関数は音源内部のタイマーとは独立している．
//		  Timer は Count と GetNextEvent で操作する必要がある．
//	
//	void Reset()
//		音源をリセット(初期化)する
//
//	void SetReg(uint reg, uint data)
//		音源のレジスタ reg に data を書き込む
//	
//	uint ReadStatus()
//		音源のステータスレジスタを読み出す
//		busy フラグは常に 0
//	
//	bool Count(uint32 t)
//		音源のタイマーを t [10^(-6) 秒] 進める．
//		音源の内部状態に変化があった時(timer オーバーフロー)
//		true を返す
//
//	uint32 GetNextEvent()
//		音源のタイマーのどちらかがオーバーフローするまでに必要な
//		時間[μ秒]を返す
//		タイマーが停止している場合は 0 を返す．
//	
//	void SetVolume(int db)
//		各音源の音量を＋－方向に調節する．標準値は 0.
//		単位は約 1/2 dB，有効範囲の上限は 20 (10dB)
//
//	仮想関数:
//	virtual void Intr(bool irq)
//		IRQ 出力に変化があった場合呼ばれる．
//		irq = true:  IRQ 要求が発生
//		irq = false: IRQ 要求が消える
//
namespace FM
{
	//	YM2151(OPM) ----------------------------------------------------
	class OPM : public Timer	// [FmGenEngine] データメンバに初期値を付けた
	{
	public:
		OPM();
		virtual ~OPM() {}

		bool	Init(uint c, uint r, bool=false);
		bool	SetRate(uint c, uint r, bool);
		void	SetLPFCutoff(uint freq);
		virtual void	Reset();	// [FmGenEngine] OPP が継ぐので仮想にした
		
		virtual void	SetReg(uint addr, uint data);	// [FmGenEngine] 同上
		uint	GetReg(uint addr);
		uint	ReadStatus() { return status & 0x03; }
		
		void 	Mix(Sample* buffer, int nsamples);
		
		void	SetVolume(int db);
		void	SetChannelMask(uint mask);

	protected:
		// [FmGenEngine] 追加。OPP が使う口。slot は 40h〜FFh の番地の下 5 ビット
		void	SetTest(uint data);
		Operator*	GetOperator(uint slot);
		// チップの ticks サンプルごとに呼ばれる。鳴っていない間も、まとめて呼ばれる
		virtual void	ClockLevel(uint) {}

	private:
		virtual void Intr(bool) {}
	
	private:
		enum
		{
			OPM_LFOENTS = 256,
		};
		
		void	SetStatus(uint bit);
		void	ResetStatus(uint bit);
		void	SetParameter(uint addr, uint data);
		bool	IsCSM() { return (regtc & 0x80) != 0; }
		void	MixBlock(Sample* buffer, int nsamples);	// [FmGenEngine] 追加
		void	RebuildTimeTable();
		void	LFO();
		void	SetLFOFreq(uint freq);	// [FmGenEngine] 追加
		void	ClockNoise(uint ticks);	// [FmGenEngine] Noise を置き換え
		
		int		fmvolume = 0;

		uint	clock = 0;
		uint	rate = 0;
		uint	pcmrate = 0;

		uint	pmd = 0;
		uint	amd = 0;
		// [FmGenEngine] LFO の位置。チップの 30 ビットのカウンタの 2^FM_RATIOBITS 倍
		unsigned long long	lfo_count_ = 0;
		uint	lfo_count_diff_ = 0;
		uint	lfo_count_prev_ = 0;

		uint	lfowaveform = 0;
		uint	rateratio = 0;
		// [FmGenEngine] ノイズ。音と LFO の両方が同じ乱数器から取る
		uint	noise = 1;
		uint	noisecount = 0;
		uint	noisestate = 0;
		uint32	noisedelta = 0;
		uint	lfo_noise_ = 0;			// LFO のノイズ波形の今の値
		uint	lfo_noise_next_ = 0;	// 次に LFO が進んだときの値
		
		bool	interpolation = false;
		uint8	lfofreq = 0;
		uint8	status = 0;
		uint8	regtest = 0;	// テストレジスタ (OPM は 01h、OPP は 09h)

		uint8	kc[8] = {};
		uint8	kf[8] = {};
		uint8	pan[8] = {};
		// [FmGenEngine] 追加。次のサンプルの左右の和に回る分 (MixBlock を参照)
		ISample	left_ = 0;
		ISample	right_ = 0;

		Channel4 ch[8];
		Chip	chip;

		static void	BuildLFOTable();
		static int amtable[3][OPM_LFOENTS];
		static int pmtable[3][OPM_LFOENTS];

	public:
		int		dbgGetOpOut(int c, int s) { return ch[c].op[s].dbgopout_; }
		Channel4* dbgGetCh(int c) { return &ch[c]; }

	};
}

#endif // FM_OPM_H
