#include "skye/Util.hpp"
#include "skye/testing/ExpectFailure.hpp"

#include <gtest/gtest.h>

namespace {

TEST( ScopeGuard, RunsItsCallableWhenLeftUndismissed ) {
  int runs = 0;
  {
    skye::util::ScopeGuard guard{ [&runs] { ++runs; } };
    EXPECT_EQ( runs, 0 );
  }
  EXPECT_EQ( runs, 1 );
}

TEST( ScopeGuard, DoesNothingOnceDismissed ) {
  int runs = 0;
  {
    skye::util::ScopeGuard guard{ [&runs] { ++runs; } };
    guard.Dismiss();
  }
  EXPECT_EQ( runs, 0 );
}

TEST( ScopeGuard, RollsBackWhenAFailureUnwinds ) {
  int value = 0;
  EXPECT_FAILURE( [&value] {
    value = 1;
    skye::util::ScopeGuard rollback{ [&value] { value = 0; } };
    skye::util::Fail( "Failing after the change." );
  }() );
  EXPECT_EQ( value, 0 );
}

TEST( ScopeGuard, KeepsTheChangeWhenDismissedBeforeAFailure ) {
  int value = 0;
  EXPECT_FAILURE( [&value] {
    value = 1;
    skye::util::ScopeGuard rollback{ [&value] { value = 0; } };
    rollback.Dismiss();
    skye::util::Fail( "Failing after the change was kept." );
  }() );
  EXPECT_EQ( value, 1 );
}

}
