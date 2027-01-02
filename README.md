# fmgen-fix

cisc 氏の FM 音源エミュレータライブラリ **fmgen 0.08** に、修正と追加実装を
加えたもの。[FmGenEngine](https://github.com/madscient/FMgenEngine) が
サブモジュールとして使う。

- 原作者・著作権: Copyright (C) cisc 1998, 2003
- 配布元: http://retropc.net/cisc/m88/ (`fmgen008.lzh`)
- 利用条件: [`readme.txt`](./readme.txt) (Shift_JIS)。下の「ライセンス」を参照

原作者の配布物ではない。このリポジトリの変更に関する問い合わせは、
原作者ではなくこのリポジトリへ。

## フォルダ構成

```
fmgen-fix/
├── readme.txt      fmgen の配布物に付属の文書 (利用条件の原文)
├── src/            ソースコード
├── doc/
│   ├── CHANGES.md        fmgen 0.08 からの変更の一覧
│   └── ENCODING_NOTE.md  文字コードについて
└── test/           開発用の試験の道具
```

## 使い方

ライブラリとしてのビルド設定は含まない。`src/` をインクルードパスに加え、`src/` の次のファイルを
利用側のプロジェクトに加える。

- `fmgen.cpp` `opna.cpp` `opm.cpp` `psg.cpp` `fmtimer.cpp` `file.cpp`
- `opp.cpp` (`FM::OPP` を使う場合)
- `opz.cpp` (`FM::OPZ` を使う場合)
- `opna_ext.cpp` (`FM::OPN2` (YM2612) / `FM::OPN2C` (YM3438) / `FM::OPN2L` (YMF276) / `FM::OPN3L` (YMF288) /
  `FM::OPNBB` を使う場合)

`fmgen.h` は `types.h` を include しないので、すべての翻訳単位に `types.h` を
強制インクルードする (MSVC は `/FI types.h`、GCC / Clang は `-include types.h`)。
ソースは UTF-8 なので、MSVC では `/utf-8` を付ける。C++11 以降でビルドする。

実チップに近づけるには、次のように使う。

- `Init` / `SetRate` に、チップ本来のサンプリングレート (OPM・OPP・OPZ は clock / 64、OPN は clock / 72、OPNA・OPNB・OPN2・OPN3L と
  その派生は clock / 144) を渡し、出力のレートには呼ぶ側で変換する。出力のレートを渡しても動くが、音程が少しずれる。
  SSG だけは `SetSSGRate` で出力のレートにできる
- `Mix` が足す値は、OPNA・OPNB・OPN2・OPN3L とその派生では 16 ビットを越えることがある。16 ビットにするときは、呼ぶ側で頭打ちにする
- `Init` の後に `SetTimerInMix(true)` を呼ぶ。CSM のキーオンがサンプルの単位で合う
- FM と SSG の音量のつり合いは、使う側で決める。チップでは別の端子から出て、つり合いは基板によって違う
  (OPN3L だけはチップの中で混ざるので、`SetVolume` でまとめて変える)。`SetVolumeFM` と
  `SetVolumePSG` で別々に変えるか、`MixSplit` で別のバッファに受けて混ぜる

## 変更点

fmgen 0.08 からの変更の一覧は [`doc/CHANGES.md`](./doc/CHANGES.md) にある。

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
