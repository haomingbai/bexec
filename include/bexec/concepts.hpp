/**
 * @file include/bexec/concepts.hpp
 * @brief Aggregate header for public bexec concepts.
 * @author Haoming Bai <haomingbai@hotmail.com>
 * @date   2026-05-12
 *
 * Copyright © 2026 Haoming Bai
 * SPDX-License-Identifier: MIT
 *
 * @details
 * Re-exports the operation, receiver, scheduler, sender, scope and stop concept
 * headers for users that want the full concept vocabulary.
 */

#pragma once

#ifndef BEXEC_INCLUDE_BEXEC_CONCEPTS_HPP_
#define BEXEC_INCLUDE_BEXEC_CONCEPTS_HPP_

#include <bexec/operation_state.hpp>
#include <bexec/receiver.hpp>
#include <bexec/scheduler.hpp>
#include <bexec/scope_concepts.hpp>
#include <bexec/sender.hpp>
#include <bexec/stop_token.hpp>
#endif  // BEXEC_INCLUDE_BEXEC_CONCEPTS_HPP_
