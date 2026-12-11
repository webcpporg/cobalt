// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

// A cobalt::thread on Emscripten that has no timer waits in a condition variable, not in the
// reactor: main destroys it, which stops and joins it, without returning to its event loop. A
// wait in the reactor ends through the main thread's event loop, so the join would never return:
// asio's rounding of a reactor's waits must not give the thread a reactor that it does not use.
#include <webcpp/cobalt/channel.hpp>
#include <webcpp/cobalt/this_coro.hpp>
#include <webcpp/cobalt/thread.hpp>
#include <webcpp/test/exit_status.hpp>

#include <emscripten.h>
#include <boost/core/lightweight_test.hpp>

#include <atomic>
#include <cstdio>

namespace {
// Waits for a value that nobody sends.
webcpp::cobalt::thread worker(std::atomic<int>& started) {
    // NOLINTNEXTLINE(readability-static-accessed-through-instance)
    webcpp::cobalt::channel<int> values(0U, co_await webcpp::cobalt::this_coro::executor);
    started = 1;
    co_await values.read();
}

// clang-format off
// Kills the program after 20 s, from a thread of node's own: a join that never returns keeps the
// main thread, and every timer of its event loop, from running.
EM_JS(void, bound, (), {
    const {Worker} = require('worker_threads');
    new Worker("setTimeout(() => process.kill(process.pid, 'SIGKILL'), 20000)", {eval: true}).unref();
});
// Waits until the worker has started, and then long enough for it to be idle.
EM_ASYNC_JS(void, wait_idle, (const void* started), {
    const pause = milliseconds => new Promise(function(resolve) { setTimeout(resolve, milliseconds); });
    const deadline = performance.now() + 5000;
    while (!Atomics.load(HEAP32, started >>> 2)) {
        if (performance.now() > deadline)
            throw new Error('the cobalt thread did not start');
        await pause(5);
    }
    await pause(50);
});
// clang-format on
}  // namespace

int main() {
    bound();
    std::atomic<int> started{0};
    {
        const auto operation = worker(started);
        wait_idle(&started);
        BOOST_TEST(operation.joinable());
    }
    std::printf("cobalt idle worker joined\n");
    return webcpp::test::exit_status(boost::report_errors());
}
