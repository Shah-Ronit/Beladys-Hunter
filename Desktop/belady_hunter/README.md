# Belady Anomaly Hunter

A C++17 command-line tool for simulating page-replacement algorithms,
discovering Belady's Anomaly, and checking the inclusion (stack)
property.

## Overview

In virtual memory systems, a process accesses pages through a
**reference string**. Physical memory has a limited number of
**frames**, so when a requested page is not resident and all frames are
occupied, a page-replacement policy chooses a page to evict.

**Belady's Anomaly** occurs when increasing the number of available
frames increases the number of page faults for the same reference string
and replacement policy.

Belady Anomaly Hunter automates the study of this behavior. It can:

-   Simulate six page-replacement policies.
-   Count page faults for frame counts from 1 up to a selected maximum.
-   Print a step-by-step trace of page hits, faults, and resident pages.
-   Search for reference strings that trigger Belady's Anomaly.
-   Check the inclusion property after every reference.
-   Shrink discovered counterexamples by removing unnecessary
    references.

## Implemented policies

  -----------------------------------------------------------------------
  Policy                  Replacement rule        Notes
  ----------------------- ----------------------- -----------------------
  `FIFO`                  Evict the page loaded   Can exhibit Belady's
                          earliest.               Anomaly.

  `CLOCK`                 Second-Chance policy    Approximation of LRU;
                          using a circular hand   behavior is checked by
                          and reference bits.     the tool.

  `LRU`                   Evict the least         Stack policy; satisfies
                          recently used page.     inclusion.

  `OPT`                   Evict the page whose    Theoretical benchmark;
                          next use is farthest in requires knowledge of
                          the future (or never    future references.
                          occurs).                

  `LFU`                   Evict the least         Frequency counts are
                          frequently used         retained after
                          resident page; ties use eviction.
                          last-access time.       

  `LFU-RESET`             LFU variant tracking    A reloaded page starts
                          frequency for resident  with count 1.
                          pages.                  
  -----------------------------------------------------------------------

## Requirements

-   A C++17-compatible compiler, such as `g++`.
-   Linux, macOS, or Windows with a suitable C++ toolchain.
-   No third-party libraries are required.

## Build

From the directory containing `belady_hunter.cpp`, run:

``` bash
g++ -std=c++17 -O2 -Wall -Wextra belady_hunter.cpp -o belady_hunter
```

On Windows PowerShell, you can instead build an `.exe`:

``` powershell
g++ -std=c++17 -O2 -Wall -Wextra belady_hunter.cpp -o belady_hunter.exe
```

## Quick start

``` bash
./belady_hunter help
./belady_hunter list
./belady_hunter sim --policy all --frames 5
```

The default reference string is:

``` text
1 2 3 4 1 2 5 1 2 3 4 5
```

For each selected policy, the program prints page-fault counts for frame
counts 1 through the selected maximum and reports any increase between
adjacent frame counts.

### Step-by-step trace

``` bash
./belady_hunter sim --policy FIFO --frames 3 --trace
```

The trace displays the step number, referenced page, hit/fault result,
and resident page set after each access.

### Search for an anomaly

``` bash
./belady_hunter hunt --policy FIFO --method hill --frames 5
```

### Check the inclusion property on a supplied string

``` bash
./belady_hunter check --policy all --frames 5 --refs "1 2 3 4 1 2 5"
```

### Check random reference strings

``` bash
./belady_hunter check --policy all --frames 5
```

### Run the combined suite

``` bash
./belady_hunter suite --policy all --method hill --frames 5
```

The suite performs anomaly hunting and random inclusion checks for each
selected policy, then prints a summary.

## Commands and options

### `list`

``` text
./belady_hunter list
```

Displays the built-in policies.

### `sim`

``` text
./belady_hunter sim [--refs "1 2 3"] [--policy P] [--frames N] [--trace]
```

-   `--refs`: Reference string. Commas or spaces can separate page
    numbers.
-   `--policy`: One policy, a comma-separated list, or `all` (default:
    `all`).
-   `--frames`: Maximum frame count; results cover frame counts 1
    through this value (default: `5`).
-   `--trace`: Prints the detailed simulation for the selected frame
    count. In trace mode, if `--frames` is omitted, it uses 3 frames.

### `check`

``` text
./belady_hunter check [--refs "1 2 3"] [--policy P] [--frames N] \
  [--runs R] [--check-len L] [--check-pages K] [--seed S]
```

Checks the inclusion property.

-   If `--refs` is supplied, checks that reference string.
-   Otherwise, tests random reference strings.
-   `--runs`: Number of random strings (default: `5000`).
-   `--check-len`: Length of each random string (default: `40`).
-   `--check-pages`: Page-label range size (default: `8`).
-   `--seed`: Random seed (default: `12345`).
-   `--frames`: Checks frame counts 1 through this maximum (default:
    `5`).

The first violation is reported with its step, referenced page, resident
sets, and pages missing from the larger-frame set. The program attempts
to shrink the violating reference string.

### `hunt`

``` text
./belady_hunter hunt [--policy P] [--method M] [--frames N] [--pages K] \
  [--len L] [--trials T] [--iters I] [--budget SEC] [--seed S]
```

Searches for a reference string where a larger frame count produces more
page faults.

Search methods:

-   `random`: Generates random reference strings and tests them.
-   `hill`: Starts with a random string and applies mutations, retaining
    candidates with an equal or better fitness score.
-   `genetic`: Uses a population of 40 candidates, selection, crossover,
    and mutation.
-   `exhaustive`: Systematically enumerates canonical reference strings
    in increasing length order, subject to the configured page limit and
    time budget.

For heuristic methods, `--trials` controls independent search attempts
and `--iters` controls the iteration/evaluation budget used by each
search. Defaults: `30` trials and `3000` iterations.

For exhaustive search, `--len` is the maximum length to consider and
`--budget` is the time limit in seconds (default: `30`). The default
length is `12` for exhaustive search and `20` for other methods.

Other defaults:

-   `--policy`: `all`
-   `--frames`: `5`
-   `--pages`: `7`
-   `--seed`: `12345`

When an anomaly is found, heuristic searches shrink the discovered
string by trying to remove references while preserving the anomaly.
Exhaustive search checks lengths in increasing order; if it completes
all shorter lengths before finding a result, it can report the result as
shortest within the configured search bounds.

### `suite`

``` text
./belady_hunter suite [same options as hunt]
```

Runs anomaly hunting and random inclusion-property checks for each
selected policy, then prints a summary table.

## Key concepts

### Page fault

A page fault occurs when the requested page is not currently resident in
the simulated frames. A hit occurs when it is already resident.

### Belady's Anomaly

For a reference string `R`, an anomaly exists if, for some adjacent
frame counts `f` and `f + 1`:

``` text
page_faults(R, f + 1) > page_faults(R, f)
```

### Inclusion property

Let `M_f(t)` be the set of pages resident after reference step `t` with
`f` frames. The inclusion property requires:

``` text
M_f(t) is a subset of M_(f+1)(t)
```

for every step `t` and every adjacent frame count tested.

The program checks actual resident sets after each reference. Random
checks provide experimental evidence for tested inputs; they are not a
mathematical proof for all possible reference strings.

## Design

The implementation uses a shared abstract `Policy` interface. Each
replacement policy implements:

-   `reset(frames, refs)`: Initialize the policy for a simulation.
-   `access(page, t)`: Process one page reference and return whether it
    caused a fault.
-   `resident()`: Return the pages currently resident in memory.

The common `simulate()` function drives any policy through the reference
string. The `Evaluator` calculates page-fault curves and detects
increases between adjacent frame counts. The inclusion checker stores
resident-page snapshots for each frame count and compares adjacent sets.

## Limitations

-   This is a simulator and analysis tool, not an operating-system
    memory manager. It does not allocate or replace real process memory.
-   `OPT` uses the full reference string because it needs future
    references.
-   Random, hill-climbing, and genetic searches are heuristic. Failure
    to find an anomaly does not prove that none exists.
-   Exhaustive search is bounded by the maximum string length, page
    limit, and time budget. A shortest-result claim is valid only within
    those bounds and only if the search completes the shorter lengths.
-   Inclusion checks over random strings are tests, not proofs of a
    policy's behavior for every possible input.
-   Output is printed in the terminal; the current program does not
    generate graphs or a GUI.

## Suggested demo sequence

``` bash
# Show implemented policies
./belady_hunter list

# Show the classic FIFO fault curve
./belady_hunter sim --policy FIFO --frames 5

# Explain individual hits and faults
./belady_hunter sim --policy FIFO --frames 3 --trace

# Compare all policies on the default reference string
./belady_hunter sim --policy all --frames 5

# Search for a FIFO anomaly
./belady_hunter hunt --policy FIFO --method hill --frames 5

# Run hunting and inclusion checks for all policies
./belady_hunter suite --policy all --method hill --frames 5
```

## Repository layout

``` text
.
├── belady_hunter.cpp
└── README.md
```

## License

No license is specified in this repository. Add a license file if you
intend to distribute the project for reuse.
