// ---------------------------------------------------------------------------
//	OPP と OPZ の、TL を少しずつ動かす機能
//	fmgen 0.08 (Copyright (C) cisc 1998, 2003) への追加実装。
//	fmgen 本体と同じ利用条件に従う (リポジトリ直下の readme.txt を参照)。
// ---------------------------------------------------------------------------

#ifndef FM_TLRAMP_H
#define FM_TLRAMP_H

#include "types.h"

namespace FM
{
	//	TL を bit7 = 1 で書くと、(00h〜07h の値 + 1) サンプルごとに 1/8 段ずつ、新しい TL に
	//	近づく。bit7 = 0 で書くと、すぐに変わる。
	//	大きさ (level) は 1/8 段の単位 (0-1023)、slot は TL のレジスタの番地の下 5 ビット
	class TLRamp
	{
	public:
		//	stop: 大きくなる向き (TL を下げる向き) に動くとき、目標の何段上で止まるか。1/8 段の単位
		explicit TLRamp(uint stop) : stop_(stop) {}

		void	Reset()
		{
			*this = TLRamp(stop_);
		}

		//	00h〜07h
		void	SetSpeed(uint ch, uint data)
		{
			speed_[ch] = uint8(data);
		}

		//	60h〜7Fh。すぐに変わったら true
		bool	SetTL(uint slot, uint data)
		{
			goal_[slot] = uint16((data & 0x7f) * 8);
			moving_[slot] = (data & 0x80) != 0;
			if (!moving_[slot])
				level_[slot] = goal_[slot];
			return !moving_[slot];
		}

		uint	GetLevel(uint slot) const { return level_[slot]; }

		//	1 サンプル進める。動いた slot ごとに apply(slot, level) を呼ぶ
		template<class F> void Clock(F apply)
		{
			for (uint ch=0; ch<8; ch++)
			{
				// 一致だけを見る。数えている途中で速くすると、255 を回ってから一致する
				if (count_[ch] != speed_[ch])
				{
					count_[ch]++;
					continue;
				}
				count_[ch] = 0;
				for (uint slot=ch; slot<32; slot+=8)
				{
					if (!moving_[slot])
						continue;
					if (level_[slot] < goal_[slot])
						apply(slot, uint(++level_[slot]));
					else if (level_[slot] > goal_[slot] + stop_)
						apply(slot, uint(--level_[slot]));
					else
						moving_[slot] = false;
				}
			}
		}

	private:
		uint	stop_;
		uint8	speed_[8] = {};
		uint8	count_[8] = {};
		uint16	level_[32] = {};
		uint16	goal_[32] = {};
		bool	moving_[32] = {};
	};
}

#endif // FM_TLRAMP_H
