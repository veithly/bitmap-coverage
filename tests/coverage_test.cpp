#include "saturating_shift_coverage.hpp"

#include <cstdlib>
#include <iostream>
#include <random>
#include <string>
#include <string_view>
#include <utility>

using shift_coverage::Bitmap;
using shift_coverage::Coverage;
using shift_coverage::Threshold;

static void expect(bool yes, std::string_view why) {
    if (!yes) throw std::runtime_error(std::string(why));
}

template<class F>
static void expect_out_of_range(F fn) {
    try {
        fn();
    } catch (const std::out_of_range&) {
        return;
    }
    throw std::runtime_error("expected std::out_of_range");
}

static void bitmap_and_value_semantics() {
    for (const auto length : {0U, 1U, 63U, 64U, 65U, 127U, 128U, 129U}) {
        Bitmap full(length, true);
        expect(full.count() == length, "filled bitmap includes padding");
        if (length) {
            full.set(length - 1, false);
            expect(full.count() == length - 1, "clear last index");
            expect(!full.test(length - 1), "test cleared last index");
        }
        expect_out_of_range([&] { full.set(length); });
        expect_out_of_range([&] { (void)full.test(length); });
        Bitmap moved(std::move(full));
        expect(full.size() == 0 && full.count() == 0, "moved-from bitmap");
        full = moved;
        expect(full.count() == moved.count(), "copy assignment");
        moved.clear();
        expect(moved.count() == 0, "clear all bits");
    }
    Coverage a(5);
    a.add(Bitmap(5, true));
    Coverage b(1);
    b = a;
    a.clear();
    expect(b.size() == 5 && b.count_at(4) == 1 && a.count_at(4) == 0, "copy coverage");
    Coverage c(std::move(b));
    expect(c.size() == 5 && b.size() == 0, "move coverage");
    auto snapshot = c.snapshot(Threshold::one);
    c.add(snapshot);
    snapshot.clear();
    expect(c.count_at_least(Threshold::two) == 5, "snapshot independence");
}

static void clipping_and_queries() {
    Coverage c(130);
    Bitmap x(66);
    for (const auto i : {0U, 1U, 63U, 64U, 65U}) x.set(i);
    c.add(x, 63);
    for (const auto i : {63U, 64U, 126U, 127U, 128U}) {
        expect(c.count_at(i) == 1, "positive shift crossing a word");
    }
    c.add(x, -1);
    for (const auto i : {0U, 62U, 63U, 64U}) {
        expect(c.count_at(i) == (i >= 63U ? 2U : 1U), "negative clipping and overlap");
    }
    c.add(x, -65);
    expect(c.count_at(0) == 2 && c.count_at(65) == 0, "narrow negative clipping");
    c.add(x, 129);
    expect(c.count_at(129) == 1, "narrow positive clipping");
    c.add(x, std::numeric_limits<std::int64_t>::min());
    c.add(x, std::numeric_limits<std::int64_t>::max());
    c.add(x, -66);
    c.add(x, 130);
    c.add(Bitmap{}, -3);
    c.add(Bitmap{}, 3);
    expect(c.count_at_least(Threshold::one) == 8, "far shifts contribute nothing");
    expect(c.count_at_least(Threshold::two) == 3, "twice plane count");
    expect(c.first_below(Threshold::two) == 1, "first low count");
    expect(!c.first_below(Threshold::two, 63, 65), "fully covered strict interval");
    expect(c.first_below(Threshold::two, 64, 66) == 65, "first hole at boundary");
    expect(!c.first_below(Threshold::one, 130, 130), "empty query");
    c.add(x, 63);
    c.add(x, 63);
    expect(c.count_at(63) == 2 && c.count_at(127) == 2, "saturates on duplicates");
    expect_out_of_range([&] { (void)c.first_below(Threshold::one, 3, 2); });
    expect_out_of_range([&] { (void)c.first_below(Threshold::one, 0, 131); });
    expect_out_of_range([&] { (void)c.count_at(130); });

    Coverage empty(0);
    empty.add(x);
    empty.add(x, -1);
    expect(empty.count_at_least(Threshold::one) == 0, "empty destination");
    expect(!empty.first_below(Threshold::two), "empty destination query");
}

static void randomized_differential() {
    std::mt19937_64 rng(3967851);
    for (std::size_t job = 0; job < 3000; ++job) {
        const auto n = static_cast<std::size_t>(rng() % 393);
        Coverage covered(n);
        std::vector<unsigned> scalar(n);
        for (unsigned step = 0; step < 17; ++step) {
            const auto m = static_cast<std::size_t>(rng() % 393);
            auto offset = static_cast<std::int64_t>(rng() % 1001) - 500;
            if (step % 5 == 0) offset = static_cast<std::int64_t>(rng() % 13) - 6;
            if (step == 14) offset = std::numeric_limits<std::int64_t>::min();
            if (step == 15) offset = std::numeric_limits<std::int64_t>::max();
            const auto density = rng() % 101;
            Bitmap mask(m);
            for (std::size_t i = 0; i < m; ++i) {
                if (rng() % 100 >= density) continue;
                mask.set(i);
                // After this range check, signed addition cannot overflow.
                if (offset > -static_cast<std::int64_t>(m) &&
                    offset < static_cast<std::int64_t>(n)) {
                    const auto image = static_cast<std::int64_t>(i) + offset;
                    if (image >= 0 && image < static_cast<std::int64_t>(n)) {
                        auto& value = scalar[static_cast<std::size_t>(image)];
                        value = std::min(2U, value + 1);
                    }
                }
            }
            covered.add(mask, offset);
            std::size_t one = 0, two = 0;
            const auto begin = static_cast<std::size_t>(rng() % (n + 1));
            const auto end = begin + static_cast<std::size_t>(rng() % (n + 1 - begin));
            std::optional<std::size_t> need_one, need_two;
            for (std::size_t i = 0; i < n; ++i) {
                expect(covered.count_at(i) == scalar[i], "scalar value mismatch");
                one += scalar[i] >= 1;
                two += scalar[i] >= 2;
                if (i >= begin && i < end) {
                    if (scalar[i] < 1 && !need_one) need_one = i;
                    if (scalar[i] < 2 && !need_two) need_two = i;
                }
            }
            expect(covered.count_at_least(Threshold::one) == one, "scalar count one");
            expect(covered.count_at_least(Threshold::two) == two, "scalar count two");
            expect(covered.first_below(Threshold::one, begin, end) == need_one, "scalar first one");
            expect(covered.first_below(Threshold::two, begin, end) == need_two, "scalar first two");
        }
    }
}

int main() {
    try {
        bitmap_and_value_semantics();
        clipping_and_queries();
        randomized_differential();
        std::cout << "PASS: bitmap value semantics, clipping, word boundaries, queries, saturation\n"
                  << "PASS: 3000 seeded differential cases, 51000 insertions\n";
        return EXIT_SUCCESS;
    } catch (const std::exception& e) {
        std::cerr << "FAIL: " << e.what() << '\n';
        return EXIT_FAILURE;
    }
}
