// ---------------------------------------------------------------------------
//	OPN/A/B interface with ADPCM support
//	Copyright (C) cisc 1998, 2003.
// ---------------------------------------------------------------------------
//	$Id: opna.h,v 1.33 2003/06/12 13:14:37 cisc Exp $

#ifndef FM_OPNA_H
#define FM_OPNA_H

#include "fmgen.h"
#include "fmtimer.h"
#include "opnlfo.h"
#include "psg.h"

// ---------------------------------------------------------------------------
//	class OPN/OPNA
//	OPN/OPNA に良く似た音を生成する音源ユニット
//	
//	interface:
//	bool Init(uint clock, uint rate, bool, const char* path);
//		初期化．このクラスを使用する前にかならず呼んでおくこと．
//		OPNA の場合はこの関数でリズムサンプルを読み込む
//
//		clock:	OPN/OPNA/OPNB のクロック周波数(Hz)
//
//		rate:	生成する PCM の標本周波数(Hz)
//
//		path:	リズムサンプルのパス(OPNA のみ有効)
//				省略時はカレントディレクトリから読み込む
//				文字列の末尾には '\' や '/' などをつけること
//
//		返り値	初期化に成功すれば true
//
//	bool LoadRhythmSample(const char* path)
//		(OPNA ONLY)
//		Rhythm サンプルを読み直す．
//		path は Init の path と同じ．
//		
//	bool SetRate(uint clock, uint rate, bool)
//		クロックや PCM レートを変更する
//		引数等は Init を参照のこと．
//	
//	void Mix(FM_SAMPLETYPE* dest, int nsamples)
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
//	uint GetReg(uint reg)
//		音源のレジスタ reg の内容を読み出す
//		読み込むことが出来るレジスタは PSG, ADPCM の一部，ID(0xff) とか
//	
//	uint ReadStatus()/ReadStatusEx()
//		音源のステータスレジスタを読み出す
//		ReadStatusEx は拡張ステータスレジスタの読み出し(OPNA)
//		busy フラグは常に 0
//	
//	bool Count(uint32 t)
//		音源のタイマーを t [μ秒] 進める．
//		音源の内部状態に変化があった時(timer オーバーフロー)
//		true を返す
//
//	uint32 GetNextEvent()
//		音源のタイマーのどちらかがオーバーフローするまでに必要な
//		時間[μ秒]を返す
//		タイマーが停止している場合は ULONG_MAX を返す… と思う
//	
//	void SetVolumeFM(int db)/SetVolumePSG(int db) ...
//		各音源の音量を＋－方向に調節する．標準値は 0.
//		単位は約 1/2 dB，有効範囲の上限は 20 (10dB)
//
namespace FM
{
	//	OPN Base -------------------------------------------------------
	class OPNBase : public Timer	// [FmGenEngine] データメンバに初期値を付けた
	{
	public:
		OPNBase();
		
		bool	Init(uint c, uint r);
		virtual void Reset();
		
		void	SetVolumeFM(int db);
		void	SetVolumePSG(int db);
		// [FmGenEngine] 追加。SSG を FM とは別のレートで合成する。0 なら FM と同じ。
		// 使うときは MixSplit を FM と SSG で分けて呼ぶ
		void	SetSSGRate(uint r);
		void	SetLPFCutoff(uint freq) {}	// obsolete

	protected:
		void	SetParameter(Channel4* ch, uint addr, uint data);
		void	SetPrescaler(uint p);
		void	SelectPrescaler(uint addr);	// [FmGenEngine] 追加。2Dh-2Fh
		void	RebuildTimeTable();
		// [FmGenEngine] 追加。CSM は 27h の bit7-6 が 10 のときだけ
		bool	IsCSM() { return (regtc & 0xc0) == 0x80; }
		int		BeginFMBlock(int nsamples);
		// [FmGenEngine] 追加
		void	SetMode(uint data);
		void	SetCh3FNum(uint fn, const uint* fn3);
		void	ClockLFO(uint ticks);

		int		fmvolume = 0;
		
		uint	clock = 0;				// OPN クロック
		uint	rate = 0;				// FM 音源合成レート
		uint	psgrate = 0;			// FMGen  出力レート
		uint	ssgrate = 0;			// [FmGenEngine] 追加。SSG の合成レート。0 なら psgrate と同じ
		uint	status = 0;
		Channel4* csmch = 0;
		OPNLFO	lfo;				// [FmGenEngine] 追加。OPNA/B/2 用

	private:
		uint8	prescale = 0;
		uint8	prelatch = 1;			// [FmGenEngine] 追加。SelectPrescaler を参照

	protected:
		Chip	chip;
		PSG		psg;
	};

	//	[FmGenEngine] 追加。ADPCM のメモリの読み書きを差し替える口 ---------
	//	OPNABase::SetADPCMMemory で設定すると、ADPCM-A/B のメモリの読み書きは
	//	すべて Read/Write を通り、adpcmbuf / adpcmabuf は使わない。
	//	addr はそのメモリのバイト単位の番地。
	class ADPCMMemory
	{
	public:
		enum Space
		{
			spaceA,			// ADPCM-A (OPNB)
			spaceB,			// ADPCM-B (OPNA では ROM/RAM 選択ビットが RAM のとき)
			spaceBROM,		// ADPCM-B の ROM/RAM 選択ビットが ROM のとき (OPNA)
		};
		virtual ~ADPCMMemory() {}
		virtual uint8	Read(Space space, uint addr) = 0;
		virtual void	Write(Space space, uint addr, uint8 data) = 0;
	};

	//	OPN2 Base ------------------------------------------------------
	class OPNABase : public OPNBase	// [FmGenEngine] データメンバに初期値を付けた
	{
	public:
		OPNABase();
		~OPNABase();

		uint	ReadStatus() { return status & 0x03; }
		uint	ReadStatusEx();
		void	SetChannelMask(uint mask);
		// [FmGenEngine] 追加。0 を渡すと adpcmbuf / adpcmabuf に戻る
		void	SetADPCMMemory(ADPCMMemory* m) { adpcmmem = m; }

	private:
		virtual void Intr(bool) {}

		void	MakeTable2();
	
	protected:
		bool	Init(uint c, uint r, bool);
		bool	SetRate(uint c, uint r, bool);

		void	Reset();
		void 	SetReg(uint addr, uint data);
		void	SetADPCMBReg(uint reg, uint data);
		uint	GetReg(uint addr);	
	
	protected:
		void	FMMix(Sample* buffer, int nsamples);
		void	FMMixBlock(Sample* buffer, int nsamples);	// [FmGenEngine] 追加
		void 	Mix6(Sample* buffer, int nsamples, int activech);

		void	SetStatus(uint bit);
		void	ResetStatus(uint bit);
		void	UpdateStatus();

		void	DecodeADPCMB();
		void	ADPCMBMix(Sample* dest, uint count);

		void	WriteRAM(uint data);
		uint	ReadRAM();
		int		ReadRAMN();
		int		DecodeADPCMBSample(uint);
		// [FmGenEngine] 追加。ADPCM-B のメモリの 1 バイトを読み書きする。
		// adpcmmem があれば、ROM/RAM 選択ビット (control2 の bit0) で空間を選ぶ
		uint8	ReadADPCMBMem(uint addr);
		void	WriteADPCMBMem(uint addr, uint8 data);

	// FM 音源関係
		uint8	pan[6] = {};
		// [FmGenEngine] チップは F-Number の上位とブロックを、A4h-A6h (1A4h-1A6h も) に 1 つ、
		// ACh-AEh に 1 つだけ覚える
		uint8	fnum2[2] = {};
		ISample	left_ = 0, right_ = 0;	// [FmGenEngine] 追加。次のサンプルに回る分
		bool	extdac = true;			// [FmGenEngine] 追加。外付けの DAC (YM3016) の丸めを掛ける

		uint	reg29 = 0;		// OPNA only?
		
		uint	stmask = 0;
		uint	statusnext = 0;

		uint	fnum[6] = {};
		uint	fnum3[3] = {};
		
	// ADPCM 関係
		ADPCMMemory* adpcmmem;	// [FmGenEngine] 追加
		uint8*	adpcmbuf = 0;		// ADPCM RAM
		uint	adpcmmask = 0;		// メモリアドレスに対するビットマスク
		uint	adpcmnotice = 0;	// ADPCM 再生終了時にたつビット
		uint	startaddr = 0;		// Start address
		uint	stopaddr = 0;		// Stop address
		uint	memaddr = 0;		// 再生中アドレス
		uint	limitaddr = 0;		// Limit address/mask
		int		adpcmlevel = 0;		// ADPCM 音量
		int		adpcmvolume = 0;
		int		adpcmvol = 0;
		uint	deltan = 0;			// ⊿N
		int		adplc = 0;			// 周波数変換用変数
		int		adpld = 0;			// 周波数変換用変数差分値
		uint	adplbase = 0;		// adpld の元
		int		adpcmx = 0;			// ADPCM 合成用 x
		int		adpcmd = 0;			// ADPCM 合成用 ⊿
		int		adpcmout = 0;		// ADPCM 合成後の出力
		int		apout0 = 0;			// out(t-2)+out(t-1)
		int		apout1 = 0;			// out(t-1)+out(t)

		uint	adpcmreadbuf = 0;	// ADPCM リード用バッファ
		bool	adpcmplay = false;		// ADPCM 再生中
		int8	granuality = 0;		
		bool	adpcmmask_ = false;

		uint8	control1 = 0;		// ADPCM コントロールレジスタ１
		uint8	control2 = 0;		// ADPCM コントロールレジスタ２
		uint8	adpcmreg[8] = {};	// ADPCM レジスタの一部分

		int		rhythmmask_ = 0;

		Channel4 ch[6];

		static int32 tltable[FM_TLENTS+FM_TLPOS];
		static bool	tablehasmade;
	};

	//	YM2203(OPN) ----------------------------------------------------
	class OPN : public OPNBase	// [FmGenEngine] データメンバに初期値を付けた
	{
	public:
		OPN();
		virtual ~OPN() {}
		
		bool	Init(uint c, uint r, bool=false, const char* =0);
		bool	SetRate(uint c, uint r, bool=false);
		
		void	Reset();
		void 	Mix(Sample* buffer, int nsamples);
		// [FmGenEngine] 追加。FM を fm に、SSG を ssg に加算する。
		// Mix は fm と ssg に同じバッファを渡してこれを呼ぶ。
		// fm か ssg に 0 を渡すと、その側を進めない。
		void 	MixSplit(Sample* fm, Sample* ssg, int nsamples);
		void 	SetReg(uint addr, uint data);
		uint	GetReg(uint addr);
		uint	ReadStatus() { return status & 0x03; }
		uint	ReadStatusEx() { return 0xff; }

		void	SetChannelMask(uint mask);

		int		dbgGetOpOut(int c, int s) { return ch[c].op[s].dbgopout_; }
		int		dbgGetPGOut(int c, int s) { return ch[c].op[s].dbgpgout_; }
		Channel4* dbgGetCh(int c) { return &ch[c]; }
	
	private:
		virtual void Intr(bool) {}
		
		void	SetStatus(uint bit);
		void	ResetStatus(uint bit);
		void	MixBlock(Sample* fm, int nsamples);	// [FmGenEngine] 追加
		
		uint	fnum[3] = {};
		uint	fnum3[3] = {};
		uint8	fnum2[2] = {};	// [FmGenEngine] OPNABase の fnum2 を参照
		ISample	rest_ = 0;	// [FmGenEngine] 追加。次のサンプルに回る分
		
		Channel4 ch[3];
	};

	//	YM2608(OPNA) ---------------------------------------------------
	class OPNA : public OPNABase	// [FmGenEngine] データメンバに初期値を付けた
	{
	public:
		OPNA();
		virtual ~OPNA();
		
		bool	Init(uint c, uint r, bool  = false, const char* rhythmpath=0);
		bool	LoadRhythmSample(const char*);
	
		bool	SetRate(uint c, uint r, bool = false);
		void 	Mix(Sample* buffer, int nsamples);
		// [FmGenEngine] 追加。FM・ADPCM・リズムを fm に、SSG を ssg に加算する。
		// Mix は fm と ssg に同じバッファを渡してこれを呼ぶ。
		// fm か ssg に 0 を渡すと、その側を進めない。
		void 	MixSplit(Sample* fm, Sample* ssg, int nsamples);

		void	Reset();
		void 	SetReg(uint addr, uint data);
		uint	GetReg(uint addr);

		void	SetVolumeADPCM(int db);
		void	SetVolumeRhythmTotal(int db);
		void	SetVolumeRhythm(int index, int db);

		uint8*	GetADPCMBuffer() { return adpcmbuf; }

		int		dbgGetOpOut(int c, int s) { return ch[c].op[s].dbgopout_; }
		int		dbgGetPGOut(int c, int s) { return ch[c].op[s].dbgpgout_; }
		Channel4* dbgGetCh(int c) { return &ch[c]; }

		
	private:
		struct Rhythm
		{
			uint8	pan = 0;		// ぱん
			int8	level = 0;		// おんりょう
			int		volume = 0;		// おんりょうせってい
			int16*	sample = 0;		// さんぷる
			uint	size = 0;		// さいず
			uint	pos = 0;		// いち
			uint	step = 0;		// すてっぷち
			uint	rate = 0;		// さんぷるのれーと
		};
	
		void	RhythmMix(Sample* buffer, uint count);

	// リズム音源関係
		Rhythm	rhythm[6];
		int8	rhythmtl = 0;		// リズム全体の音量
		int		rhythmtvol = 0;		
		uint8	rhythmkey = 0;		// リズムのキー
	};

	//	YM2610/B(OPNB) ---------------------------------------------------
	class OPNB : public OPNABase	// [FmGenEngine] データメンバに初期値を付けた
	{
	public:
		OPNB();
		virtual ~OPNB();
		
		bool	Init(uint c, uint r, bool = false,
					 uint8 *_adpcma = 0, int _adpcma_size = 0,
					 uint8 *_adpcmb = 0, int _adpcmb_size = 0);
	
		bool	SetRate(uint c, uint r, bool = false);
		void 	Mix(Sample* buffer, int nsamples);
		// [FmGenEngine] 追加。FM・ADPCM-A/B を fm に、SSG を ssg に加算する。
		// Mix は fm と ssg に同じバッファを渡してこれを呼ぶ。
		// fm か ssg に 0 を渡すと、その側を進めない。
		void 	MixSplit(Sample* fm, Sample* ssg, int nsamples);

		void	Reset();
		void 	SetReg(uint addr, uint data);
		uint	GetReg(uint addr);
		uint	ReadStatusEx();

		void	SetVolumeADPCMATotal(int db);
		void	SetVolumeADPCMA(int index, int db);
		void	SetVolumeADPCMB(int db);

//		void	SetChannelMask(uint mask);
		
	private:
		struct ADPCMA
		{
			uint8	pan = 0;		// ぱん
			int8	level = 0;		// おんりょう
			int		volume = 0;		// おんりょうせってい
			uint	pos = 0;		// いち
			uint	step = 0;		// すてっぷち

			uint	start = 0;		// 開始
			uint	stop = 0;		// 終了
			uint	nibble = 0;		// 次の 4 bit
			int		adpcmx = 0;		// 変換用
			int		adpcmd = 0;		// 変換用
		};
	
		int		DecodeADPCMASample(uint);
		void	ADPCMAMix(Sample* buffer, uint count);
		uint8	ReadADPCMAMem(uint addr);	// [FmGenEngine] 追加
		static void InitADPCMATable();
		
	// ADPCMA 関係
		uint8*	adpcmabuf = 0;		// ADPCMA ROM
		int		adpcmasize = 0;
		ADPCMA	adpcma[6];
		int8	adpcmatl = 0;		// ADPCMA 全体の音量
		int		adpcmatvol = 0;		
		uint8	adpcmakey = 0;		// ADPCMA のキー
		int		adpcmastep = 0;
		uint8	adpcmareg[32] = {};
 
		static int jedi_table[(48+1)*16];

		// [FmGenEngine] この位置にあった `Channel4 ch[6];` を削除した。
		// 理由: 基底クラス OPNABase が同名・同型の protected メンバ `Channel4 ch[6]`
		// を既に持っており、この重複宣言が名前を隠蔽 (shadowing) してしまう。
		// OPNB::OPNB() コンストラクタの `csmch = &ch[2];` は本来 OPNABase::ch を指すべきところ、この隠蔽により未初期化の
		// OPNB::ch (本フィールド) を指してしまい、OPNABase::FMMix() 内の `fnum[csmch-ch]`
		// (OPNABase::ch に対するポインタ差分) が異なる配列間の演算となって
		// 未定義動作・クラッシュを引き起こす。
		// OPNB の実処理 (Mix/Mix6/MixSubS 等は全て OPNABase のメンバ関数) は
		// もともと OPNABase::ch のみを参照しており、この OPNB::ch は
		// コンストラクタの csmch 初期化以外どこからも使われていなかった
		// (デッドコード)。削除しても OPNB の機能に影響はない。
	};

	//	YM2612/3438(OPN2) ----------------------------------------------------
	// [FmGenEngine] opna.h オリジナルの OPN2 は 3ch + 補間ワーク程度の
	// スケルトン宣言のみで、6ch FM / DAC / ポート分割の実装が存在しなかった。
	// FmGenEngine での完全実装にあたり、メンバ変数を 6ch + DAC 対応に修正した。
	class OPN2 : public OPNBase	// [FmGenEngine] データメンバに初期値を付けた
	{
	public:
		OPN2();
		virtual ~OPN2() {}
		
		bool	Init(uint c, uint r, bool=false, const char* =0);
		bool	SetRate(uint c, uint r, bool=false);
		
		void	Reset();
		void 	Mix(Sample* buffer, int nsamples);
		void 	SetReg(uint addr, uint data);
		uint	GetReg(uint addr) { return 0; }
		uint	ReadStatus()   { return status & 0x03; }
		uint	ReadStatusEx() { return 0xff; }
		
		void	SetChannelMask(uint mask);

	protected:
		int		dacstep = 7;	// DAC が 0 をまたぐ所で余分に跳ぶ大きさ (9 ビットの 1 段が 1)
		int		outshift = 5;	// オペレータの 14 ビットの出力から捨てる、下の桁の数

	private:
		virtual void Intr(bool) {}

		void	SetStatus(uint bit);
		void	ResetStatus(uint bit);
		void	MixBlock(Sample* buffer, int nsamples);
		
		// FM 6ch 分の F-Number レジスタ
		// fnum[0-2]=port0(CH1-3), fnum[3-5]=port1(CH4-6)
		uint	fnum[6] = {};
		uint	fnum3[3] = {};
		uint8	fnum2[2] = {};	// F-Number 上位バイト (OPNABase の fnum2 を参照)
		uint8	pan[6] = {};

		// DAC チャンネル (YM2612 固有)
		bool	dacen = false;		// 0x2B bit7: DAC 有効フラグ
		int		dacout = 0;		// 0x2A: DAC 出力値 (符号付き、9 ビット)
		
		Channel4 ch[6];	// FM 6ch
	};
}

// ---------------------------------------------------------------------------

inline void FM::OPNBase::RebuildTimeTable()
{
	int p = prescale;
	prescale = -1;
	SetPrescaler(p);
}

inline void FM::OPNBase::SetSSGRate(uint r)
{
	ssgrate = r;
	RebuildTimeTable();
}

inline void FM::OPNBase::SetVolumePSG(int db)
{
	psg.SetVolume(db);
}

#endif // FM_OPNA_H
