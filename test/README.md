# 試験の道具

fmgen を直すときに使う、開発者向けの道具。音は出さない。

| 道具 | 見ること |
|---|---|
| `opm_cmp` | OPM・OPP・OPZ を ymfm と Nuked-OPM に標本ごとに比べ、違う項目を挙げる |
| `opz_cmp` | OPZ を YM2414-LLE と 1 サンプルずつ比べる |
| `opn_cmp` | OPN 系の FM を Nuked-OPN2・Nuked-OPNB と 1 サンプルずつ比べる |
| `ssg_cmp` | SSG を Nuked-OPNB と、音量の段は実チップの録音と比べる |
| `out_hash` | 全チップの出力をハッシュにし、変えたつもりのない所が変わっていないかを見る |

## ビルド

Windows だけ (fmgen の `headers.h` が `windows.h` を include するため)。`opm_cmp` は、
比べる相手の [ymfm-fix](https://github.com/madscient/ymfm-fix) をこのリポジトリの隣に clone してあるときに作る。
[NukedEngine](https://github.com/madscient/NukedEngine) も隣にあれば、その中の Nuked-OPM とも比べる。
`opz_cmp` は、[YM2414-LLE](https://github.com/nukeykt/YM2414-LLE) が隣にあるときに作る。
`opn_cmp` と `ssg_cmp` は、NukedEngine と [Nuked-OPNB](https://github.com/madscient/Nuked-OPNB) が両方とも隣にあるときに作る。

```sh
cmake -S test -B test/build -A x64
cmake --build test/build --config Release
```

Release でビルドする。Debug では、fmgen と ymfm の `assert` がダイアログを出して止まる。

| 変数 | 既定 | |
|---|---|---|
| `FMGEN_SRC_DIR` | このリポジトリの `src/` | 試験する fmgen。別の版の `src/` を渡すと、版どうしを比べられる |
| `YMFM_SRC_DIR` | `../ymfm-fix/src` | 比べる相手の ymfm |
| `NUKED_OPM_DIR` | `../NukedEngine/cores/opm` | 比べる相手の Nuked-OPM (`opm.c` と `opm.h`) |
| `NUKED_OPN2_DIR` | `../NukedEngine/cores/opn2` | 比べる相手の Nuked-OPN2 (`ym3438.c` と `ym3438.h`) |
| `NUKED_OPNB_DIR` | `../Nuked-OPNB` | 比べる相手の Nuked-OPNB (`opnb.c` と `opnb.h`) |
| `OPZ_LLE_DIR` | `../YM2414-LLE` | 比べる相手の YM2414-LLE (`opz_lle.c` と `opz_lle.h`) |

比べる相手のコードは、どれもこのリポジトリに入れない。

## opm_cmp

```sh
test/build/Release/opm_cmp OPM          # 項目ごとに ok か NG。約 25 秒
test/build/Release/opm_cmp OPM -v       # 値も全部出す
test/build/Release/opm_cmp OPM --only csm   # 組を選ぶ：pitch eg lfo noise level csm test timer ramp nuked trace song
```

- チップ本来のレート (1 標本 = 64 クロック) で動かし、レート変換の影響を外して比べる
- `M1` などの番号は `doc/plan.md` の項目
- 正解は ymfm で、実チップではない。ymfm-fix は実チップの測定で直してあるが、測っていない項目もある
- `nuked`・`trace`・`song` の組は、Nuked-OPM が正解。`trace` はエンベロープの動き、`song` は全部の機能を混ぜた乱数の曲で、左右とも
  1 サンプルずつ比べる。ymfm はオペレータの間の遅れと左右の区切りを持たず、LFO とエンベロープの細かい動きも実チップと違うので、
  ymfm との比べでは、その分を許している
- Nuked-OPM も、M1 の鍵が 1 サンプル遅れることだけは実チップと違う。試験の中で遅らせて使う
- 終了コードは、違いが無ければ 0、あれば 1、使い方の誤りと、fmgen にまだ無いチップは 2

道具そのものを変えたら、ymfm 自身を入れて違いが 0 になることを確かめる (Nuked-OPM と比べる組は走らない)：

```sh
test/build/Release/opm_cmp OPM --dut ymfm:OPM
test/build/Release/opm_cmp OPP --dut ymfm:OPP
test/build/Release/opm_cmp OPZ --dut ymfm:OPZ
```

項目を足したら、違うチップを入れて NG になることも見る。違いが 0 のままなら、その項目は何も見ていない：

```sh
test/build/Release/opm_cmp OPP --dut ymfm:OPM
```

fmgen にチップを足したら、`makeFmgen` に載せる口を足す。

OPZ では、`pitch`・`timer`・`ramp`・`test` の組だけが走る。エンベロープと LFO は、ymfm の OPZ が実チップと違う。

## opz_cmp

```sh
test/build/Release/opz_cmp              # 約 80 秒
test/build/Release/opz_cmp --only song  # 組を選ぶ：wave alg pitch env slow song lfo rate key。組ごとに並べて走らせると約 30 秒
```

- YM2414-LLE は、ダイショットから起こした模型。32 個のオペレータの 16 ビットの出力と、左右の DAC の出力を、1 サンプルずつ
  全部比べる
- 模型への書き込みは 1 件に 4 サンプルかかり、効く時刻がレジスタによって違う。鳴っている間に鍵のほかを書き換えると、その差が
  位相と減衰に残って、違いに見える
- 模型が実チップと違うと分かっている所 (`08h` の bit4・bit5、TL の動きの止まり方、`38h` の bit2、左右の和の頭打ち) は、試験の中で
  実チップに合わせている。根拠は `doc/plan.md` の「実チップで測ったこと」
- `rate` と `key` は模型を使わない。合成のレートの端数の扱いと、同じ時刻に離して鳴らしたときの動きを見る

## opn_cmp

```sh
test/build/Release/opn_cmp OPN2             # OPN・OPNA・OPNB (YM2610)・OPNBB (YM2610B)・OPN3L (YMF288)・
                                            # OPN2 (YM2612)・OPN2C (YM3438)・OPN2L (YMF276)
test/build/Release/opn_cmp OPN2 --only song # 組を選ぶ：pitch alg eg ssgeg lfo ch3 csm out dac song block key prescale
test/build/Release/opn_cmp OPN2 --only eg -v  # 最初に食い違った所も出す
```

- オペレータ 24 個の 14 ビットの出力と、左右の出力を、1 サンプルずつ全部比べる。正解は、OPN2・OPN2C・OPN2L が Nuked-OPN2、ほかが Nuked-OPNB
- Nuked-OPNB は YM2610 のもの。OPNA と OPN の FM が同じ計算をすることは、実チップの録音で確かめた。OPN の DAC の形は、
  ymfm を読んだだけ。OPN の和の区切りは、実チップで測った位置を試験の中に持つ
- OPN2 の DAC の段差は、Nuked-OPN2 の YM2612 のものを使わず、YM3438 の出力に、実チップで測った大きさを足して正解にする
- OPN2L の左右の出力は、Nuked-OPN2 の 24 個のオペレータの出力から、チャンネルごとに 14 ビットで頭打ちにして作る。アルゴリズムが途中で変わる曲では、
  左右の出力は見ない
- OPN2・OPN2C・OPN2L の SSG-EG だけは、Nuked-OPNB を正解にする。Nuked-OPN2 1.0.12 は、モード A・B・E・F で、ダイショットから起こした模型と外れる
- 書いた値が効き始めるサンプルは、チップではレジスタごとに違い、fmgen はどれも次の出力から効く。その差は試験の中で書く時刻を
  ずらして消している。表は `timing()` にある
- `block`・`key`・`prescale` は相手を使わない。まとめて合成した結果が 1 サンプルずつ合成した結果と同じか、サンプルを進めずに続けて書いた
  鍵が効くかを見る
- SSG・ADPCM・リズムは見ない

## ssg_cmp

```sh
test/build/Release/ssg_cmp              # 約 7 秒。-v で値も全部出す
```

- 音程、ノイズの高さと並び、音量の段、エンベロープの形と速さを比べる。サンプルの単位の一致は見ない (fmgen の SSG は出力の
  レートで刻む)
- FM とのつり合いを含めて、全体の音量は比べない。使う側が決めるもので、違いとして数えない
- `S4`・`S7` の音量の段だけは、Nuked-OPNB ではなく実チップの録音と比べる。録音の値は 3 台ぶんを試験の中に持ち、その幅から外れたら NG
- `OPN3L` (YMF288) の SSG は、録音の段、TP 0〜7 で鳴らないこと、止めたときの直流、FM との比を見る
- `S5` は、直さないと決めた違い。今の形のまま動いていないかだけを見る

## out_hash

```sh
test/build/Release/out_hash --check test/out_hash.txt   # 基準と比べる。約 16 秒
test/build/Release/out_hash --write test/out_hash.txt   # 基準を書き直す
```

`<チップ>/<区画>/<レート>` ごとに、決まった乱数の書き込みをしてハッシュを取る。区画は機能ごとに分けて
あり (`OPM/lfo`、`OPNA/ssg-eg` など)、どの機能の音が変わったかが分かる。

使い方：

1. 直す前に `--check` が 0 であることを見る
2. 直した後に `--check` を走らせ、変わった区画が、変えるつもりだった所だけかを見る
3. 直しと同じコミットで基準を書き直す

- 表の作り方に浮動小数点の計算が入るので、コンパイラが違うと値が変わりうる (**未確認**)。基準は
  MSVC 19.51 (x64、Release) のもの
- `new` で確保したメモリを、決まった値 (既定は 0) で埋めてから使う。`--fill 204` のように値を変えて `--check` し、
  変わる区画があれば、初期化されないまま使われるメンバがある。メンバを足したときに見る
- リズムの WAV は読まないので、OPNA のリズムは対象外
- 無音の区画があれば、標準エラーに出して終了コード 2 で終わる
