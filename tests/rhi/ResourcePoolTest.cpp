// ハンドルとリソースの対応表（#36、ADR-030）。GPU を使わないので CI でも実行する

#include "rhi/ResourcePool.h"
#include "rhi/Handle.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>

namespace {

struct TestTag;
using TestHandle = ppa3d::rhi::Handle<TestTag>;
using Pool = ppa3d::rhi::ResourcePool<std::string, TestTag>;

} // namespace

TEST(ResourcePoolTest, DefaultHandleIsInvalid)
{
    const TestHandle handle;
    EXPECT_FALSE(handle.valid());
    Pool pool;
    EXPECT_EQ(pool.get(handle), nullptr);
    EXPECT_FALSE(pool.remove(handle));
}

TEST(ResourcePoolTest, InsertedValueIsFoundByItsHandle)
{
    Pool pool;
    const TestHandle first = pool.insert("first");
    const TestHandle second = pool.insert("second");
    ASSERT_TRUE(first.valid());
    ASSERT_TRUE(second.valid());
    EXPECT_NE(first, second);
    ASSERT_NE(pool.get(first), nullptr);
    ASSERT_NE(pool.get(second), nullptr);
    EXPECT_EQ(*pool.get(first), "first");
    EXPECT_EQ(*pool.get(second), "second");
    EXPECT_EQ(pool.size(), 2U);
}

TEST(ResourcePoolTest, RemovedHandleIsStaleEvenWhenTheSlotIsReused)
{
    Pool pool;
    const TestHandle old_handle = pool.insert("old");
    EXPECT_TRUE(pool.remove(old_handle));
    EXPECT_EQ(pool.get(old_handle), nullptr);
    EXPECT_FALSE(pool.remove(old_handle)); // 2 回目は何もしない

    // 空いた番号を使い回しても、世代が違うので古いハンドルでは見つからない
    const TestHandle new_handle = pool.insert("new");
    EXPECT_EQ(new_handle.index, old_handle.index);
    EXPECT_NE(new_handle.generation, old_handle.generation);
    EXPECT_EQ(pool.get(old_handle), nullptr);
    ASSERT_NE(pool.get(new_handle), nullptr);
    EXPECT_EQ(*pool.get(new_handle), "new");
    EXPECT_FALSE(pool.remove(old_handle));
    EXPECT_EQ(pool.size(), 1U);
}

TEST(ResourcePoolTest, HandleOutOfRangeIsNotFound)
{
    Pool pool;
    static_cast<void>(pool.insert("only"));
    EXPECT_EQ(pool.get(TestHandle{.index = 5, .generation = 1}), nullptr);
}

TEST(ResourcePoolTest, ClearDestroysEverything)
{
    ppa3d::rhi::ResourcePool<std::shared_ptr<int>, TestTag> pool;
    const auto value = std::make_shared<int>(1);
    const TestHandle handle = pool.insert(value);
    EXPECT_EQ(value.use_count(), 2);
    pool.clear();
    EXPECT_EQ(value.use_count(), 1);
    EXPECT_EQ(pool.get(handle), nullptr);
    EXPECT_EQ(pool.size(), 0U);
}
