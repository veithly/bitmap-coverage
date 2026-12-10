#ifndef SATURATING_SHIFT_COVERAGE_HPP_INCLUDED
#define SATURATING_SHIFT_COVERAGE_HPP_INCLUDED

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace shift_coverage {

namespace detail {
using Word = std::uint64_t;
inline constexpr std::size_t width = std::numeric_limits<Word>::digits;

constexpr Word low_mask(std::size_t count) noexcept {
    return count >= width ? ~Word{0} : (Word{1} << count) - 1;
}
}  // namespace detail

class Coverage;

// A fixed-length finite set of indices in [0, size()).
class Bitmap {
public:
    explicit Bitmap(std::size_t size = 0, bool filled = false)
        : size_(size), words_(size / detail::width + (size % detail::width != 0),
                             filled ? ~detail::Word{0} : detail::Word{0}) {
        if (filled && size % detail::width != 0) {
            words_.back() &= detail::low_mask(size % detail::width);
        }
    }

    Bitmap(const Bitmap&) = default;
    Bitmap& operator=(const Bitmap& other) {
        if (this != &other) {
            auto words = other.words_;
            words_.swap(words);
            size_ = other.size_;
        }
        return *this;
    }
    Bitmap(Bitmap&& other) noexcept
        : size_(std::exchange(other.size_, 0)), words_(std::move(other.words_)) {
        other.words_.clear();
    }
    Bitmap& operator=(Bitmap&& other) noexcept {
        if (this != &other) {
            words_ = std::move(other.words_);
            size_ = std::exchange(other.size_, 0);
            other.words_.clear();
        }
        return *this;
    }

    [[nodiscard]] std::size_t size() const noexcept { return size_; }

    [[nodiscard]] bool test(std::size_t index) const {
        check_index(index);
        return (words_[index / detail::width] >> (index % detail::width)) & 1U;
    }

    void set(std::size_t index, bool value = true) {
        check_index(index);
        auto& word = words_[index / detail::width];
        const auto mask = detail::Word{1} << (index % detail::width);
        if (value) {
            word |= mask;
        } else {
            word &= ~mask;
        }
    }

    void clear() noexcept { std::fill(words_.begin(), words_.end(), 0); }

    [[nodiscard]] std::size_t count() const noexcept {
        std::size_t total = 0;
        for (auto word : words_) {
            total += static_cast<std::size_t>(std::popcount(word));
        }
        return total;
    }

private:
    friend class Coverage;

    void check_index(std::size_t index) const {
        if (index >= size_) {
            throw std::out_of_range("bitmap index outside its domain");
        }
    }

    // Extract 64 consecutive bits from index, zero-padding past the end.
    // Callers ensure index < size_. Tail padding words/bits are always zero.
    [[nodiscard]] detail::Word word_from(std::size_t index) const noexcept {
        const auto word = index / detail::width;
        const auto shift = index % detail::width;
        const auto low = words_[word] >> shift;
        if (shift == 0 || word + 1 == words_.size()) {
            return low;
        }
        return low | (words_[word + 1] << (detail::width - shift));
    }

    std::size_t size_;
    std::vector<detail::Word> words_;
};

enum class Threshold { one, two };

// Each add() contributes at most one hit per destination bit. Counts saturate at 2.
class Coverage {
    static_assert(std::numeric_limits<std::size_t>::digits <=
                  std::numeric_limits<detail::Word>::digits);

public:
    explicit Coverage(std::size_t size) : once_(size), twice_(size) {}
    Coverage(const Coverage&) = default;
    Coverage& operator=(const Coverage& other) {
        if (this != &other) {
            Coverage copy(other);
            *this = std::move(copy);
        }
        return *this;
    }
    Coverage(Coverage&&) noexcept = default;
    Coverage& operator=(Coverage&&) noexcept = default;

    [[nodiscard]] std::size_t size() const noexcept { return once_.size(); }

    // Map each set source index i to i + offset, discarding out-of-range hits.
    // Repeated calls count independently, even when source and offset are the same.
    void add(const Bitmap& source, std::int64_t offset = 0) noexcept {
        const auto displacement = offset < 0
            ? static_cast<detail::Word>(-(offset + 1)) + 1U
            : static_cast<detail::Word>(offset);
        std::size_t src = 0;
        std::size_t dst = 0;
        if (offset < 0) {
            if (displacement >= source.size()) return;
            src = static_cast<std::size_t>(displacement);
        } else {
            if (displacement >= size()) return;
            dst = static_cast<std::size_t>(displacement);
        }
        auto remaining = std::min(source.size() - src, size() - dst);
        while (remaining != 0) {
            const auto word = dst / detail::width;
            const auto shift = dst % detail::width;
            const auto count = std::min(remaining, detail::width - shift);
            const auto have = (source.word_from(src) & detail::low_mask(count)) << shift;
            // The old once_ plane is essential: one insertion cannot count twice.
            twice_.words_[word] |= once_.words_[word] & have;
            once_.words_[word] |= have;
            src += count;
            dst += count;
            remaining -= count;
        }
    }

    [[nodiscard]] unsigned count_at(std::size_t index) const {
        return static_cast<unsigned>(once_.test(index)) +
               static_cast<unsigned>(twice_.test(index));
    }

    [[nodiscard]] std::size_t count_at_least(Threshold value) const noexcept {
        return plane(value).count();
    }

    // An owned snapshot. It may be modified or safely passed back to add().
    [[nodiscard]] Bitmap snapshot(Threshold value) const { return plane(value); }

    // Return the first destination index in [begin, end) below value, if any.
    [[nodiscard]] std::optional<std::size_t> first_below(
        Threshold value, std::size_t begin, std::size_t end) const {
        if (begin > end || end > size()) {
            throw std::out_of_range("coverage query outside its domain");
        }
        const auto& bits = plane(value);
        for (auto index = begin; index < end;) {
            const auto shift = index % detail::width;
            const auto count = std::min(end - index, detail::width - shift);
            const auto have = bits.words_[index / detail::width] >> shift;
            const auto missing = ~have & detail::low_mask(count);
            if (missing != 0) {
                return index + static_cast<std::size_t>(std::countr_zero(missing));
            }
            index += count;
        }
        return std::nullopt;
    }

    [[nodiscard]] std::optional<std::size_t> first_below(Threshold value) const {
        return first_below(value, 0, size());
    }

    void clear() noexcept {
        once_.clear();
        twice_.clear();
    }

private:
    [[nodiscard]] const Bitmap& plane(Threshold value) const noexcept {
        return value == Threshold::two ? twice_ : once_;
    }

    Bitmap once_;
    Bitmap twice_;
};

}  // namespace shift_coverage

#endif
