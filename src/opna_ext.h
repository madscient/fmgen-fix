// opna_ext.h
//
// fmgen 0.08 (Copyright (C) cisc 1998, 2003) を基にした追加実装。
// fmgen 本体と同じ利用条件に従う (リポジトリ直下の readme.txt を参照)。
//
// fmgen 0.08 (cisc) に存在しない OPNBB (YM2610B) と OPN2C (YM3438) の宣言。
// OPN2 (YM2612) の宣言は opna.h にある。実装は、どれも opna_ext.cpp にある。

#pragma once
#include "opna.h"

namespace FM {

// ===========================================================================
//  OPNBB (YM2610B)
//  OPNB の派生クラス。CH1 と CH4 も鳴る点のみ異なる。
//  実装は opna_ext.cpp にある。
// ===========================================================================
class OPNBB : public OPNB
{
public:
    OPNBB();
    virtual ~OPNBB() {}
    void SetReg(uint addr, uint data);
};

// ===========================================================================
//  OPN2C (YM3438)
//  OPN2 (YM2612) との違いは、DAC が 0 をまたぐ所の段差が無いことだけ
// ===========================================================================
class OPN2C : public OPN2
{
public:
    OPN2C() { dacstep = 0; }
};

}  // namespace FM
