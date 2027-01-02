// opna_ext.cpp
//
// fmgen 0.08 (Copyright (C) cisc 1998, 2003) を基にした追加実装。
// fmgen 本体と同じ利用条件に従う (リポジトリ直下の readme.txt を参照)。
//
// OPNBB (YM2610B) と OPN2 (YM2612)・OPN2C (YM3438)・OPN2L (YMF276)、OPN3L (YMF288) の実装。
// Channel4::SetMS/SetFB/Mute 等の inline 関数は fmgeninl.h で定義されるため、
// fmgen.h → fmgeninl.h の順で include してから各実装を記述する。
#include "headers.h"
#include "misc.h"      // Limit()
#include "fmgen.h"     // Channel4, Operator, ISample 等
#include "fmgeninl.h"  // Channel4::SetMS, SetFB, Mute, StoreSample 等 inline 定義
#include "opna_ext.h"  // OPNBB/OPN2 クラス宣言 (opna.h を内部でinclude)

#define BUILD_OPNB     // OPNB の実装 (ADPCMAMix 等) を opna.cpp が提供するため
                       // このファイルでは OPNB 系の静的変数再定義を避けるためのガード

namespace FM {

// ===========================================================================
//  OPNBB
// ===========================================================================
OPNBB::OPNBB() : OPNB() {}

void OPNBB::SetReg(uint addr, uint data)
{
    addr &= 0x1ff;
    if (addr == 0x28) {
        // OPNB (YM2610) と違い、CH1 と CH4 の鍵も受ける
        OPNABase::SetReg(addr, data);
    } else {
        OPNB::SetReg(addr, data);
    }
}

// ===========================================================================
//  OPN3L
// ===========================================================================
OPN3L::OPN3L()
{
    extdac = false;
    psg.SetType(PSG::typeYMF288);
}

void OPN3L::SetReg(uint addr, uint data)
{
    addr &= 0x1ff;
    if ((addr >= 0x2d && addr <= 0x2f) || (addr >= 0x100 && addr <= 0x10f))
        return;
    // 割り込みのフラグの制御だけは残っている
    if (addr == 0x110)
        data &= 0x83;
    // CSM が無い。bit7 だけでは、CH3 は普通に鳴る
    if (addr == 0x27 && (data & 0xc0) == 0x80)
        data &= 0x3f;
    OPNA::SetReg(addr, data);
}

uint OPN3L::GetReg(uint addr)
{
    if (addr < 0x0e)
        return psg.GetReg(addr);
    return addr == 0xff ? 1 : 0;    // YM2608 互換モードの識別コード
}

void OPN3L::SetVolume(int db)
{
    SetVolumeFM(db);
    SetVolumePSG(db);
    SetVolumeRhythmTotal(db);
}

// ===========================================================================
//  OPN2
// ===========================================================================
OPN2::OPN2()
    : dacen(false), dacout(0)
{
    memset(fnum,  0, sizeof(fnum));
    memset(fnum3, 0, sizeof(fnum3));

    // OPN 同様、全チャンネルに chip と動作モード (typeN) を設定する。
    // Reset() → Channel4::Reset() → Operator::Reset() → Chip::GetRatio()
    // が呼ばれる前に SetChip を完了させておくことが必須。
    csmch = &ch[2];
    for (int i = 0; i < 6; i++) {
        ch[i].SetChip(&chip);
        ch[i].SetType(FM::typeN);
    }
}

bool OPN2::Init(uint c, uint r, bool ipflag, const char*)
{
    if (!SetRate(c, r, ipflag))
        return false;
    Reset();
    SetVolumeFM(0);
    SetChannelMask(0);
    return true;
}

bool OPN2::SetRate(uint c, uint r, bool /*ipflag*/)
{
    // YM2612 (OPN2) の FM クロックは masterClock/144 だが、
    // fmgen の OPNBase::SetPrescaler は clock/6/12 = clock/72 で
    // fmclock を計算する。これはYM2203(OPN)向けの設計で、
    // YM2612 に 7.67MHz をそのまま渡すと fmclock = 7670453/72 ≒ 106534 Hz
    // となり、正しい値 7670453/144 ≒ 53267 Hz の2倍 (1オクターブ高い) になる。
    // clock を 2 で割ってから渡すことで fmclock = clock/2/72 = clock/144 が得られ
    // YM2203 との周波数整合が取れる。
    // (内部 ratio / chip.SetRatio もこの値を使うため PSG なし・ADPCM なしの
    //  OPN2 では副作用はない。タイマー精度も clock/2 ベースになるが許容範囲内)
    OPNBase::Init(c / 2, r);
    RebuildTimeTable();
    return true;
}

void OPN2::Reset()
{
    fnum2[0] = fnum2[1] = 0;
    for (int i = 0x20; i < 0x28; i++) SetReg(i, 0);
    for (int i = 0x30; i < 0xc0; i++) SetReg(i, 0);
    for (int i = 0x130; i < 0x1c0; i++) SetReg(i, 0);

    dacen  = false;
    dacout = 0;

    OPNBase::Reset();
    lfo = OPNLFO();
    for (int i = 0; i < 6; i++) {
        pan[i] = 3;
        ch[i].Reset();
    }
}

void OPN2::SetStatus(uint bits)
{
    if (!(status & bits)) {
        status |= bits;
        Intr(true);
    }
}

void OPN2::ResetStatus(uint bit)
{
    status &= ~bit;
    if (!status)
        Intr(false);
}

void OPN2::SetChannelMask(uint mask)
{
    for (int i = 0; i < 6; i++)
        ch[i].Mute(!!(mask & (1 << i)));
}

void OPN2::SetReg(uint addr, uint data)
{
    if (addr >= 0x200) return;

    const bool port1 = (addr >= 0x100);
    const int  base  = port1 ? 3 : 0;
    int c = addr & 3;

    switch (addr & ~0x100u)
    {
    // テスト。bit3 の間、位相を 0 に戻し続ける
    case 0x21:
        if (!port1) chip.SetPGHold((data & 0x08) != 0);
        break;

    // LFO
    case 0x22:
        if (!port1) lfo.SetControl(data);
        break;

    // タイマー (port0 のみ)
    case 0x24: case 0x25:
        if (!port1) SetTimerA(addr, data);
        break;
    case 0x26:
        if (!port1) SetTimerB(data);
        break;
    case 0x27:
        if (!port1) SetMode(data);
        break;

    // Key On/Off
    case 0x28:
        if (!port1 && (data & 3) < 3) {
            int chi = (data & 3) + ((data & 4) ? 3 : 0);
            ch[chi].KeyControl(data >> 4);
        }
        break;

    // DAC (port0 のみ)
    case 0x2a:
        if (!port1)
            dacout = (static_cast<int>(data) - 0x80) * 2;
        break;
    case 0x2b:
        if (!port1)
            dacen = (data & 0x80) != 0;
        break;

    // YM2612 のプリスケーラは 1/6 固定。OPN/OPNA と違い 0x2D-0x2F では切り替わらない
    case 0x2d: case 0x2e: case 0x2f:
        break;

    // F-Number 下位
    case 0xa0: case 0xa1: case 0xa2:
        if (c < 3) {
            fnum[c + base] = data + fnum2[0] * 0x100;
            ch[c + base].SetFNum(fnum[c + base]);
        }
        break;
    // F-Number 上位
    case 0xa4: case 0xa5: case 0xa6:
        if (c < 3)
            fnum2[0] = static_cast<uint8>(data);
        break;

    // CSM 効果音モード F-Number (port0 のみ)
    case 0xa8: case 0xa9: case 0xaa:
        if (!port1 && c < 3)
            fnum3[c] = data + fnum2[1] * 0x100;
        break;
    case 0xac: case 0xad: case 0xae:
        if (!port1 && c < 3)
            fnum2[1] = static_cast<uint8>(data);
        break;

    // FB / Algorithm
    case 0xb0: case 0xb1: case 0xb2:
        if (c < 3) {
            ch[c + base].SetFB((data >> 3) & 7);
            ch[c + base].SetAlgorithm(data & 7);
        }
        break;

    // PAN / LFO sensitivity
    case 0xb4: case 0xb5: case 0xb6:
        if (c < 3) {
            pan[c + base] = (data >> 6) & 3;
            ch[c + base].SetMS(data);
        }
        break;

    // オペレータパラメータ
    default:
        if (c < 3)
            OPNBase::SetParameter(&ch[c + base], addr, data);
        break;
    }
}

void OPN2::Mix(Sample* buffer, int nsamples)
{
    // F-Number セット (CSM 効果音モード対応)
    for (int i = 0; i < 6; i++) {
        if (i != 2)
            ch[i].SetFNum(fnum[i]);
    }
    SetCh3FNum(fnum[2], fnum3);

    // CSM の鍵が変わる所で区切る
    for (int n; nsamples > 0; buffer += n * 2, nsamples -= n) {
        n = BeginFMBlock(nsamples);
        MixBlock(buffer, n);
        EndBlock(n);
    }
}

// チップはチャンネルごとに、オペレータを 9 ビットに切って S1・S3・S2・S4 の順に足し、足すたびに
// 9 ビットに収める。DAC は 9 ビットで、6 チャンネルを順に出すので、チャンネルの和は頭打ちにならない。
// YMF276 は 14 ビットのまま同じことをする。YMF276 の 6 チャンネルの和が、どこで頭打ちになるかは分かっていない
//
// YM2612 の DAC は、0 をまたぐ所で大きく跳ぶ。チャンネルごとに起き、出さない側にも同じだけ出る。大きさは
// 実チップの録音から解いた (7.0〜7.3 段、出さない側は 6.6〜7.2 段)。無音に直流が乗らないように、負の側だけを下げる
void OPN2::MixBlock(Sample* buffer, int nsamples)
{
    int act = 0;
    for (int i = 0; i < 6; i++)
        act |= ch[i].Prepare() << (i * 2);

    if (!(act & 0x555) && !dacen) {
        ClockLFO(chip.Skip(nsamples));
        return;
    }

    const int hi = 0x1fff >> outshift, lo = ~hi;
    Sample* limit = buffer + nsamples * 2;
    for (Sample* dest = buffer; dest < limit; dest += 2) {
        chip.Clock();
        ClockLFO(chip.GetTicks());

        ISample l = 0, r = 0;
        for (int i = 0; i < 6; i++) {
            ISample s = 0;
            const int a = act >> (i * 2);
            if (a & 1) {
                a & 2 ? ch[i].CalcL() : ch[i].Calc();
                s = ch[i].OutM1() >> outshift;
                s = Limit(s + (ch[i].OutM2() >> outshift), hi, lo);
                s = Limit(s + (ch[i].OutC1() >> outshift), hi, lo);
                s = Limit(s + (ch[i].OutC2() >> outshift), hi, lo);
            }
            // DAC モードでは、CH6 の音だけが DAC の値に置き換わる。中の計算は進み続ける
            if (i == 5 && dacen)
                s = dacout << (5 - outshift);
            if (pan[i] & 2) l += s;
            if (pan[i] & 1) r += s;
            if (s < 0) l -= dacstep, r -= dacstep;
        }
        // 切った桁を、ほかのチップと同じ大きさに戻す。14 ビットの 6 チャンネルは、音量を上げると 32 ビットを越える
        StoreSample(dest[0], ISample(((long long)l * fmvolume) >> (14 - outshift)));
        StoreSample(dest[1], ISample(((long long)r * fmvolume) >> (14 - outshift)));
    }
}

}  // namespace FM
