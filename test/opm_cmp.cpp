// OPM・OPP・OPZ を、ymfm と標本ごとに比べる。
//
// 使い方: opm_cmp <OPM|OPP|OPZ> [--dut <fmgen|ymfm:OPM|ymfm:OPP|ymfm:OPZ>] [--only <組>] [-v]
//   --dut を省くと fmgen。ymfm:<チップ> を渡すと、比べられる側も ymfm にする
//   (同じチップなら違いは 0、別のチップなら違う項目だけが NG になる。判定の点検に使う)
//   --only <組> で、その組だけを走らせる。組は pitch、eg、lfo、noise、wave、level、csm、test
//   -v で、項目ごとの値を全部出す
//
// どちらもチップ本来のレート (1 標本 = 64 クロック) で動かす。項目の番号は doc/plan.md のもの。
// 終了コードは、違いが無ければ 0、あれば 1、使い方の誤りや未実装は 2。
//
// 内部の値 (位相、エンベロープ) を読むため、private と protected を public に置き換えて
// ビルドする (CMakeLists.txt)。fmgen の内部の名前を使うのは FmgenOpm だけ。

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "console.h"

#include "ymfm_opm.h"
#include "ymfm_opz.h"

#include "types.h"
#include "fmgen.h"
#include "opm.h"

namespace {

constexpr uint32_t CLOCK = 4000000;
constexpr uint32_t RATE = CLOCK / 64;

enum class ChipType { OPM, OPP, OPZ };
const char* const kNames[] = { "OPM", "OPP", "OPZ" };

// ---------------------------------------------------------------------------
//  音源の口。見るのはチャンネル 0 の C2 (番地 +18h)
// ---------------------------------------------------------------------------
class Side
{
public:
    virtual ~Side() {}
    virtual void write(int addr, int data) = 0;
    virtual void step() = 0;
    virtual double phase() const = 0;       // 周期の数。1 周で 1 増え、途中で折り返してよい
    virtual double phaseWrap() const = 0;   // phase() が折り返す値
    virtual int eg() const = 0;             // 減衰量 (0〜1023、96 dB)
    virtual int egRate() const = 0;         // いまの段階の速さ (0〜63)
    virtual double amDb() const = 0;        // LFO の AM による減衰 (dB)
    int out = 0;
};

class YmfmTimers : public ymfm::ymfm_interface
{
public:
    void ymfm_set_timer(uint32_t n, int32_t clocks) override { m_left[n] = clocks < 0 ? -1 : clocks; }
    void advance(int clocks)
    {
        for (int n = 0; n < 2; n++)
        {
            if (m_left[n] < 0)
                continue;
            m_left[n] -= clocks;
            if (m_left[n] > 0)
                continue;
            const int64_t over = m_left[n];
            m_left[n] = -1;
            m_engine->engine_timer_expired(n);
            if (m_left[n] >= 0)
                m_left[n] += over;
        }
    }
private:
    int64_t m_left[2] = { -1, -1 };
};

template<class Chip>
class YmfmSide : public Side
{
public:
    YmfmSide() : m_chip(m_intf) { m_chip.reset(); }
    void write(int addr, int data) override
    {
        m_chip.write_address(uint8_t(addr));
        m_chip.write_data(uint8_t(data));
    }
    void step() override
    {
        typename Chip::output_data o;
        m_chip.generate(&o, 1);
        out = o.data[0];
        m_intf.advance(64);
    }
    double phase() const override { return op().m_phase / double(1 << 20); }
    double phaseWrap() const override { return 4096; }
    int eg() const override { return op().debug_eg_attenuation(); }
    int egRate() const override { return op().m_cache.eg_rate[op().debug_eg_state()]; }
    double amDb() const override { return m_chip.m_fm.regs().lfo_am_offset(0) * 96. / 1024; }
private:
    auto& op() const { return *m_chip.m_fm.debug_operator(24); }
    YmfmTimers m_intf;
    mutable Chip m_chip;
};

class FmgenOpm : public Side
{
public:
    FmgenOpm()
    {
        m_chip.Init(CLOCK, RATE);
        m_chip.SetTimerInMix(true);
    }
    void write(int addr, int data) override { m_chip.SetReg(addr, data); }
    void step() override
    {
        FM::Sample b[2] = { 0, 0 };
        m_chip.Mix(b, 1);
        out = b[0];
    }
    double phase() const override { return op().pg_count_ / double(1 << 29); }
    double phaseWrap() const override { return 8; }
    int eg() const override { return op().eg_level_; }
    int egRate() const override { return op().eg_rate_; }
    double amDb() const override { return op().ams_[m_chip.chip.GetAML()] / 8. * 96 / 1024; }
private:
    FM::Operator& op() const { return m_chip.ch[0].op[3]; }
    mutable FM::OPM m_chip;
};

std::unique_ptr<Side> makeYmfm(ChipType t)
{
    switch (t)
    {
    case ChipType::OPM: return std::make_unique<YmfmSide<ymfm::ym2151>>();
    case ChipType::OPP: return std::make_unique<YmfmSide<ymfm::ym2164>>();
    case ChipType::OPZ: return std::make_unique<YmfmSide<ymfm::ym2414>>();
    }
    return nullptr;
}

std::unique_ptr<Side> makeFmgen(ChipType t)
{
    switch (t)
    {
    case ChipType::OPM: return std::make_unique<FmgenOpm>();
    case ChipType::OPP: return nullptr;
    case ChipType::OPZ: return nullptr;
    }
    return nullptr;
}

ChipType gChip = ChipType::OPM;
bool gVerbose = false;
std::function<std::unique_ptr<Side>()> gMakeDut;

// ---------------------------------------------------------------------------
//  2 つの音源に同じ書き込みをする
// ---------------------------------------------------------------------------
struct Pair
{
    std::unique_ptr<Side> d, r;     // 比べられる側と、相手の ymfm

    Pair() : d(gMakeDut()), r(makeYmfm(gChip))
    {
        if (gChip == ChipType::OPZ)
        {
            w(0x15, 0x01);          // 30h の bit0 を取り込めるようにする
            w(0x0a, 0x04);          // 30h の bit0 = 1 で左右の両方に出す
        }
        for (int c = 0; c < 8; c++)
        {
            con(c, 0, 7);
            kf(c, 0);
        }
        for (int i = 0x60; i < 0x80; i++) w(i, 0x7f);
        for (int i = 0xe0; i < 0x100; i++) w(i, 0x0f);
        run(2000);
    }
    void w(int a, int v) { d->write(a, v); r->write(a, v); }
    void step() { d->step(); r->step(); }
    void run(int n) { while (n-- > 0) step(); }

    void con(int c, int fb, int alg) { w(0x20 + c, (gChip == ChipType::OPZ ? 0x00 : 0xc0) | fb << 3 | alg); }
    void kf(int c, int v) { w(0x30 + c, v << 2 | (gChip == ChipType::OPZ ? 1 : 0)); }

    // チャンネル 0 の C2 だけを鳴らす音
    void voice(int ar, int d1r, int d1l, int rr, int ks, int kc, int c0 = 0)
    {
        w(0x28, kc); kf(0, 0);
        w(0x58, 0x01); w(0x78, 0);
        w(0x98, ks << 6 | ar); w(0xb8, d1r); w(0xd8, c0); w(0xf8, d1l << 4 | rr);
    }
    void on() { w(0x08, 0x40); }
    void off() { w(0x08, 0x00); }
};

double cycles(const Side& s, double before)
{
    double v = s.phase() - before;
    return v < 0 ? v + s.phaseWrap() : v;
}

double cents(double a, double b) { return 1200 * std::log2(a / b); }

// ---------------------------------------------------------------------------
//  判定
// ---------------------------------------------------------------------------
int gItems = 0, gNg = 0;

void judge(const char* id, const char* what, double worst, double tol, const char* unit, const char* fmt = "", ...)
{
    char note[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(note, sizeof(note), fmt, ap);
    va_end(ap);
    const bool ng = !(worst <= tol);
    gItems++;
    gNg += ng;
    printf("%s %-4s %s : 最大の差 %.2f %s (許容 %.2f)%s%s\n", ng ? "NG" : "ok", id, what, worst, unit, tol, *note ? "  " : "", note);
}

void verbose(const char* fmt, ...)
{
    if (!gVerbose)
        return;
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

// ---------------------------------------------------------------------------
//  項目
// ---------------------------------------------------------------------------
void pitch()
{
    double worst[4] = {};
    Pair p;
    p.w(0x98, 31);
    for (int dt2 = 0; dt2 < 4; dt2++)
    {
        for (int kc = 0; kc < 0x80; kc++)
        {
            for (int k = 0; k < 64; k++) for (int dt1 = 0; dt1 < 8; dt1++) for (int mul : { 0, 1, 5 })
            {
                // KF の全部を見るのは DT1 0 のときだけ
                if (dt1 && k != 0 && k != 21 && k != 63)
                    continue;
                p.w(0x28, kc); p.kf(0, k); p.w(0x58, dt1 << 4 | mul); p.w(0xd8, dt2 << 6);
                p.on();
                p.step();
                const double pd = p.d->phase(), pr = p.r->phase();
                p.step();
                const double c = cents(cycles(*p.d, pd), cycles(*p.r, pr));
                worst[dt2] = std::max(worst[dt2], std::fabs(c));
                if (k == 0 && dt1 == 0 && mul == 1 && kc == 0x4a)
                    verbose("     DT2 %d KC %02X MUL 1: %+.2f セント\n", dt2, kc, c);
                p.off();
            }
        }
    }
    judge("M17", "音程 (DT2 0、DT1 と KF と MUL を含む)", worst[0], 0.01, "セント");
    judge("M3", "音程 (DT2 1〜3)", std::max({ worst[1], worst[2], worst[3] }), 0.01, "セント",
          "DT2 1・2・3: %.2f・%.2f・%.2f", worst[1], worst[2], worst[3]);
}

void ksr()
{
    double worst[2] = {};
    for (int dt2 = 0; dt2 < 4; dt2++) for (int kc = 0; kc < 0x80; kc++)
    {
        const bool gap = (kc & 3) == 3;
        static Pair p;
        p.voice(31, 5, 15, 15, 3, kc, dt2 << 6);
        p.on();
        p.run(4);
        const int diff = std::abs(p.d->egRate() - p.r->egRate());
        if (gap || dt2)
            worst[gap] = std::max(worst[gap], double(diff));
        else if (diff)
            worst[0] = 99;
        p.off();
        p.run(2);
    }
    judge("M4", "KSR (DT2 を使う音)", worst[0], 0, "段");
    judge("M5", "KSR (無い音名の KC)", worst[1], 0, "段");
}

// 目標の減衰量に着くまでの標本数
int reach(Pair& p, bool dut, bool attack, int limit)
{
    Side& s = dut ? *p.d : *p.r;
    bool peaked = attack;
    for (int i = 0; i < limit; i++)
    {
        s.step();
        if (!peaked && s.eg() < 64)
            peaked = true;
        if (attack ? s.eg() <= 0 : (peaked && s.eg() >= 256))
            return i;
    }
    return -1;
}

// 奇数の速さは、KS 3 とキーコード 1 で 1 を足して作る
void rateVoice(Pair& p, int rate, bool attack)
{
    const int odd = rate & 1, r = rate / 2;
    p.voice(attack ? r : 31, attack ? 0 : r, attack ? 0 : 15, 15, odd ? 3 : 0, odd ? 0x04 : 0x00);
}

void envelope()
{
    struct Group { const char* id; const char* what; bool attack; int lo, hi; double tol; };
    static const Group g[] = {
        { "M7", "減衰の時間 (速さ 2〜5)",   false,  2,  5, 0 },
        { "M19", "減衰の時間 (速さ 6〜59)",  false,  6, 59, 0 },
        { "M6", "減衰の時間 (速さ 60〜63)", false, 60, 63, 0 },
        { "M7", "アタックの時間 (速さ 2〜5)", true, 2, 5, 0 },
        { "M9", "アタックの時間 (速さ 6〜59)", true, 6, 59, 0 },
        { "M8", "アタックの時間 (速さ 60〜63)", true, 60, 63, 0 },
    };
    for (const Group& e : g)
    {
        double worst = 0;
        int at = 0;
        for (int rate = e.lo; rate <= e.hi; rate++)
        {
            Pair p;
            rateVoice(p, rate, e.attack);
            p.on();
            const int limit = 8000000 >> (rate / 4);
            const int a = reach(p, true, e.attack, limit), b = reach(p, false, e.attack, limit);
            double diff = 1000;
            if (a >= 0 && b >= 0)
                diff = std::abs(a - b) * 100. / std::max(b, 3);
            verbose("     %s %2d: %d / %d\n", e.attack ? "アタック" : "減衰", rate, a, b);
            if (diff > worst)
                worst = diff, at = rate;
        }
        judge(e.id, e.what, worst, e.tol, "%", worst > e.tol ? "速さ %d" : "", at);
    }
}

// 乱数で鳴らし、離し、鳴っている途中で値を変えて、減衰量を 1 標本ずつ比べる
void envelopeTrace()
{
    int bad = 0, total = 0, first = -1;
    for (uint32_t seed = 1; seed <= 20; seed++)
    {
        std::mt19937 rng(seed);
        auto below = [&](uint32_t n) { return int(rng() % n); };
        Pair p;
        p.voice(20, 10, 8, 8, 1, 0x4a);
        std::string history;        // 食い違ったときに -v で出す、直前までの操作
        int pd = 1023, pr = 1023;
        bool same = true;
        auto note = [&](const char* fmt, int a, int b) {
            char t[40];
            snprintf(t, sizeof(t), fmt, a, b);
            history += t;
            if (history.size() > 240)
                history.erase(0, history.find(' ', history.size() - 240) + 1);
        };
        auto set = [&](int a, int v) { p.w(a, v); note("%02X=%02X ", a, v); };
        for (int k = 0; k < 400; k++)
        {
            for (int i = below(4); i > 0; i--)
            {
                switch (below(6))
                {
                case 0: set(0x98, below(4) << 6 | below(32)); break;
                case 1: set(0xb8, below(32)); break;
                case 2: set(0xd8, below(4) << 6 | below(32)); break;
                case 3: set(0xf8, below(256)); break;
                case 4: set(0x28, below(128)); break;
                case 5: set(0x78, below(128)); break;
                }
            }
            if (below(3))
                set(0x08, below(2) ? 0x40 : 0x00);
            // 離すのと鳴らすのを 1 標本の間に書いた場合は見ない。ymfm は何も起きず、fmgen は鳴らし直す。
            // 実機では書き込みの間隔がそれより長い
            const int wait = 2 + (below(8) ? below(60) : below(3000));
            for (int n = 0; n < wait; n++)
            {
                p.step();
                total++;
                const int d = p.d->eg(), r = p.r->eg();
                if (d != r)
                {
                    bad++;
                    if (first < 0)
                        first = total;
                    if (same)
                        verbose("     食い違い: 種 %u、最後の操作から %d 標本、減衰量 %d→%d / %d→%d、操作 %s\n",
                                seed, n, pd, d, pr, r, history.c_str());
                }
                same = d == r;
                pd = d;
                pr = r;
            }
            note("(%d) ", wait, 0);
        }
    }
    judge("M19", "エンベロープの軌跡 (乱数の書き込み)", bad * 100. / total, 0, "%", bad ? "食い違った標本 %d / %d、最初は %d" : "", bad, total, first);
}

void rekey()
{
    // リリースの途中で打ち直したときの、減衰量の動き
    double worst = 0;
    for (int ar : { 16, 24, 31 }) for (int wait : { 60, 400, 1500 })
    {
        Pair p;
        p.voice(31, 0, 0, 8, 0, 0x4a);
        p.on(); p.run(200);
        p.w(0x98, ar);
        p.off(); p.run(wait);
        p.on();
        int md = 0, mr = 0;
        for (int i = 0; i < 300; i++)
        {
            p.step();
            md = std::max(md, p.d->eg());
            mr = std::max(mr, p.r->eg());
        }
        verbose("     打ち直し AR %d 待ち %d: 減衰量の最大 %d / %d\n", ar, wait, md, mr);
        worst = std::max(worst, std::abs(md - mr) * 96. / 1024);
    }
    judge("-", "打ち直しの後の、いちばん小さい音", worst, 0, "dB");
}

void lfo()
{
    double rate = 0;
    for (int lf : { 0x80, 0xa3, 0xc7, 0xcf, 0xd0, 0xe8, 0xff })
    {
        double period[2];
        for (int k = 0; k < 2; k++)
        {
            Pair p;
            p.voice(31, 0x80, 0, 15, 0, 0x4a);
            p.w(0x38, 0x03); p.w(0x18, lf); p.w(0x1b, 0); p.w(0x19, 0x7f); p.w(0x19, 0x80);
            p.on(); p.run(4);
            Side& s = k ? *p.r : *p.d;
            const int n = int(std::pow(2., 30) / ((16 + (lf & 15)) << (lf >> 4)) * 5) + 2000;
            double prev = s.amDb();
            int first = -1, last = -1, count = 0;
            for (int i = 0; i < n; i++)
            {
                s.step();
                const double v = s.amDb();
                if (v > prev + 30)
                {
                    if (first < 0) first = i; else count++;
                    last = i;
                }
                prev = v;
            }
            period[k] = count ? double(last - first) / count : -1;
        }
        verbose("     LFRQ %02X: 周期 %.1f / %.1f 標本\n", lf, period[0], period[1]);
        rate = std::max(rate, std::fabs(period[0] / period[1] - 1) * 100);
    }
    judge("-", "LFO の周期", rate, 0.01, "%");

    // 1 周期の間の、揺れの形。LFO はテストレジスタで頭にそろえる
    const int test = gChip == ChipType::OPM ? 0x01 : 0x09;
    double am = 0, pm[3] = {}, base;
    {
        // 揺れていない音の、1 標本あたりの周期の数
        Pair p;
        p.voice(31, 0, 0, 15, 0, 0x4a);
        p.on(); p.step();
        const double x = p.r->phase();
        p.step();
        base = cycles(*p.r, x);
    }
    for (int wf = 0; wf < 3; wf++) for (int depth : { 32, 64, 127 }) for (int sens = 1; sens < 8; sens++)
    {
        Pair p;
        p.voice(31, 0x80, 0, 15, 0, 0x4a);
        p.w(0x18, 0xc0); p.w(0x1b, wf); p.w(0x19, 0x80 | depth); p.w(0x19, depth);
        p.w(0x38, sens << 4 | (sens & 3));
        p.on(); p.w(test, 2); p.run(4); p.w(test, 0);
        std::string line;
        double worstPm = 0;
        for (int i = 0; i < 16; i++)
        {
            p.run(511);
            const double a = p.d->phase(), b = p.r->phase();
            p.step();
            const double cd = cents(cycles(*p.d, a), base), cr = cents(cycles(*p.r, b), base);
            worstPm = std::max(worstPm, std::fabs(cd - cr));
            am = std::max(am, std::fabs(p.d->amDb() - p.r->amDb()));
            char t[32];
            snprintf(t, sizeof(t), " %.0f/%.0f", cd, cr);
            line += t;
            p.run(512);
        }
        if (sens == 7)
            verbose("     W%d 深さ %3d PMS 7:%s\n", wf, depth, line.c_str());
        pm[wf] = std::max(pm[wf], worstPm);
    }
    judge("M1", "PM の形と深さ (のこぎり波)", pm[0], 0.01, "セント");
    judge("M1", "PM の形と深さ (矩形波)", pm[1], 0.01, "セント");
    judge("M1", "PM の形と深さ (三角波)", pm[2], 0.01, "セント");
    judge("-", "AM の形と深さ", am, 0.01, "dB");

    // 音域の端での頭打ち。矩形波で、上と下に最大まで揺らす
    double edge = 0;
    for (int kc : { 0x00, 0x04, 0x0e, 0x6e, 0x7e, 0x7f }) for (int dt2 : { 0, 3 })
    {
        Pair p;
        p.voice(31, 0, 0, 15, 0, kc, dt2 << 6);
        p.kf(0, 63);
        p.w(0x18, 0xe0); p.w(0x1b, 1); p.w(0x19, 0xff); p.w(0x38, 0x70);
        p.on(); p.run(4);
        for (int i = 0; i < 16; i++)
        {
            const double a = p.d->phase(), b = p.r->phase();
            p.step();
            edge = std::max(edge, std::fabs(cents(cycles(*p.d, a), cycles(*p.r, b))));
            p.run(511);
        }
    }
    judge("M1", "PM の、音域の端での頭打ち", edge, 0.01, "セント");

    // ノイズの波形。AM と PM を 1 標本ずつ比べる
    double nam = 0, npm = 0;
    for (int lf : { 0xe0, 0xff, 0xc3 })
    {
        Pair p;
        p.voice(31, 0x80, 0, 15, 0, 0x4a);
        p.w(0x18, lf); p.w(0x1b, 3); p.w(0x19, 0xff); p.w(0x19, 0x50); p.w(0x38, 0x72);
        p.on(); p.run(20000);       // ymfm の波形の表が、一巡ぶん埋まるまで
        for (int i = 0; i < 20000; i++)
        {
            const double a = p.d->phase(), b = p.r->phase();
            p.step();
            npm = std::max(npm, std::fabs(cents(cycles(*p.d, a), cycles(*p.r, b))));
            nam = std::max(nam, std::fabs(p.d->amDb() - p.r->amDb()));
        }
    }
    judge("M16", "LFO のノイズ波形の AM", nam, 0.01, "dB");
    judge("M16", "LFO のノイズ波形の PM", npm, 0.01, "セント");

    // 鳴っていない間も LFO が進むか。黙らせてから鳴らし、AM の位置を比べる
    double silent = 0;
    for (int wait : { 100, 1777, 5000 })
    {
        Pair p;
        p.voice(31, 0x80, 0, 15, 0, 0x4a);
        p.w(0x18, 0xd8); p.w(0x1b, 0); p.w(0x19, 0x7f); p.w(0x38, 0x03);
        p.run(wait);
        p.on();
        for (int i = 0; i < 6000; i++)
        {
            p.step();
            silent = std::max(silent, std::fabs(p.d->amDb() - p.r->amDb()));
        }
    }
    judge("M20", "鳴っていない間の LFO の進み", silent, 0.01, "dB");

    // LFO を止めるビット (テストレジスタの bit1) を立てたままの、AM の掛かり方
    double hold = 0;
    for (int wf : { 0, 1, 2 })
    {
        Pair p;
        p.voice(31, 0x80, 0, 15, 0, 0x4a);
        p.w(0x18, 0xe0); p.w(0x1b, wf); p.w(0x19, 0x7f); p.w(0x38, 0x01);
        p.on(); p.run(1000);
        p.w(test, 2); p.run(100);
        double e[2] = {};
        for (int i = 0; i < 4000; i++)
        {
            p.step();
            e[0] += double(p.d->out) * p.d->out;
            e[1] += double(p.r->out) * p.r->out;
        }
        hold = std::max(hold, std::fabs(10 * std::log10(e[0] / e[1])));
    }
    judge("M18", "LFO を止めている間の AM", hold, 0.1, "dB");
}

void noise()
{
    double worst = 0, level = 0;
    int at = 0;
    for (int nf : { 0, 8, 16, 24, 28, 30, 31 })
    {
        Pair p;
        p.w(0x2f, 0x4a); p.w(0x5f, 1); p.w(0x7f, nf == 16 ? 16 : 0); p.w(0x9f, 31);
        p.w(0xbf, 0); p.w(0xdf, 0); p.w(0xff, 15);
        p.w(0x0f, 0x80 | nf);
        p.w(0x08, 0x47);
        p.run(200);
        int c[2] = {}, prev[2] = {};
        double e[2] = {};
        const int n = 200000;
        for (int i = 0; i < n; i++)
        {
            p.step();
            const int v[2] = { p.d->out, p.r->out };
            for (int k = 0; k < 2; k++)
            {
                c[k] += (v[k] < 0) != (prev[k] < 0);
                prev[k] = v[k];
                e[k] += double(v[k]) * v[k];
            }
        }
        verbose("     NFRQ %2d: 符号の変わる回数 %d / %d、大きさの差 %+.2f dB\n", nf, c[0], c[1], 10 * std::log10(e[0] / e[1]));
        const double diff = std::fabs(double(c[0]) / c[1] - 1) * 100;
        if (diff > worst)
            worst = diff, at = nf;
        level = std::max(level, std::fabs(10 * std::log10(e[0] / e[1])));
    }
    judge("M11", "ノイズの符号が変わる回数", worst, 0.01, "%", worst > 0.01 ? "NFRQ %d" : "", at);
    judge("-", "ノイズの大きさ", level, 0.3, "dB");

    // 符号の並び。出力の遅れの分をずらして比べる
    int bad = 1 << 30;
    {
        Pair p;
        p.w(0x2f, 0x4a); p.w(0x5f, 1); p.w(0x7f, 0); p.w(0x9f, 31); p.w(0xbf, 0); p.w(0xdf, 0); p.w(0xff, 15);
        p.w(0x0f, 0x80 | 29);
        p.w(0x08, 0x47);
        std::vector<int> d, r;
        for (int i = 0; i < 50000; i++)
        {
            if (i == 20000) p.w(0x0f, 0x80 | 7);
            if (i == 30000) p.w(0x0f, 0x80 | 31);
            p.step();
            d.push_back(p.d->out);
            r.push_back(p.r->out);
        }
        for (int lag = 0; lag < 6; lag++)
        {
            int n = 0;
            for (int i = 100; i < 49000; i++)
                n += (d[i + lag] < 0) != (r[i] < 0);
            bad = std::min(bad, n);
        }
    }
    judge("M11", "ノイズの並び", bad, 0, "標本");
}

void wave()
{
    double worst = -200;
    int wa = 0, wf = 0;
    for (int fb : { 0, 4, 7 }) for (int alg = 0; alg < 8; alg++)
    {
        Pair p;
        p.con(0, fb, alg);
        p.w(0x28, 0x3a);
        for (int o = 0; o < 32; o += 8)
        {
            p.w(0x40 + o, 1); p.w(0x60 + o, o == 24 ? 8 : 24); p.w(0x80 + o, 31);
            p.w(0xa0 + o, 0); p.w(0xc0 + o, 0); p.w(0xe0 + o, 0x0f);
        }
        p.w(0x08, 0x78);
        std::vector<double> d, r;
        for (int i = 0; i < 1200; i++)
        {
            p.step();
            d.push_back(p.d->out);
            r.push_back(p.r->out);
        }
        double best = 1e9;
        int lag = 0;
        for (int l = -8; l <= 8; l++)
        {
            double e = 0, s = 0;
            for (int i = 20; i < 1180; i++)
            {
                const double q = d[i + l] - r[i];
                e += q * q;
                s += r[i] * r[i];
            }
            const double v = 10 * std::log10(e / s + 1e-12);
            if (v < best)
                best = v, lag = l;
        }
        verbose("     FB %d ALG %d: 残差 %.1f dB (ずらし %+d 標本)\n", fb, alg, best, lag);
        if (best > worst)
            worst = best, wa = alg, wf = fb;
    }
    judge("M12", "変調した音の波形の残差 (小さいほど近い)", worst, -60, "dB", "ALG %d FB %d", wa, wf);
}

void level()
{
    int m[2][2] = {};
    for (int all = 0; all < 2; all++)
    {
        Pair p;
        for (int c = 0; c < (all ? 8 : 1); c++)
        {
            p.w(0x28 + c, 0x4a);
            for (int o = all ? 0 : 24; o < 32; o += 8)
            {
                p.w(0x40 + o + c, 1); p.w(0x60 + o + c, 0); p.w(0x80 + o + c, 31); p.w(0xe0 + o + c, 15);
            }
            p.w(0x08, (all ? 0x78 : 0x40) | c);
        }
        for (int i = 0; i < 4000; i++)
        {
            p.step();
            m[all][0] = std::max(m[all][0], std::abs(p.d->out));
            m[all][1] = std::max(m[all][1], std::abs(p.r->out));
        }
    }
    judge("-", "正弦波 1 つの最大の大きさ", std::fabs(20 * std::log10(double(m[0][0]) / m[0][1])), 0.1, "dB", "%d / %d", m[0][0], m[0][1]);
    judge("M10", "全部を重ねたときの上限", std::fabs(20 * std::log10(double(m[1][0]) / m[1][1])), 0.1, "dB", "%d / %d", m[1][0], m[1][1]);
}

void csm()
{
    // 周期ごとに、鳴り始めの数と最初の鳴り始め、鳴っていた標本の数を数える
    double first = 0, count = 0, held = 0;
    for (int period : { 1024, 600, 40 })
    {
        Pair p;
        p.voice(31, 0, 0, 15, 0, 0x4a);
        const int ta = 1024 - period;
        p.w(0x10, ta >> 2); p.w(0x11, ta & 3);
        p.w(0x14, 0x81);
        int n[2] = {}, f[2] = { -1, -1 }, loud[2] = {}, prev[2] = { 1023, 1023 };
        const int len = 10000;
        for (int i = 0; i < len; i++)
        {
            p.step();
            const int v[2] = { p.d->eg(), p.r->eg() };
            for (int s = 0; s < 2; s++)
            {
                if (v[s] < 32 && prev[s] >= 32)
                {
                    n[s]++;
                    if (f[s] < 0)
                        f[s] = i;
                }
                loud[s] += v[s] < 32;
                prev[s] = v[s];
            }
        }
        verbose("     CSM 周期 %d: 鳴り始め %d 回 / %d 回、最初 %d / %d 標本、鳴っていた割合 %.2f / %.2f\n",
                period, n[0], n[1], f[0], f[1], double(loud[0]) / len, double(loud[1]) / len);
        count = std::max(count, double(std::abs(n[0] - n[1])));
        first = std::max(first, double(std::abs(f[0] - f[1])));
        held = std::max(held, std::abs(loud[0] - loud[1]) * 100. / len);
    }
    judge("M13", "CSM の鳴り始めの回数", count, 0, "回");
    judge("M13", "CSM の最初の鳴り始め", first, 0, "標本");
    judge("M13", "CSM の鳴っている割合", held, 0, "ポイント");

    // CSM とレジスタの鍵を混ぜ、途中で値を変えて、減衰量を 1 標本ずつ比べる
    int bad = 0, total = 0;
    for (uint32_t seed = 1; seed <= 20; seed++)
    {
        std::mt19937 rng(seed);
        auto below = [&](uint32_t n) { return int(rng() % n); };
        Pair p;
        p.voice(31, 10, 8, 8, 1, 0x4a);
        p.w(0x10, 0xf0);
        p.w(0x14, 0x81);
        for (int k = 0; k < 300; k++)
        {
            switch (below(7))
            {
            case 0: p.w(0x98, below(4) << 6 | (12 + below(20))); break;
            case 1: p.w(0xb8, below(32)); break;
            case 2: p.w(0xf8, below(256)); break;
            case 3: p.w(0x10, 0xc0 + below(64)); break;
            case 4: p.w(0x11, below(4)); break;
            case 5: p.w(0x14, (below(3) ? 0x80 : 0) | (below(4) ? 1 : 0)); break;
            case 6: below(2) ? p.on() : p.off(); break;
            }
            for (int n = 2 + below(below(6) ? 80 : 1500); n > 0; n--)
            {
                p.step();
                total++;
                bad += p.d->eg() != p.r->eg();
            }
        }
    }
    judge("M13", "CSM のエンベロープの軌跡 (乱数の書き込み)", bad * 100. / total, 0, "%", bad ? "食い違った標本 %d / %d" : "", bad, total);

    // CSM の間に書いた TL が、すぐ効くか
    double tl = 0;
    {
        Pair p;
        p.voice(31, 0, 0, 15, 0, 0x4a);
        p.w(0x14, 0x80);
        p.on(); p.run(200);
        p.w(0x78, 0x20);
        p.run(20);
        double e[2] = {};
        for (int i = 0; i < 4000; i++)
        {
            p.step();
            e[0] += double(p.d->out) * p.d->out;
            e[1] += double(p.r->out) * p.r->out;
        }
        tl = std::fabs(10 * std::log10(e[0] / e[1]));
    }
    judge("M21", "CSM の間に書いた TL", tl, 0.1, "dB");
}

void testRegister()
{
    // 位相を 0 に戻し続けるビット (bit3)
    Pair p;
    p.voice(31, 0, 0, 15, 0, 0x4a);
    p.on(); p.run(200);
    p.w(gChip == ChipType::OPM ? 0x01 : 0x09, 0x08);
    p.run(8);
    int lo[2] = { 1 << 30, 1 << 30 }, hi[2] = { -(1 << 30), -(1 << 30) };
    for (int i = 0; i < 2000; i++)
    {
        p.step();
        const int v[2] = { p.d->out, p.r->out };
        for (int k = 0; k < 2; k++)
        {
            lo[k] = std::min(lo[k], v[k]);
            hi[k] = std::max(hi[k], v[k]);
        }
    }
    const int a = hi[0] - lo[0], b = hi[1] - lo[1];
    judge("M14", "テストレジスタの bit3 を立てた間の振れ幅", std::abs(a - b), 16, "", "%d / %d", a, b);
}

bool parseChip(const std::string& s, ChipType& t)
{
    for (int i = 0; i < 3; i++)
        if (s == kNames[i])
        {
            t = ChipType(i);
            return true;
        }
    return false;
}

int usage()
{
    fprintf(stderr, "usage: opm_cmp <OPM|OPP|OPZ> [--dut <fmgen|ymfm:OPM|ymfm:OPP|ymfm:OPZ>]\n"
                    "               [--only <pitch|eg|lfo|noise|wave|level|csm|test>] [-v]\n");
    return 2;
}

}  // namespace

int main(int argc, char** argv)
{
    Console console;
    std::string dut = "fmgen", only;
    if (argc < 2 || !parseChip(argv[1], gChip))
        return usage();
    for (int i = 2; i < argc; i++)
    {
        const std::string a = argv[i];
        if (a == "-v")
            gVerbose = true;
        else if (a == "--dut" && i + 1 < argc)
            dut = argv[++i];
        else if (a == "--only" && i + 1 < argc)
            only = argv[++i];
        else
            return usage();
    }
    ChipType other;
    if (dut == "fmgen")
        gMakeDut = [] { return makeFmgen(gChip); };
    else if (dut.compare(0, 5, "ymfm:") == 0 && parseChip(dut.substr(5), other))
        gMakeDut = [other] { return makeYmfm(other); };
    else
        return usage();
    if (!gMakeDut())
    {
        fprintf(stderr, "fmgen に %s がまだ無い\n", kNames[int(gChip)]);
        return 2;
    }

    printf("%s と ymfm の %s (値は「比べられる側 / ymfm」の順)\n", dut.c_str(), kNames[int(gChip)]);
    const std::pair<const char*, std::vector<void (*)()>> groups[] = {
        { "pitch", { pitch, ksr } },
        { "eg", { envelope, envelopeTrace, rekey } },
        { "lfo", { lfo } },
        { "noise", { noise } },
        { "wave", { wave } },
        { "level", { level } },
        { "csm", { csm } },
        { "test", { testRegister } },
    };
    for (const auto& g : groups)
        if (only.empty() || only == g.first)
            for (auto f : g.second)
                f();
    if (!gItems)
        return usage();
    printf("%d 項目のうち、違い %d\n", gItems, gNg);
    return gNg ? 1 : 0;
}
