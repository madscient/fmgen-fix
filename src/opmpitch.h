// ---------------------------------------------------------------------------
//	OPM 系 (OPM/OPP/OPZ) の音程
//	fmgen 0.08 (Copyright (C) cisc 1998, 2003) への追加実装。
//	fmgen 本体と同じ利用条件に従う (リポジトリ直下の readme.txt を参照)。
// ---------------------------------------------------------------------------

#ifndef FM_OPMPITCH_H
#define FM_OPMPITCH_H

#include "types.h"

namespace FM
{
	//	OPM 系は、KC・KF に DT2 と LFO の揺れを足してから、音程の表を引く。
	//	どれも 1/64 半音の単位で、ここではこの単位の値を pitch と呼ぶ:
	//		pitch = オクターブ * 768 + 音名 (0-11) * 64 + KF
	class OPMPitch
	{
	public:
		enum { octave = 768, limit = octave * 8 };

		//	KC は音名のコードの 3・7・11・15 を飛ばす。飛ばされたコードは、次の音名と
		//	同じになる
		static int FromKC(uint kc, uint kf)
		{
			uint note = kc & 15;
			return ((kc >> 4) & 7) * octave + (note - (note >> 2)) * 64 + (kf & 63);
		}

		//	DT2 の量。600・781・950 セント
		static int DT2(uint dt2)
		{
			static const int table[4] = { 0, 384, 500, 608 };
			return table[dt2 & 3];
		}

		//	LFO の揺れ。lfo は深さ (PMD) を掛けた後の値 (-127〜127)。
		//	チップは符号と大きさで持つので、下向きの端数も 0 の側に落ちる
		static int PM(int lfo, uint pms)
		{
			if (pms == 0)
				return 0;
			return pms < 6 ? lfo / (1 << (6 - pms)) : lfo * (1 << (pms - 5));
		}

		//	KSR と DT1 を決めるキーコード (0-31)。DT2 を足した後の値から取る
		static uint KeyCode(int pitch)
		{
			return Clip(pitch) / 192;
		}

		//	1 サンプルの位相の増分。2^20 で 1 周
		static uint Step(int pitch)
		{
			static const Table table;
			pitch = Clip(pitch);
			return table.step[pitch % octave] >> (7 - pitch / octave);
		}

	private:
		static int Clip(int pitch)
		{
			return pitch < 0 ? 0 : pitch >= limit ? limit - 1 : pitch;
		}

		//	1 オクターブの 768 段。チップは 16 段ごとの基点と傾きを持ち、間は KF の下位
		//	4 ビットの重みを足して作る。足す途中の切り捨てのため、段の間隔は揃わない
		struct Table
		{
			uint32	step[octave];

			Table()
			{
				static const uint16 base[48] =
				{
					1299, 1318, 1337, 1356, 1376, 1396, 1416, 1437, 1458, 1479, 1501, 1523,
					1545, 1567, 1590, 1613, 1637, 1660, 1685, 1709, 1734, 1759, 1785, 1811,
					1837, 1864, 1891, 1918, 1946, 1975, 2003, 2032, 2062, 2092, 2122, 2153,
					2185, 2216, 2249, 2281, 2315, 2348, 2382, 2417, 2452, 2488, 2524, 2561,
				};
				static const uint8 slope[37] =
				{
					19, 19, 19, 20, 20, 20, 21, 20, 21, 21, 22, 22,
					22, 22, 23, 23, 23, 24, 24, 24, 25, 25, 26, 26,
					26, 27, 27, 28, 28, 28, 29, 30, 30, 30, 31, 31,
					31,
				};
				for (int i=0; i<octave; i++)
				{
					int n = i >> 4;
					int w[4] = { 5, 8, 15, 32 };
					int sum = n >= 42 && (i & 12) == 12 ? 4 : 0;
					if (n < 37)
						w[0] = slope[n] >> 3, w[1] = slope[n] >> 2, w[2] = slope[n] >> 1, w[3] = slope[n];
					for (int b=0; b<4; b++)
						if (i & (1 << b))
							sum += w[b];
					step[i] = (base[n] + (sum >> 1)) * 32;
				}
			}
		};
	};
}

#endif // FM_OPMPITCH_H
