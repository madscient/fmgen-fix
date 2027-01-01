// ---------------------------------------------------------------------------
//	OPN 系 (OPN/OPNA/OPNB/OPN2) の音程
//	fmgen 0.08 (Copyright (C) cisc 1998, 2003) への追加実装。
//	fmgen 本体と同じ利用条件に従う (リポジトリ直下の readme.txt を参照)。
// ---------------------------------------------------------------------------

#ifndef FM_OPNPITCH_H
#define FM_OPNPITCH_H

#include "types.h"

namespace FM
{
	//	pitch は、ブロック (bit13-11) と F-Number (bit10-0) を並べた値
	class OPNPitch
	{
	public:
		enum { mask = 0x3fff };

		//	DT と KSR を決める値 (0-31)。LFO の揺れは入らない
		static uint KeyCode(int pitch)
		{
			uint note = (pitch >> 7) & 15;
			return ((pitch >> 11) & 7) << 2 | (note >= 8 ? 2 : 0) | (note == 7 || note > 8 ? 1 : 0);
		}

		//	1 サンプルに進む位相。2^20 で 1 周。lfo は LFO の位置 (0-31)
		static uint Step(int pitch, uint pms, int lfo)
		{
			uint fnum = (pitch & 0x7ff) * 2;
			uint pm = PM(fnum >> 5, pms, lfo);
			fnum = lfo & 16 ? fnum - pm : fnum + pm;
			return (fnum & 0xfff) << ((pitch >> 11) & 7) >> 2;
		}

	private:
		//	F-Number の揺れ。high は F-Number の上位 7 ビット。揺れは滑らかではなく、半周の
		//	4 分の 1 ごとの 8 段になる。表の値は high の 1/4 が単位で、ビットごとに端数を捨ててから足す
		static uint PM(uint high, uint pms, int lfo)
		{
			static const uint8 depth[8][8] =
			{
				{ 0, 0, 0, 0, 0, 0, 0, 0 },
				{ 0, 0, 0, 0, 1, 1, 1, 1 },
				{ 0, 0, 0, 1, 1, 1, 2, 2 },
				{ 0, 0, 1, 1, 2, 2, 3, 3 },
				{ 0, 0, 1, 2, 2, 2, 3, 4 },
				{ 0, 0, 2, 3, 4, 4, 5, 6 },
				{ 0, 0, 2, 3, 4, 4, 5, 6 },
				{ 0, 0, 2, 3, 4, 4, 5, 6 },
			};
			uint n = depth[pms][(lfo & 8 ? ~lfo : lfo) & 7];
			uint pm = (n & 4 ? high : 0) + (n & 2 ? high >> 1 : 0) + (n & 1 ? high >> 2 : 0);
			return pm << (pms > 5 ? pms - 5 : 0) >> 2;
		}
	};
}

#endif // FM_OPNPITCH_H
