// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

// A cobalt::thread on Emscripten sleeps through a wait shorter than a millisecond: its worker
// suspends and its own event loop turns, instead of its asking the main thread for a poll that
// does not wait, over and over, until the time has passed. The reactor of its context, which asio
// makes, rounds the wait up (asio's detail/browser_reactor.hpp). A wait that starts late finds
// its timer expired and rightly never sleeps, so the wait is repeated, 1 ms longer each time,
// until one slept. A slow machine also hides the polls of a worker that does not sleep to the end
// of its wait, so the test reads what the worker asks for as well: every timeout it gives select
// is of whole milliseconds. main is no coroutine, so that every poll the main thread sees is the
// worker's.
#include <webcpp/asio/steady_timer.hpp>
#include <webcpp/cobalt/op.hpp>
#include <webcpp/cobalt/result.hpp>
#include <webcpp/cobalt/this_coro.hpp>
#include <webcpp/cobalt/thread.hpp>
#include <webcpp/test/exit_status.hpp>

#include <emscripten.h>
#include <sys/select.h>
#include <boost/core/lightweight_test.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>

namespace {
struct results {
    std::atomic<int> done{0};
    /** The worker's polls with a timeout of 0, and with another. */
    std::atomic<int> zero{0};
    std::atomic<int> slept{0};
};

/** The waits asked of select, by the worker alone, that end in a part of a millisecond. */
int part_waits = 0;  // NOLINT(cppcoreguidelines-avoid-non-const-global-variables)

// clang-format off
// Posts a message to this thread, which its event loop delivers.
EM_JS(void, post_message, (), {
    const channel = new MessageChannel();
    const message = globalThis.webcppMessage = {delivered: false};
    channel.port1.onmessage = () => { message.delivered = true; channel.port1.close(); };
    channel.port2.postMessage(0);
});
EM_JS(int, message_delivered, (), { return globalThis.webcppMessage.delivered ? 1 : 0; });
// clang-format on

webcpp::cobalt::thread worker(results& result) {
    using clock_type = std::chrono::steady_clock;
    // NOLINTNEXTLINE(readability-static-accessed-through-instance)
    webcpp::asio::steady_timer timer(co_await webcpp::cobalt::this_coro::executor);
    bool slept = false;
    bool polled_once = true;
    bool whole = true;
    for (std::chrono::microseconds interval(900); whole && polled_once && !slept;
         interval += std::chrono::milliseconds(1)) {
        result.zero = 0;
        result.slept = 0;
        post_message();
        timer.expires_after(interval);
        const auto [error] =
            co_await webcpp::cobalt::as_tuple(timer.async_wait(webcpp::cobalt::use_op));
        BOOST_TEST(!error);
        BOOST_TEST(clock_type::now() >= timer.expiry());
        whole = BOOST_TEST_EQ(part_waits, 0);
        // The one poll of 0 finds the timer expired.
        polled_once = BOOST_TEST_LE(result.zero.load(), 1);
        slept = result.slept.load() > 0 && message_delivered() != 0;
    }
    result.done = 1;
}

// clang-format off
// On the main thread, where every poll is the worker's: counts them.
EM_JS(void, watch_polls, (std::atomic<int>* zero, std::atomic<int>* slept), {
    const original = doPollAsync;
    doPollAsync = (descriptors, count, timeout) => {
        Atomics.add(HEAP32, (timeout === 0 ? zero : slept) >>> 2, 1);
        return original(descriptors, count, timeout);
    };
});

EM_ASYNC_JS(void, wait_worker, (const void* done), {
    const deadline = performance.now() + 5000;
    while (!Atomics.load(HEAP32, done >>> 2)) {
        if (performance.now() > deadline)
            throw new Error('the cobalt thread did not finish');
        await new Promise(function(resolve) { setTimeout(resolve, 5); });
    }
});
// clang-format on
}  // namespace

// -Wl,--wrap=select (the Jamfiles): the timeouts as the reactor gives them, which Emscripten's
// select then rounds. The linker requires the __real_ and __wrap_ symbol prefixes.
// NOLINTBEGIN(bugprone-reserved-identifier,cert-dcl37-c,cert-dcl51-cpp,readability-identifier-naming)
extern "C" {
int __real_select(int count, fd_set* reads, fd_set* writes, fd_set* errors, timeval* timeout);

int __wrap_select(int count, fd_set* reads, fd_set* writes, fd_set* errors, timeval* timeout) {
    if (timeout != nullptr && timeout->tv_usec % 1000 != 0) {
        ++part_waits;
    }
    return __real_select(count, reads, writes, errors, timeout);
}
}
// NOLINTEND(bugprone-reserved-identifier,cert-dcl37-c,cert-dcl51-cpp,readability-identifier-naming)

int main() {
    results result;
    watch_polls(&result.zero, &result.slept);
    auto operation = worker(result);
    {
        // A timer the creator makes for the thread, perhaps before any of the thread's own,
        // leaves the thread's waits as they are.
        const webcpp::asio::steady_timer first(operation.get_executor());
    }
    wait_worker(&result.done);
    operation.join();
    std::printf("worker short waits complete\n");
    return webcpp::test::exit_status(boost::report_errors());
}
