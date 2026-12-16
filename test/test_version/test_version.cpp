#include <unity.h>

#include "capabilities/version.h"

using capabilities::SchemaVersion;
using capabilities::canRead;

void setUp() {}
void tearDown() {}

static void test_same_version_is_readable() {
  TEST_ASSERT_TRUE(canRead({1, 2}, {1, 2}));
  TEST_ASSERT_TRUE(canRead({0, 3}, {0, 3}));
}

static void test_different_major_is_not_readable() {
  TEST_ASSERT_FALSE(canRead({1, 0}, {2, 0}));
  TEST_ASSERT_FALSE(canRead({2, 0}, {1, 0}));
  TEST_ASSERT_FALSE(canRead({0, 1}, {1, 1}));
}

static void test_minor_difference_is_readable_after_1_0() {
  TEST_ASSERT_TRUE(canRead({1, 0}, {1, 5}));
  TEST_ASSERT_TRUE(canRead({1, 5}, {1, 0}));
}

static void test_minor_difference_is_not_readable_before_1_0() {
  TEST_ASSERT_FALSE(canRead({0, 1}, {0, 2}));
  TEST_ASSERT_FALSE(canRead({0, 2}, {0, 1}));
}

static void test_library_reads_its_own_version() {
  TEST_ASSERT_TRUE(canRead(capabilities::kSchemaVersion, capabilities::kSchemaVersion));
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_same_version_is_readable);
  RUN_TEST(test_different_major_is_not_readable);
  RUN_TEST(test_minor_difference_is_readable_after_1_0);
  RUN_TEST(test_minor_difference_is_not_readable_before_1_0);
  RUN_TEST(test_library_reads_its_own_version);
  return UNITY_END();
}
