// ---------------------------------------------------------------------------
//	PSG-like sound generator
//	Copyright (C) cisc 1997, 1999.
// ---------------------------------------------------------------------------
//	$Id: psg.h,v 1.8 2003/04/22 13:12:53 cisc Exp $

#ifndef PSG_H
#define PSG_H

#define PSG_SAMPLETYPE		int32		// int32 or int16

// ---------------------------------------------------------------------------
//	class PSG
//	PSG に良く似た音を生成する音源ユニット
//	
//	interface:
//	bool SetClock(uint clock, uint rate)
//		初期化．このクラスを使用する前にかならず呼んでおくこと．
//		PSG のクロックや PCM レートを設定する
//
//		clock:	PSG の動作クロック
//		rate:	生成する PCM のレート
//		retval	初期化に成功すれば true
//
//	void Mix(Sample* dest, int nsamples)
//		PCM を nsamples 分合成し， dest で始まる配列に加える(加算する)
//		あくまで加算なので，最初に配列をゼロクリアする必要がある
//	
//	void Reset()
//		リセットする
//
//	void SetReg(uint reg, uint8 data)
//		レジスタ reg に data を書き込む
//	
//	uint GetReg(uint reg)
//		レジスタ reg の内容を読み出す
//	
//	void SetVolume(int db)
//		各音源の音量を調節する
//		単位は約 1/2 dB
//
class PSG	// [FmGenEngine] データメンバに初期値を付けた
{
public:
	typedef PSG_SAMPLETYPE Sample;
	
	enum
	{
		noisetablesize = 1 << 11,	// ←メモリ使用量を減らしたいなら減らして
		toneshift = 24,
		envshift = 22,
		noiseshift = 14,
		oversampling = 2,		// ← 音質より速度が優先なら減らすといいかも
	};

public:
	PSG();
	~PSG();

	void Mix(Sample* dest, int nsamples);
	void SetClock(int clock, int rate);
	
	void SetVolume(int vol);
	void SetChannelMask(int c);

	// [FmGenEngine] 追加。YMF288 に内蔵のものは、段の大きさが違い、TP 0-7 で鳴らない。トーンを止めると、
	// 音量に応じた直流が出る (トーンとノイズを両方切ると、その 2 倍)。
	// 呼んだ後に SetVolume で表を作り直すこと
	enum Type { typeYM2608, typeYMF288 };
	void SetType(Type t) { type = t; }
	
	void Reset();
	void SetReg(uint regnum, uint8 data);
	uint GetReg(uint regnum) { return reg[regnum & 0x0f]; }

protected:
	void MakeNoiseTable();
	void MakeEnvelopTable();
	static void StoreSample(Sample& dest, int32 data);
	
	uint8 reg[16] = {};

	const uint8* envelop = 0;
	uint olevel[3] = {};
	uint32 scount[3] = {}, speriod[3] = {};
	uint32 ecount = 0, eperiod = 0;
	uint32 ncount = 0, nperiod = 0;
	uint32 tperiodbase = 0;
	uint32 eperiodbase = 0;
	uint32 nperiodbase = 0;
	int volume = 0;
	int mask = 0;
	Type type = typeYM2608;		// [FmGenEngine] 追加

	static uint8 enveloptable[16][64];
	static uint noisetable[noisetablesize];
	int EmitTable[32] = {};		// [FmGenEngine] static を外した。SetVolume がほかのインスタンスに響いていた
};

#endif // PSG_H
