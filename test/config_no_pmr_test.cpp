// Copyright (c) 2026 WebCpp.org
//
// Distributed under the Boost Software License, Version 1.0. (See
// accompanying file LICENSE_1_0.txt or copy at
// https://www.boost.org/LICENSE_1_0.txt)

#include <webcpp/asio/io_context.hpp>
#include <webcpp/cobalt.hpp>

#include <concepts>

#ifndef WEBCPP_COBALT_BACKEND_NO_PMR
#error "The Wasm backend must honor the consumer's no-PMR policy"
#endif

static_assert(
    std::same_as<webcpp::cobalt::executor, webcpp::asio_backend::io_context::executor_type>);
