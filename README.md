# thee-lang

thee-lang は自作プログラミング言語の開発プロジェクトです。正式名称は Programming Language THEE、THEE は「Thee Helps Extend Everything」を表します。現在は式評価器を中心に開発中です。現時点の実行ファイルは GoogleTest を起動するもので、言語の対話環境やソースファイル実行機能はまだありません。

## 現在の機能

- 64 ビット符号付き整数、浮動小数点数、文字列の式を評価します。整数には十進表記と `0x` で始まる十六進表記を使えます。
- `+`、`-`、`*`、`/`、比較演算子 `==`、`!=`、`<`、`>`、`<=`、`>=`、括弧、単項の負号を扱います。空白と `//`・`/* ... */` コメントも使えます。
- 変数への代入、複数の文、`if`・`else`、`for`・`while`・`do ... while`、ループ内の `break` を扱います。文を `{ ... }` でまとめられます。
- `sqrt`、`hypot`、`print`、`println`、`eprint`、`eprintln`、`printf`、`eprintf`、`sprintf` を呼び出せます。
- 文字列同士の `+` は連結、`/` はパス結合です。
- 整数同士の除算はゼロ方向に切り捨てます。整数演算の桁あふれやゼロ除算はエラーとして扱います。

例: `2 + 3 * (4 + 5)`、`-(42)`、`sqrt(2 + 7)`、`"etc" / "config"`

```text
i = 0;
sum = 0;
while (i < 3) {
    sum = sum + i;
    i = i + 1;
}
```

解析と評価は [src/main.cpp](src/main.cpp) にあり、`calc(Context *, std::string_view)` でエラーを `Context` に記録します。テストも同じファイルの `TEST(Calc, ...)` にあります。補助コードは [src/checked_operator.h](src/checked_operator.h)、[src/fmt.h](src/fmt.h)、[src/toi.h](src/toi.h)、[src/joinpath.h](src/joinpath.h) などです。

## 変数宣言

`i64`、`f64`、`string` は初期化と代入のたびに宣言型へ変換します。変換に失敗すると評価を中断し、宣言中の変数は登録せず、代入先の値は維持します。`auto` は代入ごとに値の型を引き継ぎます。`auto x; x = 42; x = "abc";` のように後から初期化したり型を変更したりできます。

代入式は変換後に格納された値を返します。例えば `i64 x; x = 1.9;` の結果は整数の 1 です。

同一スコープでは同名の変数を再宣言できません。分岐とループの本体は実行のたびに新しいスコープを作ります。内側で同名の変数を宣言すると、外側の変数は本体を抜けたときに再び見えるようになります。

制御文のキーワード、型名、`auto`、`NaN`、`Infinity` は変数名に使えません。

## ビルドとテスト

以下は C++17 対応の GCC と GoogleTest のヘッダー・ライブラリを使うビルド手順です。リポジトリのルートから実行します。

```sh
mkdir -p build
g++ -std=c++17 -Isrc src/main.cpp -lgtest -pthread -o build/thee-lang-tests
./build/thee-lang-tests
```

Clang を使う場合は `g++` を `clang++` に置き換えます。[qmake/somelang.pro](qmake/somelang.pro) からもビルドできます。Qt 本体は使用しません。エラー入力を確かめるテストでは、正常にテストが通っても `error:` が標準エラー出力に表示されます。

整数の加算・減算・乗算の桁あふれ検出は `checked_add`・`checked_sub`・`checked_mul` にまとめています。GCC・Clang では `__builtin_*_overflow` を使用します。これは C++17 標準ではなくコンパイラ拡張です。MSVC では演算前の範囲判定を使用します。コンパイラごとの経路を変更する場合は、それぞれの環境で境界値のテストを実行してください。

