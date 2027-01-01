# AGENTS.md

## プロジェクト

thee-lang（Programming Language THEE; Thee Helps Extend Everything）は開発初期のプログラミング言語です。C++17 で実装しています。`src/main.cpp` は通常時にソースファイルを実行し、`--test` 指定時に GoogleTest を起動します。

- 型と実行コンテキストは `src/theelang.h`、解析・評価処理は `src/theelang.cpp`、組み込み関数は `src/theefunc.cpp` にあります。
- `TEST(Calc, ...)` は `src/tests.cpp` にあります。
- 整数の桁あふれ判定は `src/checked_operator.h`、文字列の書式化は `src/strformat.h`（`fmt` の別名定義は `src/fmt.h`）、ビルド設定は `qmake/thee-lang.pro` を参照してください。

## 変更時の確認

- 既存の式の優先順位、整数と浮動小数点数の区別、エラー報告を変更する場合は、対応する `TEST(Calc, ...)` を確認・追加してください。
- 代入、比較、条件分岐、ループを変更する場合は、ブロックの終端、ループ内外の `break`、ループ終了後の状態を確認してください。
- 整数の `+`、`-`、`*` は桁あふれをエラーにします。整数の `/` はゼロ除算と最小値を `-1` で割る場合をエラーにします。この挙動を保ってください。
- `calc_i64` の失敗は `std::nullopt`、`calc` の失敗は `Context` のエラーで判定します。テストでは有効な値の `0` と失敗を混同しないでください。
- 変更を確認する際は、リポジトリのルートから以下を実行してください。エラー入力のテストが `error:` を表示しても、テスト結果で成否を判断してください。

```sh
mkdir -p build
g++ -std=c++17 -Isrc src/*.cpp -lgtest -pthread -o build/thee
./build/thee --test
```

## コンパイラ互換性

`src/checked_operator.h` の `checked_add`、`checked_sub`、`checked_mul` が桁あふれを判定します。各関数内で `_MSC_VER` によって条件分岐し、MSVC では C++17 の整数範囲判定を演算前に行い、それ以外の GCC・Clang では `__builtin_add_overflow`、`__builtin_sub_overflow`、`__builtin_mul_overflow` を使用します。これらの組み込み関数は C++17 標準ではありません。両経路の挙動を変更する場合は、境界値と桁あふれの `TEST(Calc, ...)` を確認し、MSVC と GCC・Clang の両方でテストしてください。
