// SPDX-License-Identifier: MIT
#include "record_loan.hpp"

#include <cstdio>
#include <cstdlib>

namespace {
using pectin::restoration::RecordLoan;

[[noreturn]] void fail(const char* expression, int line) {
    std::fprintf(stderr, "line %d failed: %s\n", line, expression);
    std::abort();
}

#define CHECK(expression) do { if (!(expression)) fail(#expression, __LINE__); } while (false)

template <size_t N>
using Words = uint32_t[N];

template <size_t N>
constexpr bool same(const Words<N>& a, const Words<N>& b) {
    for (size_t i = 0; i < N; ++i) {
        if (a[i] != b[i]) {
            return false;
        }
    }
    return true;
}

// The same restrictions hold for a clear loan, a missing snapshot and a stale token.
template <size_t N>
constexpr void reject_complete_operations(RecordLoan<N>& loan, uint32_t token,
                                          const Words<N>& words, bool enabled) {
    Words<N> out{};
    for (size_t i = 0; i < N; ++i) {
        out[i] = ~words[i];
    }
    CHECK(!loan.saved(token, out));
    for (size_t i = 0; i < N; ++i) {
        CHECK(out[i] == ~words[i]);
        CHECK(!loan.report_word(token, i, out[i]));
    }
    CHECK(!loan.matches(token, words, enabled));
    CHECK(!loan.original_enabled(token));
    CHECK(!loan.report_enabled(token, !enabled));
    CHECK(!loan.finish(token, words, enabled));
}

template <size_t N>
constexpr void verify(const RecordLoan<N>& loan, uint32_t token,
                      const Words<N>& original, bool was_enabled,
                      const Words<N>& expected, bool enabled) {
    Words<N> out{};
    CHECK(loan.pending());
    CHECK(loan.original_enabled(token) == was_enabled);
    CHECK(loan.saved(token, out));
    CHECK(same(out, original));
    CHECK(loan.matches(token, expected, enabled));
    CHECK(!loan.matches(token, expected, !enabled));
}

template <size_t N>
constexpr void cycle(RecordLoan<N>& loan, uint32_t token, bool was_enabled) {
    Words<N> original{}, input{}, expected{};
    for (size_t i = 0; i < N; ++i) {
        original[i] = i == 0 ? 0u : UINT32_MAX / static_cast<uint32_t>(i);
        input[i] = expected[i] = original[i];
    }

    CHECK(!loan.pending());
    CHECK(!loan.retire_if_changed(token));
    CHECK(!loan.finish_missing(token, true));
    reject_complete_operations(loan, token, original, false);
    CHECK(loan.capture(token, input, was_enabled));
    for (auto& word : input) {
        word = ~word;
    }
    CHECK(!loan.capture(token, input, !was_enabled));
    CHECK(!loan.capture(~token, input, !was_enabled));
    CHECK(!loan.note_missing(token));
    CHECK(!loan.note_missing(~token));
    CHECK(!loan.retire_if_changed(token));
    CHECK(!loan.finish_missing(token, true));
    CHECK(!loan.report_word(token, N, 13));
    CHECK(!loan.report_word(token, SIZE_MAX, 17));
    reject_complete_operations(loan, ~token, original, false);
    verify(loan, token, original, was_enabled, expected, false);

    // Every single-word foreign change must block completion.
    for (size_t i = 0; i < N; ++i) {
        expected[i] = ~original[i];
        CHECK(!loan.matches(token, expected, false));
        CHECK(!loan.finish(token, expected, false));
        expected[i] = original[i];
        verify(loan, token, original, was_enabled, expected, false);
    }

    for (size_t i = 0; i < N; ++i) {
        CHECK(loan.report_word(token, i, input[i]));
        expected[i] = input[i];
        verify(loan, token, original, was_enabled, expected, false);
        CHECK(!loan.finish(token, original, was_enabled));
        CHECK(!loan.finish(token, expected, false));
    }
    CHECK(loan.report_enabled(token, true));
    for (size_t i = 0; i < N; ++i) {
        CHECK(!loan.report_word(token, i, original[i]));
        verify(loan, token, original, was_enabled, expected, true);
    }
    CHECK(!loan.finish(token, expected, true));
    CHECK(!loan.finish(token, original, true));
    CHECK(loan.report_enabled(token, false));
    for (size_t i = 0; i < N; ++i) {
        CHECK(!loan.report_word(~token, i, original[i]));
        verify(loan, token, original, was_enabled, expected, false);
        CHECK(loan.report_word(token, i, original[i]));
        expected[i] = original[i];
        verify(loan, token, original, was_enabled, expected, false);
        if (i + 1 < N) {
            CHECK(!loan.finish(token, expected, false));
            CHECK(!loan.finish(token, original, was_enabled));
        }
    }

    // Matching contents alone cannot settle a mismatched flag.
    CHECK(loan.report_enabled(token, !was_enabled));
    CHECK(!loan.finish(token, original, was_enabled));
    CHECK(!loan.finish(token, original, !was_enabled));
    CHECK(loan.report_enabled(token, was_enabled));
    CHECK(!loan.finish(token, original, !was_enabled));
    reject_complete_operations(loan, ~token, original, was_enabled);
    verify(loan, token, original, was_enabled, original, was_enabled);
    CHECK(loan.finish(token, original, was_enabled));
    CHECK(!loan.pending());
    reject_complete_operations(loan, token, original, was_enabled);
}

constexpr bool repeated_cycles() {
    RecordLoan<1> loan;
    cycle(loan, 0, true);
    cycle(loan, UINT32_MAX, false);
    return !loan.pending();
}

static_assert(repeated_cycles());

void missing_and_retirement() {
    RecordLoan<3> loan;
    const Words<3> original{17, 18, 19};
    CHECK(loan.capture(2, original, true));
    CHECK(loan.retire_if_changed(1));
    CHECK(!loan.pending());
    CHECK(!loan.retire_if_changed(2));
    CHECK(loan.capture(1, original, true));
    reject_complete_operations(loan, 2, original, false);
    verify(loan, 1, original, true, original, false);
    CHECK(loan.retire_if_changed(0));

    // No remnants of a previous snapshot may be used for a missing record.
    CHECK(loan.note_missing(0));
    for (int attempt = 0; attempt < 4; ++attempt) {
        CHECK(!loan.finish_missing(0, false));
        CHECK(!loan.finish_missing(1, true));
        CHECK(!loan.note_missing(1));
        CHECK(!loan.note_missing(0));
        CHECK(!loan.capture(0, original, false));
        CHECK(!loan.capture(1, original, false));
        CHECK(!loan.retire_if_changed(0));
        reject_complete_operations(loan, 0, original, false);
        CHECK(loan.pending());
    }
    CHECK(loan.finish_missing(0, true));
    CHECK(!loan.finish_missing(0, true));
    CHECK(!loan.pending());
    CHECK(loan.note_missing(UINT32_MAX));
    CHECK(loan.retire_if_changed(0));
    CHECK(!loan.pending());
    CHECK(!loan.finish_missing(UINT32_MAX, true));
}

// One call represents a serialized interval. The test only changes conditions
// between calls. Every write that succeeds is immediately confirmed.
struct Caller {
    static constexpr size_t width = 4;
    using Record = Words<width>;
    static constexpr Record original{10, 20, 30, 40};
    static constexpr Record payload{1, 2, 3, 4};
    RecordLoan<width> loan;
    Record words{10, 20, 30, 40};
    uint32_t token = 7;
    bool enabled = true;
    bool available = true;
    bool authorized = true;
    bool busy = false;
    bool admitting = false;
    unsigned in_flight = 0;
    size_t reject_word = width;
    bool reject_enable = false;
    unsigned writes = 0;
    unsigned publications = 0;

    bool ready() const {
        return available && authorized && !busy && !admitting && in_flight == 0;
    }

    bool replace(const Record& target, bool publish) {
        if (!ready() || !loan.matches(token, words, enabled)) {
            return false;
        }
        if (enabled) {
            enabled = false;
            ++writes;
            CHECK(loan.report_enabled(token, false));
        }
        for (size_t i = 0; i < width; ++i) {
            if (words[i] == target[i]) {
                continue;
            }
            if (i == reject_word) {
                return false;
            }
            CHECK(!enabled);
            words[i] = target[i];
            ++writes;
            CHECK(loan.report_word(token, i, words[i]));
        }
        if (publish) {
            if (reject_enable) {
                return false;
            }
            CHECK(same(words, target));
            enabled = true;
            ++writes;
            ++publications;
            CHECK(loan.report_enabled(token, true));
        }
        return true;
    }

    bool start() {
        if (loan.pending() || !ready()) {
            return false;
        }
        const bool was_enabled = enabled;
        if (enabled) {
            enabled = false;
            ++writes;
        }
        CHECK(loan.capture(token, words, was_enabled));
        admitting = replace(payload, true);
        return admitting;
    }

    void stop() { admitting = false; }

    bool restore() {
        Record target{};
        if (!ready() || !loan.saved(token, target)) {
            return false;
        }
        return replace(target, loan.original_enabled(token)) && loan.finish(token, words, enabled);
    }

    void expect_delay() {
        const unsigned before = writes;
        CHECK(!restore());
        CHECK(!start());
        CHECK(writes == before);
        CHECK(loan.pending());
    }
};

void rejected_changes() {
    for (size_t i = 0; i < Caller::width; ++i) {
        Caller c;
        c.reject_word = i;
        CHECK(!c.start());
        CHECK(!c.admitting && !c.enabled && c.publications == 0);
        verify(c.loan, c.token, Caller::original, true, c.words, false);
        for (size_t j = 0; j < Caller::width; ++j) {
            CHECK(c.words[j] == (j < i ? Caller::payload[j] : Caller::original[j]));
        }
        CHECK(!c.start());
        CHECK(c.restore());
        CHECK(c.enabled && same(c.words, Caller::original));

        c.reject_word = Caller::width;
        CHECK(c.start());
        CHECK(c.enabled && same(c.words, Caller::payload));
        c.stop();
        c.reject_word = i;
        CHECK(!c.restore());
        CHECK(!c.enabled && c.publications == 2);
        verify(c.loan, c.token, Caller::original, true, c.words, false);
        for (size_t j = 0; j < Caller::width; ++j) {
            CHECK(c.words[j] == (j < i ? Caller::original[j] : Caller::payload[j]));
        }
        c.expect_delay();
        c.reject_word = Caller::width;
        c.reject_enable = true;
        CHECK(!c.restore());
        verify(c.loan, c.token, Caller::original, true, Caller::original, false);
        CHECK(!c.enabled && same(c.words, Caller::original));
        c.expect_delay();
        c.reject_enable = false;
        CHECK(c.restore());
        CHECK(c.enabled && c.publications == 3 && !c.loan.pending());
    }
}

void delayed_return() {
    Caller c;
    CHECK(c.start());
    c.expect_delay();
    c.in_flight = 1;
    c.stop();
    CHECK(!c.admitting && c.loan.pending() && c.enabled);
    c.expect_delay();
    c.in_flight = 0;
    for (int attempt = 0; attempt < 4; ++attempt) {
        c.busy = true;
        c.expect_delay();
        c.busy = false;
        c.available = false;
        c.expect_delay();
        c.available = true;
        c.authorized = false;
        c.expect_delay();
        c.authorized = true;
    }
    // A foreign writer changes and later independently restores the record.
    for (auto& word : c.words) {
        word = ~word;
        c.expect_delay();
        word = ~word;
    }
    c.enabled = false;
    c.expect_delay();
    c.enabled = true;
    CHECK(c.restore());
    CHECK(same(c.words, Caller::original) && c.enabled);
    CHECK(c.start());
    c.stop();
    ++c.token; // Identical data, different ownership period.
    c.expect_delay();
    CHECK(c.loan.retire_if_changed(c.token));
    CHECK(!c.loan.pending() && same(c.words, Caller::payload) && c.enabled);

    Caller initially_off;
    initially_off.enabled = false;
    CHECK(initially_off.start());
    initially_off.stop();
    CHECK(initially_off.restore());
    CHECK(!initially_off.enabled && same(initially_off.words, Caller::original));
    CHECK(initially_off.publications == 1);
}
} // namespace

int main() {
    RecordLoan<2> pair;
    RecordLoan<13> larger;
    for (uint32_t token = 0; token < 32; ++token) {
        cycle(pair, token, token % 2 == 0);
        cycle(larger, ~token, token % 2 != 0);
    }
    missing_and_retirement();
    rejected_changes();
    delayed_return();
}
