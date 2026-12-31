# fmgen-fix

cisc 氏の FM 音源エミュレータライブラリ **fmgen 0.08** に、修正と追加実装を
加えたもの。[FmGenEngine](https://github.com/madscient/FMgenEngine) が
サブモジュールとして使う。

- 原作者・著作権: Copyright (C) cisc 1998, 2003
- 配布元: http://retropc.net/cisc/m88/ (`fmgen008.lzh`)
- 利用条件: [`readme.txt`](./readme.txt) (Shift_JIS)。下の「ライセンス」を参照

原作者の配布物ではない。このリポジトリの変更に関する問い合わせは、
原作者ではなくこのリポジトリへ。

## 使い方

ビルド設定は含まない。次のファイルを利用側のプロジェクトに加える。

- `fmgen.cpp` `opna.cpp` `opm.cpp` `psg.cpp` `fmtimer.cpp` `file.cpp`
- `opna_ext.cpp` (`FM::OPN2` / `FM::OPNBB` を使う場合)

`fmgen.h` は `types.h` を include しないので、すべての翻訳単位に `types.h` を
強制インクルードする (MSVC は `/FI types.h`、GCC / Clang は `-include types.h`)。
ソースは UTF-8 なので、MSVC では `/utf-8` を付ける。

## 変更点

fmgen 0.08 からの変更の一覧。既存のファイルの変更箇所には、`[FmGenEngine]` の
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

## ライセンス

追加実装を含め、このリポジトリの全体が fmgen の利用条件に従う。条件の原文は
[`readme.txt`](./readme.txt) の【著作権、免責規定】にある。要点:

- 由来 (作者、著作権) を明記すること
- 配布する際にはフリーソフトとすること
- 改変したソースコードを配布する際は、改変内容を明示すること
- ソースコードを配布する際には、`readme.txt` を一切改変せずに添付すること
- 商用ソフト (シェアウェアを含む) に一部または全部を組み込む際には、事前に
  作者の合意を得ること

由来の明記、フリーソフトであること、商用ソフトの事前合意は、ビルドした DLL や
実行ファイルだけを配布するときにも掛かる。
