// ---------------------------------------------------------------------------
//	OPNA/OPNB/OPN2 の LFO
//	fmgen 0.08 (Copyright (C) cisc 1998, 2003) への追加実装。
//	fmgen 本体と同じ利用条件に従う (リポジトリ直下の readme.txt を参照)。
// ---------------------------------------------------------------------------

#ifndef FM_OPNLFO_H
#define FM_OPNLFO_H

#include "types.h"

namespace FM
{
	class OPNLFO
	{
	public:
		//	22h
		void	SetControl(uint data)
		{
			freq_ = data & 7;
			on_ = (data & 8) != 0;
		}

		//	1 サンプル進める
		void	Clock()
		{
			static const uint8 period[8] = { 108, 77, 71, 67, 62, 44, 8, 5 };

			out_ = pos_;
			// 一致は、period の立っているビットだけで見る。数えている途中で速さを変えると、
			// period を越えた所で一致することがある
			if ((count_ & period[freq_]) == period[freq_])
			{
				count_ = 0;
				pos_ = (pos_ + 1) & 0x7f;
			}
			count_++;
			// 止めても位置が 0 に戻るだけで、AM は掛かり続ける
			if (!on_)
				pos_ = 0;
		}

		//	AM。0-126 の三角波で、いちばん深い所から始まる
		uint	GetAM() const { return ((out_ & 0x40 ? out_ : ~out_) & 0x3f) * 2; }
		//	PM の位置。0-31
		int		GetPM() const { return int(out_ >> 2); }

	private:
		uint	freq_ = 0;
		bool	on_ = false;
		uint	count_ = 0;
		uint	pos_ = 0;		// 0-127 で 1 周
		uint	out_ = 0;
	};
}

#endif // FM_OPNLFO_H
