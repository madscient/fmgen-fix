// opna_ext.h
//
// fmgen 0.08 (Copyright (C) cisc 1998, 2003) を基にした追加実装。
// fmgen 本体と同じ利用条件に従う (リポジトリ直下の readme.txt を参照)。
//
// fmgen 0.08 (cisc) に存在しない OPNBB (YM2610B)・OPN2C (YM3438)・OPN2L (YMF276)・
// OPN3L (YMF288) の宣言。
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
//  OPN3L (YMF288)
//  OPNA (YM2608) の派生クラス。ADPCM-B・CSM・プリスケーラが無く、SSG の段が違う。
//  FM・SSG・リズムはチップの中で決まった比で混ざるので、音量の口は SetVolume の 1 つだけにしてある
// ===========================================================================
class OPN3L : public OPNA
{
public:
    OPN3L();
    virtual ~OPN3L() {}
    void SetReg(uint addr, uint data);
    uint GetReg(uint addr);
    uint ReadStatusEx() { return status & stmask & 0x03; }
    void SetVolume(int db);     // 単位は SetVolumeFM と同じ、約 1/2 dB

private:
    using OPNA::SetVolumeFM;
    using OPNA::SetVolumePSG;
    using OPNA::SetVolumeADPCM;
    using OPNA::SetVolumeRhythmTotal;
    using OPNA::SetVolumeRhythm;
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

// ===========================================================================
//  OPN2L (YMF276)
//  OPN2 (YM2612) との違いは、オペレータの 14 ビットを切らずに出すことと、DAC の段差が無いこと
// ===========================================================================
class OPN2L : public OPN2
{
public:
    OPN2L() { dacstep = 0; outshift = 0; }
};

}  // namespace FM
