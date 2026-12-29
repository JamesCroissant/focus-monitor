# focus-monitor

C++ / OpenCV を用いて、カメラ映像から人の顔を検出し、パソコンにきちんとフォーカスしているかをチェックするアプリ。

## 現状

- カメラ映像を取得し、Haar Cascade (`haarcascade_frontalface_default.xml`) で顔を検出して
  枠を表示する。
- 顔の検出有無をもとに「Focused / Not focused」を判定し、現在の状態が続いている秒数と
  セッション全体の集中率（Focus rate）を画面に表示する（`src/focus_tracker.h`）。
  検出のチラつきを吸収するため、顔が見えなくなってから既定のグレースピリオド（既定2秒）
  経過するまでは Focused のまま扱う。
- 現時点ではあくまで「カメラに顔が写っているか」ベースの判定であり、顔の向き・視線方向の
  推定は行っていない（今後の拡張候補）。
- 非集中（Not focused）状態が既定10秒続くとアラートを1回発火し、その後も状態が続く限り
  既定30秒おきに繰り返す（`src/alert_scheduler.h`）。フォーカスが戻るとリセットされる。
  アラートは端末ベル音＋ログ出力に加え、`notify-send` が利用可能な環境（Linuxデスクトップ、
  `libnotify-bin` など）ではデスクトップ通知も送る（`src/notifier.h`）。`notify-send` が
  無い環境（macOS、Windows、ヘッドレス環境など）ではログ＋ベル音のみに自動的にフォール
  バックする。`notify-send` の呼び出しはバックグラウンドで実行され、呼び出し元
  (カメラ撮影ループと同じスレッド)をブロックしない -- D-Bus や通知デーモンが
  一時的に応答しなくなった場合でも、フレーム取得やプレビューウィンドウの描画、
  `q`/ESC/Ctrl-C への応答がそれに引きずられて止まることはない。
- `FocusTracker`/`AlertScheduler` はカメラ・OpenCV に依存しないロジックのみなので、
  単体テストを用意している(`tests/`、詳細は下記「テスト」節)。
- push / pull request のたびに GitHub Actions でビルド＋テストを自動実行する
  (`.github/workflows/build-and-test.yml`)。カメラが無い CI 環境でも `focus_monitor`
  本体のビルド確認と、カメラに依存しない単体テストの実行はできる。`ctest` は
  main.cpp 自体の制御フロー(`--help`/`--version`/`--stats`/カスケード読み込み/
  ディスプレイチェック(`--dry-run` 時は丸ごとスキップ)/カメラオープンの順序)を
  一切検証しないため、実際にビルドした
  バイナリで `--help`(終了コード `0`)、`--version`(終了コード `0`、
  `focus-monitor <コミットハッシュ>` という形式の出力。CI 環境の実際の
  コミットハッシュは毎回変わるため、形式のみを確認する)、
  ディスプレイ無し実行(終了コード `1`、
  "no display available" というエラー文言)、`--stats`(ログが無い場合の終了コード
  `1`、実際のログファイルを読んだ場合に出力される3行の集計結果がちょうど
  `ReadSessionLogStats` の長さ重み付け平均と一致すること)、不正な引数
  (終了コード `1`、`Error: ` で始まるエラー文言と使用方法の両方が出力される
  こと)、存在しないカスケードパス(終了コード `1`、"Failed to load face cascade"
  というエラー文言。ディスプレイが無い CI 環境でもこれを独立に確認できるのは、
  カスケード読み込みがディスプレイチェックより先に行われるようになったため)、
  `--dry-run`(終了コード `1`、"Failed to open camera" というエラー文言。
  この CI 環境自体にカメラが存在しないため、通常実行では到達できない
  カメラオープン失敗のエラー文言をここで初めて直接確認できる -- `--dry-run` は
  ディスプレイチェックそのものを行わないため、このカメラレスな CI 環境でも
  「ディスプレイが無いから失敗した」のではなく「カメラが開けなかったから
  失敗した」ことを区別して確認できる)、`--headless`(`--dry-run` と同じく
  ディスプレイチェックをスキップするが、理由も効果も別物であることを
  同じ手法で直接確認する -- main.cpp 側では `config.dry_run` ではなく
  `config.headless` を見て判定しているため、`--dry-run` 側のテストが
  通っていても `--headless` 側の配線が別途正しいことの証明にはならない)を
  直接確認するスモークテストも追加で実行する。
- カメラ番号・グレースピリオド・アラートの delay / repeat interval をはじめ、
  以下に挙げるセッションログ・顔検出の最小サイズ・カメラ解像度・`--stats` も
  含めて、カスケードパス以外の設定はすべてコマンドラインオプションで変更できる
  (`src/config.h`、完全な一覧は下記「実行方法」節を参照)。パース処理は
  OpenCV に依存しないので、こちらも単体テスト済み。これらのオプションは
  `--config PATH` で指定したテキストファイルからまとめて読み込むこともでき、
  同じフラグが実際のコマンドライン側にも書かれていればそちらが優先される。
  `--config` を一度も指定しなかった場合は `$HOME/.focus_monitor.conf` が
  存在すれば自動的に読み込まれる(下記「実行方法」節の `--config` 自体の
  説明を参照)。
- セッション終了時（`q`/ESC での終了、カメラ切断による終了のいずれでも）、セッションの
  長さと集中率を CSV 形式で `focus_sessions.csv`（既定）に1行追記する
  (`src/session_logger.h`)。ログ出力先は `--session-log` で変更、`--no-session-log`
  で無効化できる。ファイルが書き込めない場合も警告を出すだけでセッション自体は正常に
  終了する。
- `Ctrl-C`（`SIGINT`）や `kill`（`SIGTERM`）で終了した場合も、デフォルトハンドラに
  よる即時終了ではなく `q`/ESC と同じ正常終了パスを通る(`src/shutdown_flag.h`)。
  これにより `camera.release()`・ウィンドウの破棄に加え、上記のセッションログも
  確実に書き込まれる。
- 顔検出の最小サイズ(`detectMultiScale` の `minSize`)もコマンドラインオプション
  `--min-face-size` で変更できる(既定 60px)。カメラの解像度やユーザーとの距離に
  よって最適な値は変わるため、固定値のままでは検出精度が環境依存になってしまう。
- カメラの解像度自体も `--width`/`--height` で指定できる(既定はカメラの
  デフォルト解像度のまま)。上記の `--min-face-size` の最適値が解像度に
  依存する以上、解像度そのものを変更する手段が無いのは片手落ちだった。
  `cv::VideoCapture::set` へのリクエストはベストエフォートであり、ドライバが
  指定した値を無視したり別の値になったりすることがあるため、起動時に実際に
  取得できた解像度を `[focus-monitor] Camera resolution: 幅x高さ` という形で
  コンソールに1行表示する(`src/display_format.h` の `FormatCameraResolutionLine`)。
  `--width`/`--height` を指定した場合も、何も指定せずカメラの既定解像度の
  ままにした場合も、プレビューウィンドウを目で見る以外に実際の解像度を
  確認する手段がこれまで無かった。
- `detectMultiScale` のもう2つのパラメータ、`scaleFactor`(`--scale-factor`、
  既定 1.1)と `minNeighbors`(`--min-neighbors`、既定 4)もコマンドラインから
  変更できる。これまで main.cpp 内に固定値として埋め込まれていたが、
  `--min-face-size` と同じ理由(カメラ・照明条件によって最適値が変わる)で
  再コンパイルなしに調整する手段が無いのは同じ片手落ちだった。
- `detectMultiScale` の `maxSize`(`--max-face-size`)もコマンドラインから
  指定できる(既定は無制限)。`minSize`(`--min-face-size`)側はずっと
  調整できたのに、上限側だけ main.cpp が一切指定しておらず常に無制限のまま
  だった -- フレームに映り込む大きな非顔オブジェクトを顔と誤検出し続ける
  ような環境でも、これまでは除外する手段が無かった。`--max-face-size` を
  `--min-face-size` より小さい値に設定すると `detectMultiScale` の検索範囲
  (`[minSize, maxSize]`)が空になり何も検出されなくなるため、その矛盾は
  起動時のエラーとして拒否する。
- カメラから一時的に空フレームを受け取っても即座には終了せず、最大30回連続
  (`src/consecutive_failure_guard.h`、既定の再試行間隔10msで約300ms相当。
  回数自体も `--max-consecutive-empty-frames` で変更できる -- USB接続や
  共有バス経由のカメラは内蔵カメラより一時的な取得失敗が起きやすい場合が
  あり、どれだけ許容すべきかは環境依存である以上、他の検出パラメータと
  同様に再コンパイルせず調整する手段が必要だった)まで
  再試行してから本当にカメラが切断されたと判断する。健全なカメラでも起こり得る
  1フレームだけの取得失敗で、セッション全体を打ち切ってしまうことを防ぐ。
  再試行中の待機は `std::this_thread::sleep_for` ではなく `cv::waitKey`
  で行う -- OpenCV の highgui ウィンドウは `cv::waitKey`/`cv::imshow` の
  呼び出しそのものを通じてイベント処理(ウィンドウの再描画、キー入力の
  読み取り)を行うため、単純な sleep では再試行が続く間ウィンドウが
  見かけ上応答しなくなり、その間に押した `q`/ESC も(次の実フレームが
  来るまで)取りこぼされてしまう。
- セッション中にカメラが切断されて終了した場合は、`q`/ESC や `Ctrl-C`/`kill` に
  よる終了とは異なる終了コード(`2`)を返す。終了コード一覧は下記「終了コード」
  節を参照。
- `--session-log` に書き続けてきた CSV は追記されるだけで、これまで
  `focus_monitor` 自身がそれを読み返すことはなかった。`--stats` でこれまでの
  セッション履歴(セッション数・合計追跡時間・長さで重み付けした平均集中率・
  合計アラート回数・セッションあたりの平均アラート回数)を集計して表示できる
  (`src/session_logger.h` の
  `ReadSessionLogStats`)。カメラは一切開かない。
- `DISPLAY`/`WAYLAND_DISPLAY` のいずれも未設定のときは、プレビューウィンドウを
  開く前にエラーを出して終了コード `1` で終了する(`src/display_availability.h`)。
  これが無いと、systemd のユニットやデスクトップセッションの無い SSH 接続から
  起動した場合、OpenCV の Qt/GTK バックエンドが `cv::namedWindow` 内で
  catch 不可能な `abort()` を呼んでクラッシュしてしまう(C++ の例外ではなく
  シグナルなので、`main` 側の try/catch では捕まえられない)。
- `--headless`: プレビューウィンドウを一切開かずに、実際の検出・集中トラッキング・
  アラート・セッションログ記録ループをそのまま実行する。顔検出・集中判定・
  アラート発火・セッションログ記録はどれも GUI に一切依存しておらず、
  `cv::namedWindow`/`cv::imshow`/`cv::waitKey` を呼ぶのはプレビューを
  実際に表示する処理だけだった -- にもかかわらず、通常実行は常にこの
  3つを呼んでいたため、グラフィカルなログインセッションが一度も存在しない
  マシン(`--dry-run` の起動確認だけでは済まない、実際にカメラで検出・
  アラートさせ続けたい常時稼働サーバーなど)では、プレビューを見るつもりが
  無くても `focus_monitor` の検出・アラート機能そのものを一切使えなかった。
  詳しい挙動と使用例は下記「実行方法」節の `--headless` 自身の説明を参照。

## 必要環境

- CMake 3.16 以上
- C++17 対応コンパイラ
- OpenCV (`libopencv-dev` など)

Ubuntu/Debian の場合:

```sh
sudo apt-get update
sudo apt-get install -y --no-install-recommends libopencv-dev opencv-data
```

(`--no-install-recommends` を付けない場合、環境によっては mesa / gphoto2 / libinput
などの不要な推奨パッケージが原因でインストールに失敗することがあります。
`opencv-data` は Haar Cascade のデータファイルを含むパッケージです。)

顔検出用のカスケードファイルはリポジトリの `data/haarcascades/` に同梱済みなので、
`data/` を含むプロジェクトルートから実行すれば追加のダウンロードは不要です。
見つからない場合はシステムの標準インストール先（`/usr/share/opencv4/haarcascades/` など）
も自動的に探索します。任意のパスを使いたい場合は実行時の第1引数で指定できます。

## ビルド方法

```sh
mkdir build && cd build
cmake ..
cmake --build .
```

### インストール(任意)

`./build/focus_monitor` をそのまま実行する代わりに、`focus_monitor` を
`PATH` の通った場所(既定では `/usr/local/bin`)に置きたい場合:

```sh
sudo cmake --install build
```

`data/haarcascades/` 配下のカスケードファイルは一緒にはインストールされない。
プロジェクトルート以外から実行した場合、`cascade_path` を明示しない限り
`src/cascade_resolver.h` の `ResolveCascadePath` がシステムの標準インストール先
(`/usr/share/opencv4/haarcascades/` など、上記「必要環境」節の `opencv-data`
パッケージが提供する)を自動的に探すため、別途コピーする必要が無い。
`packaging/systemd/` 配下の2つのユニットサンプルはどちらも
`WorkingDirectory`/`ExecStart` でチェックアウト先の `build/focus_monitor` を
直接指す前提のままなので、インストール後に使う場合はそちらのパスを
`cmake --install` 先(例: `/usr/local/bin/focus_monitor`)に合わせて編集する。

## 実行方法

プロジェクトルートから実行してください（同梱のカスケードファイルを解決するため）。

```sh
./build/focus_monitor
```

`q` キーまたは ESC キーで終了します。`Ctrl-C`/`kill` による終了でも同じ
正常終了パスを通ります。

### 終了コード

- `0`: 正常終了。`q`/ESC、`Ctrl-C`/`kill` による終了はもちろん、`--help`/`-h`
  や `--version`/`-v`、`--stats` のようにカメラを開かずに完了する実行、
  および `--dry-run` でカスケードの読み込みとカメラのオープンの両方に
  成功した場合も含む(`--dry-run` はカメラ自体は実際に開くが、プレビュー
  ウィンドウは一切開かない点が `--help`/`--version`/`--stats` とは異なる)。
- `1`: 起動時のエラー(引数のパース失敗、`--stats` 実行時にログファイルが
  存在しない、ディスプレイが利用できない(`--dry-run`/`--headless` 時を
  除く)、カスケードファイルの読み込み失敗、カメラのオープン失敗)。
  `--headless` はこのディスプレイチェック自体をスキップする点のみ
  `--dry-run` と同じだが、それ以外は通常実行と同じ終了コードの付き方になる
  (`--dry-run` のように起動確認だけで `0` を返して終わることはなく、
  セッションが最後まで走って `q`/ESC 相当や `Ctrl-C`/`kill` で終了すれば
  `0`、カメラが切断されれば `2`)。
- `2`: セッション中にカメラが切断された(連続空フレームのしきい値を超えた)
  ことによる終了。`0`/`1` とコードを分けているのは、systemd の
  `Restart=on-failure`＋`SuccessExitStatus` や監視スクリプトなどから、
  「ユーザーが意図して終了した」場合と区別して自動再起動などの対応を
  できるようにするため。実際にこの組み合わせを使った systemd ユーザーユニットの
  サンプルを `packaging/systemd/focus-monitor.service` に用意している
  (`SuccessExitStatus=1` により、再起動が必要なのは終了コード `2` の
  ときだけになる)。`systemd-analyze verify` で構文は確認済み。

### systemd での自動実行(任意)

GUI のプレビューウィンドウを表示するにはログインセッション自身の
`DISPLAY`/`WAYLAND_DISPLAY` が必要なため、システム全体のユニットではなく
ユーザーユニット(`~/.config/systemd/user/`)として登録する。

```sh
cp packaging/systemd/focus-monitor.service ~/.config/systemd/user/
# ExecStart / WorkingDirectory のパスを実際のチェックアウト先に合わせて編集
systemctl --user enable --now focus-monitor.service
```

`DISPLAY`/`WAYLAND_DISPLAY` がそのユーザーセッションに自動的には渡っていない
環境(ログインマネージャの設定によってはよくある)では、`focus_monitor` は
クラッシュするのではなく上記の「ディスプレイが利用できない」エラーで
終了コード `1` を返す。`SuccessExitStatus=1` によりこれは「成功」扱いとなり、
再起動を無限に繰り返すことはない。

そもそもグラフィカルなログインセッション自体が存在しない(あるいは
いつ起動するか分からない)マシン -- カメラだけ繋がった常時稼働サーバーなど
-- では、ユーザーユニットの `After=graphical-session.target` に頼る代わりに
`ExecStart` へ `--headless` を渡せば、プレビューウィンドウを一切開かずに
検出・アラート・セッションログ記録を実行できる(下記 `--headless` 自身の
説明を参照)。この場合は `graphical-session.target` を待つ必要が無いため、
システム全体のユニット(`/etc/systemd/system/`)として登録してもよい -- その
ための実例を `packaging/systemd/focus-monitor-headless.service` に用意している。
ユーザーユニット版と違い、対話ログインしているデスクトップユーザーの
セッションに乗るわけではなく、既定では `root` として動いてしまうため、
カメラ (`/dev/video*`) を触れる専用の非 root アカウントを用意し (`video`
グループに追加)、ユニット側の `User=`/`WorkingDirectory`/`ExecStart` を
実際のデプロイ先に合わせて編集してから登録する:

```sh
sudo cp packaging/systemd/focus-monitor-headless.service /etc/systemd/system/
# User= / WorkingDirectory / ExecStart のパスを実際の配置に合わせて編集
sudo systemctl enable --now focus-monitor-headless.service
```

(`systemd-analyze verify` で構文は確認済み。)



```sh
./build/focus_monitor [cascade_path] \
    [--camera N] \
    [--grace-period SECONDS] \
    [--alert-delay SECONDS] \
    [--alert-interval SECONDS] \
    [--session-log PATH] [--no-session-log] \
    [--min-face-size PX] [--max-face-size PX] [--width PX] [--height PX] \
    [--scale-factor FACTOR] [--min-neighbors N] \
    [--max-consecutive-empty-frames N] [--stats] [--dry-run] [--headless] \
    [--config PATH] [--version|-v] [--help|-h]
```

`cascade_path`(位置引数)、`--session-log PATH`、`--config PATH` の3箇所は、
先頭が `~` または `~/...` の場合に `$HOME` へ展開される(`src/config.h` の
`ExpandHomeDirTilde`)。対話シェルから直接タイプした値はシェル自身がすでに
`~` を展開してくれるが、`--config` ファイルの中に書いた値(シェルを一切
経由しない)や、systemd ユニットの `ExecStart=` ・スクリプトから `execve`
で直接起動する場合の引数には、そのシェルの恩恵が及ばない -- 実際に
`--config` ファイル内で `--session-log ~/mylog.csv` と書いた場合、以前は
`~` が展開されず文字通りの `~/mylog.csv` というパスとして扱われてしまう
(`--stats` 実行時に `No session log found at ~/mylog.csv` とそのまま
表示される)ことを直接確認した上で修正したもの。`~username`(別ユーザーの
ホームディレクトリ)は展開されず、そのまま残る。

- `--camera N`: 使用するカメラのデバイス番号(既定 0)。負の値はエラーになる。
- `--width PX` / `--height PX`: カメラの解像度を指定する(既定はカメラ
  オープン時のデフォルト解像度のまま)。`cv::VideoCapture::set` へそのまま
  渡すベストエフォートのリクエストであり、ドライバ側が対応していない
  解像度を指定した場合は無視されたり別の値になったりすることがある
  (その場合でも検出処理自体は実際に得られたフレームサイズに対して
  正しく動作する)。0 以下の値はエラーになる。
- `--grace-period SECONDS`: 顔検出が途切れてから Not focused と判定するまでの
  許容時間(既定 2 秒)。
- `--alert-delay SECONDS`: Not focused になってから最初のアラートまでの時間
  (既定 10 秒)。
- `--alert-interval SECONDS`: 最初のアラート以降、Not focused が続く間の
  繰り返し間隔(既定 30 秒)。`0` を指定した場合、一定間隔での繰り返しには
  ならない点に注意: 間隔チェックが常に真になるため、Not focused かつ
  `--alert-delay` 経過後は処理する全フレームでアラートが発火する
  (`src/alert_scheduler.h` 自身のコメント参照)。カメラのフレームレート
  (一般的に 30fps 程度)分だけ毎秒 `notify-send` が呼ばれ続けることになる
  ため、「素早く繰り返す」目的で指定する値としては意図しない挙動になりうる。

  (`--grace-period`/`--alert-delay`/`--alert-interval` はいずれも 0 以上
  10^9 秒(約 31.7 年)以下の有限な数値のみ受け付ける。負の値や `nan`/`inf`
  は時間として意味を持たず、極端に大きい値も同様に、内部で
  `std::chrono::duration` に変換する際未定義動作になり得るため、
  指定した時点でエラーとして拒否する。上限は実用上あり得る値より
  はるかに大きく取っているだけで、通常の使用でこの上限に達することはない。)
- `--session-log PATH`: セッション終了時にサマリ(CSV)を追記するファイルのパス
  (既定 `focus_sessions.csv`)。
- `--no-session-log`: セッションログの記録を無効化する。
- `--min-face-size PX`: 顔検出の最小サイズ(ピクセル、正方形の一辺、既定 60)。
  0 以下の値はエラーになる。
- `--max-face-size PX`: 顔検出の最大サイズ(ピクセル、正方形の一辺、既定は
  無制限)。0 以下の値はエラーになる。`--min-face-size` より小さい値を
  指定した場合もエラーになる(検索範囲が空になり、何も検出されなくなるため)。
- `--scale-factor FACTOR`: `detectMultiScale` が探索ウィンドウを縮小していく
  倍率(既定 1.1)。値を大きくするほど探索するスケールの段階数が減り検出は
  速くなるが、サイズが段階の間に収まる顔を見落としやすくなる。1.0 以下の値は
  探索が縮小しなくなる(進行しなくなる)ため、有限かつ 1.0 より大きい値のみ
  受け付ける。
- `--min-neighbors N`: `detectMultiScale` が1つの候補領域を実際の顔として
  採用するために必要な近傍矩形数(既定 4)。値を大きくするほど誤検出は
  減るが検出漏れが増えやすくなる。1 以上の整数のみ受け付ける。
- `--max-consecutive-empty-frames N`: カメラから空フレームが何回連続したら
  本当に切断されたと判断するか(既定 30、既定の再試行間隔10msで約300ms相当。
  `src/consecutive_failure_guard.h`)。正の整数のみ受け付ける。
- `--stats`: カメラを一切開かず、`--session-log`(既定 `focus_sessions.csv`)の
  これまでの履歴を集計して表示し、終了する。セッション数・合計追跡時間・
  平均集中率(各セッションの長さで重み付けした平均。10分@90%のセッションは
  10秒@10%のセッションより平均への影響が大きい)・合計アラート回数
  (`alert_count` 列の単純合計。平均集中率と違い長さで重み付けしない --
  アラート回数はセッションの長さに対する割合ではなく、そもそもの発生
  回数そのものなので)・セッションあたりの平均アラート回数(合計アラート
  回数 ÷ セッション数の単純平均。これも合計アラート回数自体がすでに
  重み付けなしの合計である以上、長さで重み付けし直す理由はない)を表示
  する。合計アラート回数は、まだ `alert_count`
  列が存在しなかった頃のログ行(3列構成)も 0 として読み込める
  (「分からない」を「0 だった」と区別せず扱う、既存の集中率の範囲外の
  値と同じ考え方)。ログファイルが存在しない場合はエラーになるため、
  `--no-session-log` と併用はできない。

  ```sh
  $ ./build/focus_monitor --stats
  Sessions recorded: 12
  Total tracked time: 8640s
  Average focus rate: 78.3%
  Total alerts: 47
  Average alerts per session: 3.9
  ```
- `--dry-run`: カスケードファイルが読み込めること、指定したカメラ番号が
  オープンできること、`--session-log`(無効化していない場合)の出力先
  ディレクトリが実在することの3点だけを確認して終了する(`--session-log`
  自体はこの時点ではまだ一度も書き込みを試みない)。プレビューウィンドウは
  一切開かず(`cv::namedWindow` を呼ばない)、顔検出ループも実行しない。
  通常の実行に必要な `DISPLAY`/`WAYLAND_DISPLAY` のチェックも行わない
  -- そもそもウィンドウを開かないため確認する意味が無く、X 転送なしの
  単なる SSH セッションからでもカメラ・カスケード・セッションログ出力先の
  健全性だけを確認できる(systemd ユニットの `ExecStartPre` や、セットアップ
  直後の簡単な動作確認に便利)。存在しない `--session-log` ディレクトリは
  通常実行時だと `AppendSessionSummary` が警告を出すだけでセッション自体は
  正常終了してしまう(セッションの記録自体をクラッシュさせないための
  意図的な設計)ため、タイプミスしたディレクトリに気づかないままセッションを
  丸ごと終えてしまいかねない -- `--dry-run` はこの問題もその場で検出する。
  カスケードの読み込み失敗・カメラのオープン失敗・セッションログ出力先
  ディレクトリが存在しない場合は、いずれも終了コード `1` を返す
  (カスケード・カメラの失敗は通常実行時と同じエラー文言)。成功時は
  終了コード `0`。成功時はさらに、`--config` ファイルやコマンドライン引数で
  実際に有効になっている設定値一覧(カスケードパス・カメラ番号・
  grace period・アラートの遅延/間隔・セッションログの出力先・顔サイズの
  上下限・要求解像度・`scale_factor`/`min_neighbors`・連続空フレームの
  許容回数・`--headless`)を `FormatConfigSummary`(`src/config.h`)で
  表示する -- `--config` ファイルの設定が意図通り反映されているかを、
  実際にセッションを開始して(grace period やアラート間隔は実時間で
  待たないと分からない)確認する以外に見る方法が今までなかった。

  ```sh
  $ ./build/focus_monitor --dry-run
  [focus-monitor] Camera resolution: 1280x720
  [focus-monitor] Dry run OK -- cascade loaded, camera 0 opened successfully, and --session-log's directory exists.
  Effective configuration:
    cascade path: (auto-detect)
    camera index: 0
    grace period: 2s
    alert delay: 10s
    alert interval: 30s
    session log: focus_sessions.csv
    min face size: 60px
    max face size: (unbounded)
    requested camera resolution: (use camera default)
    scale factor: 1.1
    min neighbors: 4
    max consecutive empty frames: 30
    headless: no
  ```
- `--headless`: `--dry-run` と違い、実際の検出・集中トラッキング・アラート・
  セッションログ記録ループを最後まで実行する -- ただし `cv::namedWindow`/
  `cv::imshow` を一切呼ばず、プレビューウィンドウを一度も開かない。顔検出・
  集中判定・アラート発火・セッションログ記録はいずれも GUI に一切依存しない
  ため、このウィンドウだけが `DISPLAY`/`WAYLAND_DISPLAY` を必要としている
  (通常実行時の「ディスプレイが利用できない」チェックも `--dry-run` と
  同様にスキップされる)。これまでは、ログイン済みのグラフィカルセッションが
  全く存在しないマシン(カメラは繋がっているがデスクトップ環境を一度も
  起動しない常時稼働サーバーや、純粋なヘッドレス機)では、プレビューを
  見るつもりが無くても `focus_monitor` の検出・アラート機能自体を一切
  使う方法が無かった -- `--dry-run` は起動確認用の一度きりのチェックで
  終わってしまい、実際のセッションには使えないため。ウィンドウも
  `q`/ESC キー入力も無いので、終了は `--dry-run` 同様 `Ctrl-C`/`kill`
  (終了コード `0`)かカメラの切断(終了コード `2`)のいずれかのみになる。
  `--dry-run` と同時に指定しても問題はない(`--dry-run` 側の一度きりの
  チェックが先に完了して終了するため、`--headless` は単に無関係になる
  だけ)。

  ```sh
  $ ./build/focus_monitor --headless --session-log ~/focus_sessions.csv
  [focus-monitor] Camera resolution: 1280x720
  [focus-monitor] Focus lost
  [focus-monitor] Focus regained
  ^C[focus-monitor] Shutting down (signal received)
  ```
- `--config PATH`: 上記の各オプションと同じフラグを、コマンドラインではなく
  テキストファイルから読み込む(`src/config.h` の `ReadConfigFileArgs`)。
  ファイルの各行はコマンドラインに書くのと同じトークン(フラグ名とその値、
  空白区切り)で、`#` 以降はその行の末尾までコメントとして無視される
  (行全体がコメントの行や空行も無視される)。ファイルの内容は実際の
  コマンドライン引数より前に展開されるだけなので、同じフラグが
  コマンドライン側にも書かれていれば(ファイル内の `--config` 自体の
  位置に関わらず)常にコマンドライン側の値が優先される -- 他のフラグが
  重複して指定された場合に後方(この場合は実際のコマンドライン側)が
  優先されるのと同じ仕組みがそのまま働くだけで、専用の上書き処理を
  別途持っているわけではない。ファイルが開けない場合はエラーになる。

  ```sh
  # ~/.focus_monitor.conf
  --grace-period 3
  --alert-interval 60
  --min-face-size 80  # このデスクではカメラが少し遠い
  ```
  ```sh
  $ ./build/focus_monitor --config ~/.focus_monitor.conf
  ```

  `--config` 自体が一度も指定されなかった場合、`$HOME/.focus_monitor.conf`
  が存在すればそれを自動的に読み込む(存在しない場合は単に無視され、
  エラーにはならない -- まだ設定ファイルを用意していないのがごく普通の
  状態であるため)。つまり上記の例と同じ内容を `~/.focus_monitor.conf`
  に置いておけば、`--config` を毎回指定する必要すら無くなる:

  ```sh
  $ ./build/focus_monitor
  ```

  コマンドライン側に明示的な `--config` がある場合は、この自動読み込みは
  一切行われず常にそちらが優先される。デフォルトのパスが存在するが
  読み込めない(権限など)場合は、明示的な `--config` と同じくエラーになる
  -- 「存在しない」ことだけが無視される特別扱いであり、「存在するのに
  読めない」ことまで無視されるわけではない。
- `--version`/`-v`: ビルド元のコミットハッシュを `focus-monitor <hash>` の
  形式で標準出力に表示して終了する(終了コード `0`)。`--help` と同じく
  コマンドライン上のどこに書かれていても常に優先される(両方指定された
  場合は `--help` が勝つ)。バージョン番号は採番・管理していないため、
  実際にビルドされたコミットそのものを報告する方が有用かつ陳腐化しない
  (`CMakeLists.txt` がビルド設定時に `git rev-parse --short HEAD` の
  結果を埋め込む。`git` が無い環境やチェックアウトでない場合は
  `unknown` にフォールバックする)。
- `--help`/`-h`: 使用方法を標準出力に表示して終了する(終了コード `0`)。
  コマンドライン上のどこに書かれていても、他のオプションの妥当性に関わらず
  常に優先される(例: `--camera` に値を渡さずに `--help` も渡した場合でも、
  値不足のエラーではなく使用方法が表示される)。`--version` より優先される。

### セッションログ (`focus_sessions.csv`)

各セッション終了時に以下の形式で1行追記される(ファイルにまだヘッダ行が無い場合は
それも書き込む -- 単に「存在しない」場合だけでなく、`mktemp` 等で作られた
既存だが空(0バイト)のファイルに対しても同様にヘッダ行を書き込む):

```
ended_at,duration_seconds,focus_percent,alert_count
2026-10-22T01:23:45Z,312.4,87.6,3
```

- `ended_at`: セッション終了時刻(UTC、ISO 8601)。
- `duration_seconds`: セッションの長さ(秒)。
- `focus_percent`: セッション全体に占める Focused 時間の割合(0-100%)。
- `alert_count`: セッション中に `AlertScheduler::ShouldAlert()` が true を
  返した(=実際に通知を発火した)回数。`focus_percent` と似ているようで
  実は違う情報を表す: 同じ `focus_percent` でも、長い1回の離席なら
  アラートは数回しか鳴らないが、同じ合計離席時間を何度も細切れの離席で
  過ごした場合は離席に戻るたびに `AlertScheduler` の delay がリセットされ、
  はるかに多い回数鳴る。この列が無かった頃(3列構成)のログ行は
  `alert_count` が記録されていないため、読み込み時は 0 として扱われる
  (「0 回だった」のか「そもそも記録していなかった」のかを区別できないが、
  これは `--stats` が既存の `focus_percent` の範囲外チェックと同様に
  「分からないものは 0 として扱う」という割り切りによるもの)。

`duration_seconds` と `focus_percent` は必ず同じ時間区間(セッション開始から
実際の終了時刻まで)を指す。`focus_percent` の計算に使う内部の集計は実際には
最後に処理したフレームの時点までしか進んでいないため、ログ書き込み直前に
その時点の状態を保ったまま終了時刻まで集計を進めてから `duration_seconds`
を算出している。

## テスト

`FocusTracker`(グレースピリオド・集中率の計算)、`AlertScheduler`(アラートの
発火タイミング。`--alert-interval 0` が一定間隔での繰り返しではなく、
delay 経過後の全呼び出しで発火することの確認を含む)、`Config`(コマンドライン引数のパース。
`--min-face-size`/`--max-face-size`/`--width`/`--height`/`--min-neighbors`/
`--max-consecutive-empty-frames` の6つが共有する `parse_positive_int` 自身の
「数値の後に余分な文字列が続く場合は拒否する」チェックを、この6つすべての
フラグ経由で(以前は `--max-consecutive-empty-frames` 経由でしか)確認すること、
`--config PATH` によるファイル読み込み -- ファイル側の設定がコマンドライン引数と
同じように適用されること、コメント行・空行が無視されること、同じフラグが
コマンドライン側にもあればそちらが優先されること(`--config` 自身がその
前後どちらにあっても)、ファイルが開けない場合にエラーになることに加え、
`--config` を一度も指定しなかった場合の `$HOME/.focus_monitor.conf` 自動読み込み
-- 存在する場合はそちらが読み込まれること、存在しない場合はエラーにならず
既定値のままであること、明示的な `--config` やコマンドライン側の同じフラグが
あれば常にそちらが優先されること、`HOME` が未設定(あるいは空)の場合は
この自動読み込み自体が行われないことを含む)、`ExpandHomeDirTilde`
(`~`/`~/...` が `home_dir` へ展開されること、`~username` やすでに絶対パスの
値はそのまま残ること、`home_dir` が `nullptr`/空文字列の場合は一切展開しない
こと、および `--session-log`・位置引数の `cascade_path`・`--config` 自身の
PATH という実際の3つの呼び出し箇所すべてで本当に展開が働いていることを
end-to-end で確認することを含む)、`session_logger`
(セッションサマリの CSV フォーマットとファイル追記 -- ファイルが単に存在しない
場合だけでなく、既存だが空のファイルに対してもヘッダ行が書き込まれることを含む
-- 、および `--stats` が使う
`ReadSessionLogStats` による集計・長さによる重み付け平均・壊れた行のスキップ。
数値として全く読めない行だけでなく、数値の後に余分な文字列が続く行(`std::stod`
は先頭の数値部分だけを読み取って残りを無視してしまうため)や、`nan`/`inf`の
ような有限でない値の行(`std::stod`はこれらも例外を出さず読み取ってしまうが、
`total_duration_seconds`への積算に混ざると以降の計算結果が全てNaNになるため、
他の行と同じく壊れた行としてスキップする必要がある)、さらに負の値や
極端に大きい(が有限な)値の行(`--stats`実行時に`main.cpp`が
`total_duration_seconds`を`long long`へキャストする際、桁が大きすぎると
未定義動作になる -- `-fsanitize=float-cast-overflow`で直接確認済み)、および
`focus_percent`が有限ではあるが`[0, 100]`の範囲外(本プログラム自身が書き出す
値は`FocusTracker::FocusRatio()`が返す`[0, 1]`の比率を100倍したものに限られる
ため、常にこの範囲に収まる)の行も
壊れた行として
スキップされることに加え、`\r\n`(CRLF)改行のログファイルも`\n`のみの
ファイルとまったく同じように読めること(手編集や、Excel・共有ドライブ経由など
Windows側で触られたファイルが CRLF になり得るため -- 各行の末尾に残る`\r`が
focus_percent フィールドの一部として扱われてしまい、`std::stod`の
「文字列全体を消費したか」チェックに引っかかって行全体が壊れた行として
スキップされてしまう、という実際に再現した不具合を修正したもの)、
`alert_count`(セッション間の単純合計であること、この列が無かった頃の
3列構成のログ行も 0 として読み込めること、`duration_seconds`/
`focus_percent` と同様に数値の後に余分な文字列が続く値や負・極端に
大きい値を持つ行は `alert_count` 単体の問題としてではなく行全体が
壊れた行としてスキップされることを含む)、および
`--dry-run` が使う `SessionLogDirectoryExists`(ディレクトリ部分を含むパスでは
実際にそのディレクトリが存在するかどうかを、含まない素のファイル名では
常に真を返すことをそれぞれ確認)を含む)、
`EscapeForShell`
(`notify-send` コマンド文字列へ埋め込む前のシェルエスケープ)、`BuildNotifySendCommand`
(組み立てたコマンド文字列がバックグラウンド実行(末尾の `&`)と出力のリダイレクトを
含むこと、および実際に `notify-send` の代わりとなるコマンドに差し替えて実行し、
それが長時間応答しなくても呼び出しがすぐに返ってくること)、`ShutdownFlag`
(`SIGINT`/`SIGTERM` ハンドラが実際にフラグを立てること)、`ResolveCascadePath`
(カスケードファイルの探索順)、`ConsecutiveFailureGuard`(連続失敗回数のしきい値
判定)、`display_format`(画面オーバーレイの2行 -- `FormatStatusLine`/
`FormatRatioLine` -- のフォーマット。パーセント表示は四捨五入ではなく切り捨て
であることも含む。起動時に実際のカメラ解像度を表示する `FormatCameraResolutionLine`
のフォーマットも同様にここでテストしている。この行が実際に受け取る
`cv::VideoCapture::get(CAP_PROP_FRAME_WIDTH/HEIGHT)` の戻り値は `double` であり、
`main.cpp` は以前これを直接 `static_cast<int>` していたが、NaN や int の範囲を
大きく超える値(ドライバが誤動作した場合など)に対してこのキャストは未定義動作に
なる -- `-fsanitize=float-cast-overflow` で直接確認済み。この変換を
`ClampCameraDimensionPx` として切り出し、有限かつ int の範囲内の値はそのまま
通し(`0` や `-1` のような、プロパティ取得失敗を表す正当な値も含む)、
そうでない値は同じ「取得できなかった」ことを表す `0` にフォールバックするように
した。このテストも含む)、`DisplayAvailable`(`DISPLAY`/`WAYLAND_DISPLAY` のどちらかが
空でない値で設定されていれば利用可能と判定するロジック)は、カメラや OpenCV に
依存しない純粋なロジックなので、外部テスト
フレームワークを追加せず、`tests/test_framework.h` の小さな自作ハーネスと
CTest だけでテストしている。もともと `ResolveCascadePath` は
`cv::utils::fs::exists` を使っていたため main.cpp 内に未テストのまま残って
いたが、`std::filesystem::exists` に置き換えて `src/cascade_resolver.h` へ
切り出すことで OpenCV 依存を切り、テスト可能にした。`display_format` も同様に、
もとは main.cpp 内にインラインで書かれていてテストが無かったロジックを
`src/display_format.h` へ切り出したもの。
`EscapeForShell` のテストは実際にシェル経由でコマンドを実行し、エスケープ後の
文字列が元の文字列へ正しくラウンドトリップすること、および悪意ある入力(`"`を
含む文字列)がダブルクオートを抜け出してコマンドインジェクションを起こさない
ことまで確認する。

```sh
cd build
ctest --output-on-failure
```
