# Saturating Shift Coverage

A dependency-free C++20 header for tracking which positions are hit by zero,
one, or at least two shifted bitmaps. Use it to detect overlaps between
translated masks, identify gaps in redundant coverage, or combine finite
sets without keeping a counter for every position.

Each `add(mask, offset)` contributes one hit at `i + offset` for each set
source bit `i`. Hits outside the destination interval are discarded.
Source and destination lengths may differ. Offsets can be positive,
negative, or zero, with the full signed 64-bit range supported.

## Example

```cpp
#include "saturating_shift_coverage.hpp"
#include <cassert>

int main() {
    using namespace shift_coverage;
    Bitmap mask(5);
    mask.set(0);
    mask.set(2);
    mask.set(4);

    Coverage coverage(7);
    coverage.add(mask, 1);    // {1, 3, 5}
    coverage.add(mask, -1);   // {1, 3}; -1 was clipped

    assert(coverage.count_at(1) == 2);
    assert(coverage.count_at(5) == 1);
    assert(coverage.count_at_least(Threshold::two) == 2);
    assert(coverage.first_below(Threshold::two, 1, 6) == 2);
}
```

Copy `include/saturating_shift_coverage.hpp` into an existing project and add its location to
your compiler's include path. The library needs no compiled binary.

## Semantics and cost

- Separate calls represent separate hits. Adding the same source and offset
  twice counts twice. Deduplicate repeated inputs first if they are not
  independent. To model one input that covers several overlapping masks,
  first form its union by setting the corresponding bits in a single bitmap.
- `count_at(i)` returns 0, 1, or 2; counts above two stay at two.
  `count_at_least(Threshold::one)` includes all positions hit twice.
- `first_below(threshold, begin, end)` searches the half-open interval
  `[begin, end)` and returns `std::nullopt` if every requested position
  meets the threshold. The overload without endpoints searches all positions.
  Indices or intervals outside the bitmap bounds throw `std::out_of_range`.
- `snapshot(threshold)` returns a separate bitmap of positions at or above
  the threshold. It can be edited or added back independently. `clear()`
  resets coverage without reallocating the bitmaps.
- Updates use two packed planes: `twice |= once & incoming` followed by
  `once |= incoming`. An insertion visits at most
  `ceil(clipped_length / 64) + 1` destination words with no per-insertion
  allocation. Coverage uses two 64-bit words per
  64 destination positions (rounded up). Bit counts and snapshots scan
  the requested plane; `first_below` scans only the requested words up to
  its first result.

## Tests

```sh
make check
```

The suite covers empty windows, clipping at both ends, cross-word shifts,
extreme offset values, repeated additions, tail masks, copy and move
behavior, and seeded differential tests against a scalar implementation.

MIT licensed.
