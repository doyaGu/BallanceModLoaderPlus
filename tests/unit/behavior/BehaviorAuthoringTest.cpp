#include <BML/Behavior.hpp>
#include <BML/BB/Logics.hpp>
#include <gtest/gtest.h>

// No Loader is present. Missing services must fail without touching CK.
extern "C" int BML_GetInterface(const char *, uint16_t, const void **table) {
    if (table)
        *table = nullptr;
    return BML_ERROR_NOT_FOUND;
}

namespace {
using namespace BML;
static_assert(std::is_nothrow_move_constructible_v<Patch>);
static_assert(!std::is_copy_constructible_v<Patch>);
static_assert(std::is_copy_constructible_v<Edit>);

TEST(BehaviorAuthoring, EmptyChainsNeverBecomeValidOrChangeTheGraph) {
    GraphSnapshot empty;
    EXPECT_FALSE(empty.FindUnique("missing"));
    EXPECT_FALSE(empty.NextLink(empty.In(0)));
    EXPECT_FALSE(empty.PreviousLink(empty.Out(0)));
    EXPECT_FALSE(empty.FindEndOfChain(empty.In(0)));
    EXPECT_FALSE(empty.Target().DirectSource().IsValid());
    EXPECT_FALSE(PortRef{}.Get<float>());
    EXPECT_FALSE(NodeRef{}.Activate());
    auto service = Context().Behavior();
    auto draft = empty.Edit();
    EXPECT_FALSE(service.Commit(draft));
    EXPECT_FALSE(service.Inspect({}));
    EXPECT_FALSE(service.Call(Block(BML_BehaviorGuid{})));
    Patch p;
    EXPECT_TRUE(p.Close());
    EXPECT_TRUE(p.Close());
}
} // namespace
