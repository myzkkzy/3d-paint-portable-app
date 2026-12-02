#include "core/StrokeSample.h"

#include <gtest/gtest.h>

TEST(StrokeSample, DefaultPressureIsOne)
{
    const ppa3d::core::StrokeSample sample{};
    EXPECT_FLOAT_EQ(sample.pressure, 1.0f);
    EXPECT_FLOAT_EQ(sample.tilt.x, 0.0f);
    EXPECT_FLOAT_EQ(sample.tilt.y, 0.0f);
}
