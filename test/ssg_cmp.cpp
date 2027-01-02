// fmgen の SSG (PSG クラス) を、Nuked-OPNB の SSG と比べる。
//
//   ssg_cmp [-v]
//
// 段の大きさ (S4・S7) だけは、実チップ 3 台の録音と比べる。
//
// 全体の音量は比べない。SSG はチップでも FM と別の端子から出て、つり合いは基板が決める。どちらも、自分のいちばん
// 大きい段 (固定音量 15) を 1 として比べる。
// fmgen の SSG は出力のレートで刻むので、相手の 1 周期 (マスタークロック 6 つ) と同じ、十分に高いレートで動かす。
// 違いが無ければ終了コード 0、あれば 1。
//
// 内部の値を読むため、private と protected を public に置き換えてビルドする (CMakeLists.txt)。
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "console.h"

#include "types.h"
#include "opna.h"
#include "opna_ext.h"
#include "psg.h"

extern "C" {
#include NUKED_OPNB_H
}

namespace {

constexpr int CLOCK = 8000000;          // YM2610 のマスタークロック
constexpr int RATE = CLOCK / 6;
constexpr double COUNT = 32 / 6.;       // SSG の計数 1 つの長さ (サンプル)

bool gVerbose = false;
int gItems = 0, gNg = 0;

using Regs = std::vector<std::pair<int, int>>;
using Wave = std::vector<double>;

class Ref
{
public:
    Ref()
    {
        OPNB_Reset(&c, opnb_type_ym2610b, nullptr, nullptr);
        for (int i = 0; i < 24 * 10; i++) step();
    }
    void write(int reg, int data)
    {
        OPNB_Write(&c, 0, uint8_t(reg));
        for (int i = 0; i < 24; i++) step();
        OPNB_Write(&c, 1, uint8_t(data));
        for (int i = 0; i < 2; i++) step();
    }
    double step()
    {
        int32_t b[3];
        OPNB_Clock(&c, b);
        return b[2];
    }
private:
    opnb_t c;
};

class Dut
{
public:
    Dut() { p.SetClock(CLOCK / 8, RATE); p.Reset(); }
    void write(int reg, int data) { p.SetReg(reg, uint8(data)); }
    double step()
    {
        PSG::Sample b[2] = { 0, 0 };
        p.Mix(b, 1);
        return b[0];
    }
    PSG p;
};

template<class S> Wave render(S& s, const Regs& regs, int samples)
{
    for (const auto& r : regs) s.write(r.first, r.second);
    Wave w(samples);
    for (auto& x : w) x = s.step();
    return w;
}
template<class S> Wave render(const Regs& regs, int samples)
{
    auto s = std::make_unique<S>();
    return render(*s, regs, samples);
}

// いちばん大きい段の大きさ。矩形波の振れ幅で測る
double swing(const Wave& w)
{
    const auto m = std::minmax_element(w.begin(), w.end());
    return *m.second - *m.first;
}
template<class S> double fullSwing()
{
    static const double v = swing(render<S>(Regs{ { 0, 100 }, { 1, 0 }, { 7, 0x3e }, { 8, 15 } }, 20000));
    return v;
}

void judge(const char* id, const std::string& what, double worst, double limit, const char* unit, const std::string& at = "")
{
    const bool ng = !(worst <= limit);
    gItems++;
    gNg += ng;
    printf("%s %-4s %s : 最大の差 %.2f %s (許容 %.2f)%s%s\n", ng ? "NG" : "ok", id, what.c_str(), worst, unit, limit, at.empty() ? "" : "  ", at.c_str());
    fflush(stdout);
}
double dB(double a) { return a > 1e-9 ? 20 * std::log10(a) : -120; }
std::string text(const char* f, double a, double b, double c)
{
    char t[120];
    snprintf(t, sizeof(t), f, a, b, c);
    return t;
}

// 中央を横切る回数
int edges(const Wave& w)
{
    const auto m = std::minmax_element(w.begin(), w.end());
    const double mid = (*m.first + *m.second) / 2;
    int n = 0;
    for (size_t i = 1; i < w.size(); i++) n += (w[i] > mid) != (w[i - 1] > mid);
    return n;
}

// ---------------------------------------------------------------------------
void tone()
{
    double worst = 0;
    std::string at;
    for (int tp : { 0, 1, 2, 3, 7, 50, 253, 1000, 4095 })
    {
        const Regs r{ { 0, tp & 255 }, { 1, tp >> 8 }, { 7, 0x3e }, { 8, 15 } };
        const int n = std::max(400000, int(tp * COUNT * 80));
        const double a = edges(render<Dut>(r, n)), b = edges(render<Ref>(r, n));
        // 端の 1 つは、始まりの位相で変わる
        const double cents = std::fabs(a - b) <= 1 ? 0 : a && b ? std::fabs(1200 * std::log2(a / b)) : 9999;
        if (gVerbose)
            printf("     TP %d: 変わり目 %.0f / %.0f\n", tp, a, b);
        if (cents > worst)
            worst = cents, at = text("TP %.0f (変わり目 %.0f / %.0f)", tp, a, b);
    }
    judge("S1", "トーンの音程", worst, 1, "セント", at);
}

void noise()
{
    for (bool again : { false, true })
    {
        double worst = 0;
        std::string at;
        for (int np : { 0, 1, 2, 5, 16, 31 })
        {
            const Regs r{ { 6, np }, { 7, 0x37 }, { 8, 15 } };
            Dut d;
            Ref ref;
            render(d, r, 1000);
            if (again)
                d.p.SetClock(CLOCK / 8, RATE);      // レートやプリスケーラの切り替えで呼ばれる
            const int n = 2000000;
            const double a = edges(render(d, {}, n)), b = edges(render(ref, r, n));
            const double cents = a && b ? std::fabs(1200 * std::log2(a / b)) : 9999;
            if (gVerbose)
                printf("     NP %d: 変わり目 %.0f / %.0f\n", np, a, b);
            if (cents > worst)
                worst = cents, at = text("NP %.0f (変わり目 %.0f / %.0f)", np, a, b);
        }
        // 乱数なので、数え方だけで数 % はぶれる
        judge("S2", again ? "ノイズの高さ (SetClock を呼び直した後)" : "ノイズの高さ", worst, 60, "セント", at);
    }

    // 0 と 1 が続く長さの分布。同じ 17 ビットの乱数器なら、ほぼ同じになる
    const Regs r{ { 6, 1 }, { 7, 0x37 }, { 8, 15 } };
    auto runs = [&](const Wave& w) {
        const auto m = std::minmax_element(w.begin(), w.end());
        const double mid = (*m.first + *m.second) / 2;
        std::vector<double> h(8);
        double total = 0;
        size_t from = 0;
        for (size_t i = 1; i < w.size(); i++)
        {
            if ((w[i] > mid) == (w[i - 1] > mid))
                continue;
            const int len = int(std::lround((i - from) / (COUNT * 2)));
            h[std::min(std::max(len, 0), 7)]++;
            total++;
            from = i;
        }
        for (auto& x : h) x = x * 100 / total;
        return h;
    };
    const auto a = runs(render<Dut>(r, 3000000)), b = runs(render<Ref>(r, 3000000));
    double worst = 0;
    std::string at;
    for (int i = 0; i < 8; i++)
    {
        if (gVerbose)
            printf("     続く長さ %d: %.1f%% / %.1f%%\n", i, a[i], b[i]);
        if (std::fabs(a[i] - b[i]) > worst)
            worst = std::fabs(a[i] - b[i]), at = text("長さ %.0f (%.1f / %.1f)", i, a[i], b[i]);
    }
    judge("S3", "ノイズの続く長さの割合", worst, 2, "ポイント", at);
}

// 実チップの、エンベロープの上から 30 段の大きさ (dB)。台ごとに 3 本の録音の中央値。YM2608 が 2 台と、YM2610B が 1 台。
// 固定音量 v は、上から (15 - v) * 2 段目と同じ大きさ。下の 2 段は、どの台でも雑音に隠れる
const double MEASURED[3][30] = {
    { 0.00, -1.15, -2.50, -4.09, -5.68, -6.86, -8.23, -9.86, -11.31, -12.49, -13.82, -15.41, -17.06, -18.23, -19.63,
      -21.19, -22.66, -23.86, -25.19, -26.83, -28.58, -29.80, -31.20, -32.99, -34.58, -35.86, -37.61, -40.03, -42.98, -46.32 },
    { 0.00, -1.26, -2.71, -4.42, -6.08, -7.35, -8.79, -10.48, -11.98, -13.20, -14.61, -16.26, -17.92, -19.12, -20.49,
      -22.05, -23.45, -24.53, -25.86, -27.36, -29.03, -30.14, -31.53, -33.19, -35.06, -36.63, -38.54, -40.84, -44.07, -49.88 },
    { 0.00, -1.25, -2.68, -4.36, -5.99, -7.21, -8.61, -10.25, -11.74, -12.92, -14.29, -15.87, -17.49, -18.67, -20.01,
      -21.62, -23.07, -24.23, -25.55, -27.11, -28.86, -30.09, -31.46, -33.04, -34.57, -35.96, -37.51, -39.28, -41.87, -45.14 },
};

// 3 台の幅から、どれだけ外れているか
double outside(int step, double x)
{
    double lo = 0, hi = -200;
    for (const auto& m : MEASURED) lo = std::min(lo, m[step]), hi = std::max(hi, m[step]);
    return std::max({ 0., x - hi, lo - x });
}

void level()
{
    double worst = 0;
    std::string at;
    for (int v = 1; v < 16; v++)
    {
        const Regs r{ { 0, 100 }, { 1, 0 }, { 7, 0x3e }, { 8, v } };
        const double a = dB(swing(render<Dut>(r, 20000)) / fullSwing<Dut>()), b = dB(swing(render<Ref>(r, 20000)) / fullSwing<Ref>());
        const double d = outside((15 - v) * 2, a);
        if (gVerbose)
            printf("     音量 %2d: %.2f dB、実チップの幅から %.2f (Nuked %.2f)\n", v, a, d, b);
        if (d > worst)
            worst = d, at = text("音量 %.0f (%.2f dB)", v, a, 0);
    }
    judge("S4", "固定音量の段が、実チップ 3 台の幅から外れる量", worst, 0.02, "dB", at);
}

// トーンもノイズも切って、音量だけを動かしたときの振れ幅。音量で波形を作る鳴らし方 (PCM) で効く。
// fmgen は矩形波を上下に振り分けて出すので、0 から上にだけ振れるチップの -1/2 倍になる。直さないと決めた違いで、
// ここでは、その形のままかを見る
void dac()
{
    auto jump = [](auto s, double full) {
        render(*s, Regs{ { 7, 0x3f }, { 8, 0 } }, 1000);
        const double a = s->step();
        s->write(8, 15);
        for (int i = 0; i < 100; i++) s->step();
        return (s->step() - a) / full;
    };
    const double a = jump(std::make_unique<Dut>(), fullSwing<Dut>()), b = jump(std::make_unique<Ref>(), fullSwing<Ref>());
    judge("S5", "トーンを切って音量を動かした振れ幅 (相手の -1/2 倍から)", std::fabs(a + b / 2), 0.05, "", text("%.2f / %.2f", a, b, 0));
}

// 32 段のエンベロープ。トーンとノイズを切って、階段をそのまま見る
void envelope()
{
    // 形。段の長さの真ん中を拾って並べる
    const int ep = 40;
    const double len = ep * COUNT;
    double worst = 0;
    std::string at;
    for (int shape = 0; shape < 16; shape++)
    {
        const Regs r{ { 7, 0x3f }, { 8, 16 }, { 11, ep }, { 12, 0 }, { 13, shape } };
        const int n = int(len * 32 * 4);
        const Wave a = render<Dut>(r, n), b = render<Ref>(r, n);
        int bad = 0;
        for (int i = 2; i < 32 * 4 - 2; i++)
        {
            // 相手は、段が 1 つずれて始まる
            auto pick = [&](const Wave& w, double full, double late) { return dB(std::fabs(w[size_t((i + 0.5) * len + late)]) / full); };
            const double x = pick(a, fullSwing<Dut>() / 2, 0), y = pick(b, fullSwing<Ref>(), COUNT * 2);
            const bool same = std::fabs(x - y) < 3.5 || (x < -40 && y < -40);
            bad += !same;
        }
        if (gVerbose)
            printf("     形 %2d: 食い違う段 %d / 124\n", shape, bad);
        if (bad > worst)
            worst = bad, at = text("形 %.0f", shape, 0, 0);
    }
    judge("S6", "エンベロープの形 (124 段のうち)", worst, 0, "段", at);

    worst = 0, at = "";
    const Wave down = render<Dut>(Regs{ { 7, 0x3f }, { 8, 16 }, { 11, ep }, { 12, 0 }, { 13, 0 } }, int(len * 33));
    for (int i = 0; i < 32; i++)
    {
        const double x = dB(std::fabs(down[size_t((i + 0.5) * len)]) / (fullSwing<Dut>() / 2));
        const double d = i < 30 ? outside(i, x) : std::max(0., x + 60);
        if (gVerbose)
            printf("     上から %2d 段目: %.2f dB、実チップの幅から %.2f\n", i, x, d);
        if (d > worst)
            worst = d, at = text("上から %.0f 段目 (%.2f dB)", i, x, 0);
    }
    judge("S7", "エンベロープの段が、実チップ 3 台の幅から外れる量", worst, 0.02, "dB", at);

    // 速さ。のこぎり波の周期
    worst = 0;
    for (int ep : { 0, 1, 2, 3, 10, 100 })
    {
        const Regs r{ { 7, 0x3f }, { 8, 16 }, { 11, ep }, { 12, 0 }, { 13, 8 } };
        const int n = int(std::max(ep, 1) * COUNT * 32 * 40);
        const double a = edges(render<Dut>(r, n)), b = edges(render<Ref>(r, n));
        const double cents = std::fabs(a - b) <= 2 ? 0 : a && b ? std::fabs(1200 * std::log2(a / b)) : 9999;
        if (gVerbose)
            printf("     EP %d: 変わり目 %.0f / %.0f\n", ep, a, b);
        if (cents > worst)
            worst = cents, at = text("EP %.0f (変わり目 %.0f / %.0f)", ep, a, b);
    }
    judge("S8", "エンベロープの速さ", worst, 10, "セント", at);
}

// 相手を使わない。1 つのチップの SSG の音量が、ほかのチップに響かないか
void volume()
{
    auto loud = [](PSG& p, int shape) {
        p.SetReg(0, 100); p.SetReg(7, 0x3e); p.SetReg(8, shape < 0 ? 15 : 16); p.SetReg(11, 1); p.SetReg(13, uint8(std::max(shape, 0)));
        Wave w(40000);
        for (auto& x : w)
        {
            PSG::Sample b[2] = { 0, 0 };
            p.Mix(b, 1);
            x = b[0];
        }
        return swing(w);
    };
    double worst = 0;
    std::string at;
    for (int shape : { -1, 13 })
    {
        PSG a;
        a.SetClock(CLOCK / 8, RATE);
        a.SetVolume(0);
        const double before = loud(a, shape);
        PSG b;
        b.SetClock(CLOCK / 8, RATE);
        b.SetVolume(-40);
        const double after = loud(a, shape);
        const double d = std::fabs(dB(after / before));
        if (d > worst)
            worst = d, at = shape < 0 ? "固定音量" : "エンベロープ";
    }
    judge("-", "別のチップの SSG の音量を -20 dB にしたときの変化", worst, 0, "dB", at);
}

// YMF288 に内蔵の SSG。実チップの録音と比べる
void ymf288()
{
    auto make = [] {
        auto c = std::make_unique<FM::OPN3L>();
        c->Init(8000000, 8000000 / 144, false, "?/");
        c->SetSSGRate(1000000);
        return c;
    };
    auto swingOf = [&](const Regs& r, int n) {
        auto c = make();
        for (const auto& x : r) c->SetReg(x.first, x.second);
        Wave w(static_cast<size_t>(n));
        for (auto& x : w)
        {
            FM::Sample b[2] = {};
            c->MixSplit(nullptr, b, 1);
            x = b[0];
        }
        return swing(w);
    };
    // 固定音量 15〜1 の大きさ (dB)。3 本の録音の中央値
    const double level[15] = { 0, -3.03, -5.98, -9.04, -11.97, -14.94, -17.90, -20.77, -23.94, -27.17, -29.94, -32.43, -35.99, -42.03, -48.31 };
    const double top = swingOf({ { 0, 125 }, { 7, 0x3e }, { 8, 15 } }, 20000);
    double worst = 0;
    std::string at;
    for (int v = 15; v > 0; v--)
    {
        const double a = dB(swingOf({ { 0, 125 }, { 7, 0x3e }, { 8, v } }, 20000) / top), d = std::fabs(a - level[15 - v]);
        if (gVerbose)
            printf("     YMF288 音量 %2d: %.2f / %.2f dB\n", v, a, level[15 - v]);
        if (d > worst)
            worst = d, at = text("音量 %.0f (%.2f / %.2f dB)", v, a, level[15 - v]);
    }
    judge("S4", "YMF288 の固定音量の段", worst, 0.35, "dB", at);

    worst = 0, at = "";
    for (int tp : { 0, 1, 7, 8, 12 })
    {
        const double a = swingOf({ { 0, tp }, { 7, 0x3e }, { 8, 15 } }, 20000) > 0, d = std::fabs(a - (tp >= 8));
        if (d > worst)
            worst = d, at = text("TP %.0f", tp, 0, 0);
    }
    judge("S9", "YMF288 は TP 0〜7 で鳴らない", worst, 0, "", at);

    // トーンを止めたときの直流。音量 15 のトーンの振れ幅の半分を 1 とした高さ。録音では、鳴っている間が -1 と 1、
    // TP 0〜7 が 1、トーンとノイズを両方切ると 2、音量 0 が 0
    auto range = [&](const Regs& r) {
        auto c = make();
        for (const auto& x : r) c->SetReg(x.first, x.second);
        double lo = 1e9, hi = -1e9;
        for (int i = 0; i < 40000; i++)
        {
            FM::Sample b[2] = {};
            c->MixSplit(nullptr, b, 1);
            lo = std::min(lo, double(b[0])), hi = std::max(hi, double(b[0]));
        }
        return std::make_pair(lo / (top / 2), hi / (top / 2));
    };
    const struct { const char* what; Regs r; double lo, hi; } stops[] = {
        { "トーン", { { 0, 125 }, { 7, 0x3e }, { 8, 15 } }, -1, 1 },
        { "TP 0", { { 0, 0 }, { 7, 0x3e }, { 8, 15 } }, 1, 1 },
        { "TP 7", { { 0, 7 }, { 7, 0x3e }, { 8, 15 } }, 1, 1 },
        { "両方切る", { { 0, 125 }, { 7, 0x3f }, { 8, 15 } }, 2, 2 },
        { "両方切って、別のチャンネルでノイズ", { { 6, 1 }, { 7, 0x2f }, { 8, 15 } }, 2, 2 },
        { "両方切って、エンベロープ", { { 7, 0x3f }, { 11, 4 }, { 13, 14 }, { 8, 16 } }, 0, 2 },
        { "TP 0 でノイズも入れる", { { 0, 0 }, { 6, 1 }, { 7, 0x36 }, { 8, 15 } }, -1, 1 },
        { "音量 0", { { 0, 125 }, { 7, 0x3e }, { 8, 0 } }, 0, 0 },
    };
    worst = 0, at = "";
    for (const auto& x : stops)
    {
        const auto v = range(x.r);
        const double d = std::max(std::fabs(v.first - x.lo), std::fabs(v.second - x.hi));
        if (gVerbose)
            printf("     YMF288 %s: %.2f〜%.2f / %.0f〜%.0f\n", x.what, v.first, v.second, x.lo, x.hi);
        if (d > worst)
            worst = d, at = x.what + text(" (%.2f〜%.2f)", v.first, v.second, 0);
    }
    judge("S11", "YMF288 の、トーンを止めたときの直流", worst, 0.01, "", at);

    // FM の TL 10h の正弦波と、SSG の音量 15 の矩形波の基音の比。録音 4 本とも 2.08 dB
    auto c = make();
    c->SetReg(0xb0, 7); c->SetReg(0xb4, 0xc0); c->SetReg(0xa4, 0x24); c->SetReg(0xa0, 0);
    for (int s = 0; s < 4; s++) c->SetReg(0x40 + s * 4, s == 3 ? 0x10 : 0x7f);
    c->SetReg(0x3c, 2); c->SetReg(0x5c, 31); c->SetReg(0x8c, 15); c->SetReg(0x28, 0xf0);
    Wave w(4000);
    for (auto& x : w)
    {
        FM::Sample b[2] = {};
        c->MixSplit(b, nullptr, 1);
        x = b[0];
    }
    const double ratio = dB(top / 2 * 4 / 3.14159265 / (swing(w) / 2));
    judge("S10", "YMF288 の FM と SSG の比 (2.08 dB から)", std::fabs(ratio - 2.08), 0.15, "dB", text("%.2f dB", ratio, 0, 0));
}

} // namespace

int main(int argc, char** argv)
{
    Console console;
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "-v"))
            gVerbose = true;
    tone();
    noise();
    level();
    dac();
    envelope();
    volume();
    ymf288();
    printf("%d 項目のうち、違い %d\n", gItems, gNg);
    return gNg ? 1 : 0;
}
