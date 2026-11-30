# swraster

CPU で描く描き手 (WARP・lavapipe・SwiftShader・llvmpipe) を、同じ 2D の負荷 (th15 を真似た 1280×960 のアルファブレンドの四角と描き先の切り替え) で比べる。

- `src/`: 自作の測りのプログラム (D3D11・D3D12・D3D9・Vulkan・GL の裏方)。`bin/` はそれを llvm-mingw で組んだもの。
- `ci/fetch.py`: ランナーの上で公開の配布を取る (MSYS2 の Mesa 26.3.1、Chromium のスナップショットの SwiftShader、DXVK)。
- `ci/bench.py`: 描き手 × 負荷 × 核の数を流す。結果は artifact。
- WARP・D3D9On12 はランナーの OS にあるものを使う。Microsoft の DLL はこの枝に入れない。
