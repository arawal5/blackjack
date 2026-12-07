# Blackjack Odds Engine

Calculates Expected Value (EV) for blackjack moves (Hit, Stand, Double, Surrender) in C++17 using recursion and memoization over a 6-deck shoe and gives optimal choice.

## Build & Run
```bash
g++ -O3 -std=c++17 blackjack.cpp -o blackjack && ./blackjack

[enter] for next hand
'r' to manual reshuffle
'q' to quit

```

## Planned
Pair splitting and simulating the full round where the player and dealer hit out their hands.
Potentially adding hi-lo counting as well.
