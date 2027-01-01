// ---------------------------------------------------------------------------
//	OPM 系 (OPM/OPP/OPZ) の乱数器と LFO
//	fmgen 0.08 (Copyright (C) cisc 1998, 2003) への追加実装。
//	fmgen 本体と同じ利用条件に従う (リポジトリ直下の readme.txt を参照)。
// ---------------------------------------------------------------------------

#ifndef FM_OPMLFO_H
#define FM_OPMLFO_H

#include "types.h"

namespace FM
{
	//	17 ビットの乱数器。音のノイズと、LFO のノイズ波形が使う。
	//	(32 - NFRQ) / 2 サンプルに 1 度、いちどに 16 ビット進む
	class OPMNoise
	{
	public:
		void	SetFreq(uint nfrq) { last_ = ~nfrq & 31; }

		//	1 サンプル進める
		void	Clock()
		{
			before_ = bits_;
			ClockHalf();
			middle_ = bits_;
			ClockHalf();
		}

		//	音に使うビット。1 なら正の側
		uint	GetBit() const { return before_ >> 12 & 1; }
		//	連続した 9 ビット。このサンプルの前半で進む前と後の、2 つの状態にまたがって取り出す
		uint	GetWord(uint first) const
		{
			return (before_ >> first | (middle_ >> 1) << (17 - first)) & 0x1ff;
		}

	private:
		//	一致だけを見る。数えている途中で last_ が小さくなると、31 を回ってから一致する
		void	ClockHalf()
		{
			bool step = count_ == last_;
			count_ = step ? 0 : (count_ + 1) & 31;
			for (int n=step ? 16 : 0; n>0; n--)
			{
				uint32 bit = (bits_ ^ (bits_ >> 3)) & 1;
				bits_ = bits_ >> 1 | (bits_ ? bit : 1) << 16;
			}
		}

		uint32	bits_ = 0;		// bit16 がいちばん新しい
		uint32	before_ = 0, middle_ = 0;
		uint	count_ = 0;
		uint	last_ = 31;
	};

	//	LFO。位置は 9 ビット。8 サンプルの倍数ごとに進み、AM と PM の値は、8 サンプルごとに、
	//	4 サンプルずらして作られる
	class OPMLFO
	{
	public:
		//	square: 矩形波の PM の大きさ。first: ノイズ波形の値を取り出す位置
		OPMLFO(uint square, uint first) : square_(square), first_(first) {}

		void	SetFreq(uint data)
		{
			freq_ = data;
			left_ = GetPeriod();
		}
		void	SetWave(uint wave) { wave_ = wave & 3; }
		void	SetAMD(uint amd) { amd_ = amd & 0x7f; }
		void	SetPMD(uint pmd) { pmd_ = pmd & 0x7f; }
		void	Restart() { pos_ = 0; }

		//	1 サンプル進める。noise を先に進めておく。hold の間は、位置が頭に止まる
		void	Clock(const OPMNoise& noise, bool hold)
		{
			if (sub_ == 0)
			{
				pm_ = CalcPM();
				if (--left_ == 0)
				{
					left_ = GetPeriod();
					uint n = IsDouble() ? 2 : 1;
					// 三角波は 2 倍の速さで進み、9 ビットで 1 周する。ほかは 8 ビットで 1 周する
					pos_ = wave_ == 3 ? noise.GetWord(first_) : (pos_ + (wave_ == 2 ? n * 2 : n)) & 0x1ff;
				}
			}
			if (hold)
				pos_ = 0;
			if (sub_ == 4)
				am_ = CalcAM();
			sub_ = (sub_ + 1) & 7;
		}

		//	AM。255 * 127 が最大
		uint	GetAM() const { return am_; }
		//	PM。OPMPitch::PM に渡す形 (下向きは 1 の補数。-128〜127)
		int		GetPM() const { return pmd_ ? pm_ : 0; }

	private:
		//	進む間隔。8 サンプルの単位
		uint	GetPeriod() const { return 1 << (15 - (freq_ >> 4)); }

		//	速さの下位 4 ビットは、2 つ進む回の割合になる。bit3 は 2 回に 1 回、bit2 は 4 回に
		//	1 回、bit1 は 8 回に 1 回、bit0 は 16 回に 1 回で、互いに重ならない
		bool	IsDouble()
		{
			uint n = count_++;
			for (uint bit=8; bit; bit>>=1, n>>=1)
			{
				if (!(n & 1))
					return (freq_ & bit) != 0;
			}
			return false;
		}

		//	ノイズの波形は、のこぎり波と同じ。位置が乱数になるだけ
		uint	CalcAM() const
		{
			uint low = pos_ & 0xff;
			switch (wave_)
			{
			case 1:		low = low & 0x80 ? 0 : 0xff; break;
			case 2:		low = pos_ & 0x100 ? low : 0xff - low; break;
			default:	low = 0xff - low; break;
			}
			return low * amd_;
		}

		//	PM は符号と大きさで、端数は 0 の側に落ちる
		int		CalcPM() const
		{
			uint low = pos_ & 0x7f;
			if (pos_ & 0x80)
				low = 0x7f - low;
			bool minus = (pos_ & (wave_ == 2 ? 0x100 : 0x80)) != 0;
			int m = (wave_ == 1 ? square_ : low) * pmd_ >> 7;
			return minus ? ~m : m;
		}

		const uint	square_;
		const uint	first_;
		uint	freq_ = 0;
		uint	wave_ = 0;
		uint	amd_ = 0, pmd_ = 0;
		uint	pos_ = 0;
		uint	left_ = 1 << 15;	// 次に進むまでの間隔の残り
		uint	count_ = 0;			// 進んだ回数
		uint	sub_ = 0;
		uint	am_ = 0;
		int		pm_ = 0;
	};
}

#endif // FM_OPMLFO_H
