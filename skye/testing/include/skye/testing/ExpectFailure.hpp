#pragma once

#include "skye/Util.hpp"

#include <gtest/gtest.h>

/// Expects the expression to fail with skye::util::Failure. The expression is only run for whether it fails, so any
/// value it returns is dropped.
#define EXPECT_FAILURE( ... ) EXPECT_THROW( [&] { static_cast<void>( __VA_ARGS__ ); }(), ::skye::util::Failure )

/// Expects the expression to run without failing. Any value it returns is dropped.
#define EXPECT_NO_FAILURE( ... ) EXPECT_NO_THROW( [&] { static_cast<void>( __VA_ARGS__ ); }() )
