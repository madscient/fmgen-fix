# fmgen 0.08 からの変更点

ファイル名は `src/` の下のもの。既存のファイルの変更箇所には、`[FmGenEngine]` の
印を付けたコメントがある。

**1. 文字コードの変換 (`*.cpp` / `*.h`)**
Shift_JIS から UTF-8 に変換した。字句は変えていない。`readme.txt` は変換して
いない。詳細は [`ENCODING_NOTE.md`](./ENCODING_NOTE.md)。

**2. `file.cpp` — include のファイル名の表記**
`"File.h"` を、実際のファイル名の `"file.h"` に直した。

**3. `opna.h` — `OPNB` の重複したメンバの削除**
`OPNB` が基底クラス `OPNABase` と同名の `Channel4 ch[6]` を宣言しており、
使用時にクラッシュしていた。`OPNB` 側の宣言を削除した。

**4. `opna.h` — `OPN2` の宣言の変更**
fmgen 0.08 の `OPN2` は宣言だけで、実装が無い。6ch + DAC を実装するために
メンバを変えた。

**5. `opna_ext.h` / `opna_ext.cpp` — `OPN2` / `OPNBB` の追加 (新規)**

- **`FM::OPNBB` (YM2610B)**: `OPNB` の派生クラス。レジスタ `0x29` の書き込みを
  反映し、CH3〜5 の有効/無効を切り替えられるようにする。
- **`FM::OPN2` (YM2612)**: FM 6ch + DAC。ポート 0/1 で CH1〜3 / CH4〜6 を分ける。
  DAC は `0x2B` の bit7=1 で有効になる。YM2612 の FM クロックは
  `masterClock/144` なので、`SetRate` の中で `clock/2` を渡して `SetPrescaler` の
  計算に合わせている。プリスケーラは 1/6 固定で、`0x2D`〜`0x2F` の書き込みは
  無視する。

**6. `opna.h` / `opna.cpp` — `MixSplit` の追加**
`OPN` / `OPNA` / `OPNB` に、FM 側 (ADPCM・リズムを含む) と SSG を別々の
バッファに加算する `MixSplit(fm, ssg, nsamples)` を追加した。`Mix` は同じ
バッファを 2 つ渡して `MixSplit` を呼ぶ形にした。`Mix` の出力は変わらない。

**7. `opna.h` / `opna.cpp` — ADPCM のメモリアクセスの差し替え口**
`OPNABase` に `ADPCMMemory` と `SetADPCMMemory` を追加し、ADPCM-A/B のメモリの
読み書きをすべてここに通すようにした。設定しなければ、内部のバッファを読み書き
する。ADPCM-B は ROM/RAM 選択ビットに応じて、ROM モードと RAM モードの別々の
空間として呼ぶ。

**8. `opna.cpp` — ADPCM-B のメモリの読み方**

- x8 (control2 の bit1) は、x1 と同じく番地順に読み書きする。元の fmgen は x8 を
  8 個の 1 ビット幅の D-RAM へのビットの振り分けとして読み書きしていた
  (`NO_BITTYPE_EMULATION` を定義しないとき)。この切り替えを削除し、定義したときの
  読み方だけを残した
- ROM モード (control2 の bit0) は、x1/x8 の選択によらず、x8 と同じく 32 バイト
  単位で番地順に読み書きする。元の fmgen は ROM モードでも bit1 に従っていた
- control2 を書く前の x1/x8 の刻みを、リセット状態 (x1) に合わせて初期化する

**9. `fmgen.h` / `fmtimer.h` / `opm.h` / `opna.h` / `psg.h` — メンバの初期化**
値が入らないまま使われるメンバがあり、確保したメモリの中身で出力が変わっていた (SSG の位相、OPM の
LFO、ADPCM-B、OPN の CSM、6 音のチップの SSG-EG)。すべてのデータメンバに初期値を付けた。クラスごとに
`[FmGenEngine]` の印がある。`OPNA` が確保する ADPCM の RAM (`opna.cpp`) も 0 で埋める。
メンバの初期化子を使うので、C++11 以降が要る。

**10. `opna.h` / `opna.cpp` — SSG を FM とは別のレートで合成する口**
`OPN` / `OPNA` / `OPNB` に `SetSSGRate(rate)` を追加した。設定すると、SSG だけをそのレートで合成する。
`MixSplit` は、`fm` か `ssg` に 0 を渡すと、その側を進めない。FM をチップ本来のレートで合成して
呼ぶ側で変換し、SSG は出力のレートで合成する、という使い方のためのもの。設定せず、0 も渡さなければ、
今までと同じに動く。

**11. `opmpitch.h` (新規)、`fmgen.h` / `fmgen.cpp` / `opm.h` / `opm.cpp` — OPM の音程と LFO**
OPM の音程の計算を、実チップと同じ手順に変えた。

- KC・KF に DT2 と LFO の揺れを足してから、音程に変える。元の fmgen は、音程に DT2 の倍率と揺れの倍率を
  掛けていた。DT2 の音程が最大 13.6 セント変わり、LFO の揺れ (PMD / PMS) は 2 倍以上に深くなって、形も
  LFO の波形どおりになる
- KSR と DT1 を決めるキーコードを、DT2 を足した後の値から取る。DT2 を使う音は、エンベロープが速くなる
- KC と KF から音程への丸めを、実チップの段に合わせた (最大 2.7 セント)
- LFO を 1 サンプルごとに進める。元は 8 サンプルごと。三角波の端の値も合わせた
