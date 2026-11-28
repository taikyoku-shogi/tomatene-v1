# Tomatene v1
Tomatene v1 is a proof-of-concept taikyoku shogi engine conforming to the ATSA rules and the ATSI v0 protocol.

![Tomatene playing itself](game.gif)

*A developmental version of Tomatene playing a game against itself. Sped up 10x except for the last ~10 seconds.*

It can be played with on https://taikyoku-shogi.github.io/play by using [websocketd](https://github.com/joewalnes/websocketd).

It uses compiler macros and constexpr spam to implement the pieces whilst avoiding the need to hard-code all 301 piece types.

Features:
- Alpha-beta minimax search
- Iterative deepening with aspiration windows
- Principal variation search
- Quiescence search (captures and promotions, bounded width/depth)
- Move ordering:
  - Transposition table (depth-preferred replacement, generation aging, shard locks)
  - Most Valuable Victim / Least Valuable Attacker for captures
  - Killer heuristic
  - History heuristic
- Lazy SMP: optional multi-threaded search with a shared transposition table
- Optional NNUE evaluation with an incrementally updated quantized accumulator
- Incremental move generation with attack maps
- Repetition draw detection
- Material evaluation
  - Individual piece evaluations calculated from movements
  - Pieces further forward and in the center are valued more
  - Bonus for being close to the (starting positions of the) royal families

## Protocols

Protocol frontends are thin adapters over the same position and search core:

- **ATSI v0** (original): `atsiinit v0`, `identify`, `time`, `player`,
  `startgame`, `opmove`, `win`/`loss`/`draw`, `tsfen`, `quit`.
- **USI-style**: `usi`, `isready`, `setoption name Threads value N`,
  `ucinewgame`, `position startpos|tsfen … moves …`, `go depth N|movetime MS|infinite`,
  `stop`, `quit`, `d`. It answers with `usiok`, `readyok`, `info …` and
  `bestmove …`. Moves use compact Taikyoku positions (`19aa19x`).

Both protocols share the same search, so improvements benefit either frontend.

## NNUE pipeline

The network maps coarse piece/zone features to 32 leaky-ReLU neurons and a
single score. Weights are quantized to int16 and the two accumulators (one per
side) are updated only when a square changes, so evaluation at a leaf is cheap.

```sh
make nnue-gen       # self-play samples from the classical eval -> data/nnue.txt
make nnue-train     # SGD training + quantization -> nets/tomatene.tnn
make nnue-verify    # load, verify header and check incremental accumulator
```

Commands: `nnue load|verify|on|off|gen|train|check|eval`. The USI frontend also
accepts `nnue load|on|off|eval`. The network is optional: without `nnue load`
the engine uses its handcrafted material/PSQT evaluation.

## Web evaluation monitor

`web/index.html` is a dependency-free page showing a Chess.com-style vertical
evaluation bar, an evaluation telemetry chart and the raw engine output. Feed it
from [websocketd](https://github.com/joewalnes/websocketd):

```sh
make serve            # websocketd on port 8080 (requires websocketd installed)
# open web/index.html?ws=ws://localhost:8080/
```

## Building and testing

```sh
make            # build dist/tomatene (g++ -std=c++23)
make test       # regression suite (perft goldens, apply/undo round trip)
make bench      # deterministic movegen/perft/search benchmark
make ci         # strict -Werror build + tests + benchmark
```

The same checks run in GitHub Actions for both g++ and clang++ on every push
and pull request (`.github/workflows/ci.yml`).

### Offline commands

The engine reads ATSI v0 commands from stdin. Before `atsiinit`, these extra
commands are available:

| Command | Description |
|---|---|
| `perft <depth>` | Node counts up to depth 6 (divide-free) |
| `perfttt <depth>` | Same, using the transposition table (corrupts it — testing only) |
| `search <depth>` | Static search with node count and NPS |
| `bestmove <depth>` | Iterative deepening from the current position |
| `threads <n>` | Set search thread count for ATSI games (default 1) |
| `searchmt <threads> <depth>` | Run Lazy SMP and report best move/score/nodes |
| `nnue …` | Load/train/verify the optional neural evaluation (see below) |
| `selftest` | Golden perft, apply/undo and Lazy SMP regression checks |
| `bench` | Performance snapshot |
| `pieces` / `values` | Piece table and derived material values |

They are also available as flags: `./dist/tomatene --selftest`, `--bench`.

### Perft golden values

`perft(1) = 488`, `perft(2) = 237797` from the initial position. These are
specific to **this engine's** piece definition set and rule interpretation;
they are regression guards, not universal Taikyoku Shogi values. Other engines
encode a different piece set and will legitimately report different counts.