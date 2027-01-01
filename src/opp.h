// ---------------------------------------------------------------------------
//	YM2164 (OPP)
//	fmgen 0.08 (Copyright (C) cisc 1998, 2003) への追加実装。
//	fmgen 本体と同じ利用条件に従う (リポジトリ直下の readme.txt を参照)。
// ---------------------------------------------------------------------------

#ifndef FM_OPP_H
#define FM_OPP_H

#include "opm.h"
#include "tlramp.h"

namespace FM
{
	//	使い方は OPM と同じ。OPM と違うのは次の 4 つ:
	//	・TL を少しずつ動かす機能 (tlramp.h)。速さは 00h〜07h
	//	・テストレジスタは 09h。01h は、チャンネル 2 の TL が動く速さ
	//	・09h の bit4 で、00h〜07h と 20h〜FFh を FFh で塗る
	//	・タイマー B の 1 カウントは 2048 クロック (OPM は 1024)
	class OPP : public OPM
	{
	public:
		OPP();

		void	SetReg(uint addr, uint data);
		void	Reset();

	private:
		void	ClockLevel(uint ticks);

		TLRamp	ramp_;
		bool	fill_ = false;		// 塗っている間。塗る範囲への書き込みは残らない
	};
}

#endif // FM_OPP_H
