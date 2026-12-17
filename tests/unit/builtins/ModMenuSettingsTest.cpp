#include "ModMenu/ModMenuSettings.h"

#include <cstdint>
#include <memory>
#include <string>

#include <gtest/gtest.h>

namespace {
    class StubSettingsProvider final : public IModMenuSettingsProvider {
    public:
        std::uint64_t schemaRevision = 1;
        std::uint64_t valueRevision = 1;
        bool applyOk = true;

        bool QueryRevisions(std::uint64_t &outSchema,
                            std::uint64_t &outValue) const override {
            outSchema = schemaRevision;
            outValue = valueRevision;
            return true;
        }

        bool BuildSettings(const ModMenuOwner &owner,
                           ModMenuSettingsSnapshot &outSnapshot) const override {
            outSnapshot = {};
            outSnapshot.schemaRevision = schemaRevision;
            outSnapshot.valueRevision = valueRevision;
            ModMenuCategoryDocument cat;
            cat.key.id = "General";
            cat.label = "General";
            ModMenuSettingDocument setting;
            setting.key = {owner, "General", "Enabled"};
            setting.label = "Enabled";
            setting.type = IProperty::BOOLEAN;
            setting.value = true;
            cat.settings.push_back(std::move(setting));
            outSnapshot.categories.push_back(std::move(cat));
            return true;
        }

        ModMenuSettingsApplyResult ApplyEdits(const ModMenuEditBatch &) override {
            ModMenuSettingsApplyResult res;
            res.ok = applyOk;
            if (applyOk) {
                ++valueRevision;
                res.valueRevision = valueRevision;
            } else {
                res.error = "rejected";
            }
            return res;
        }
    };
} // namespace

TEST(ModMenuSettingsTest, RejectsInvalidRegistrationAndDuplicates) {
    ModMenuSettings registry;
    auto provider = std::make_shared<StubSettingsProvider>();

    EXPECT_FALSE(registry.Register("", provider));
    EXPECT_FALSE(registry.Register("TestMod", nullptr));
    EXPECT_EQ(registry.Generation("TestMod"), 0u);
    EXPECT_FALSE(registry.Find("TestMod"));

    ASSERT_TRUE(registry.Register("TestMod", provider));
    EXPECT_FALSE(registry.Register("TestMod", std::make_shared<StubSettingsProvider>()));

    const auto lookup = registry.Find("TestMod");
    ASSERT_TRUE(lookup);
    EXPECT_EQ(lookup.provider.get(), provider.get());
    EXPECT_GT(lookup.generation, 0u);
    EXPECT_EQ(registry.Generation("TestMod"), lookup.generation);
}

TEST(ModMenuSettingsTest, UnregisterAndReRegisterAdvancesGenerationAndRetainsLookup) {
    ModMenuSettings registry;
    auto first = std::make_shared<StubSettingsProvider>();
    ASSERT_TRUE(registry.Register("ExternalMod", first));

    const auto firstLookup = registry.Find("ExternalMod");
    ASSERT_TRUE(firstLookup);
    const std::uint64_t firstGen = firstLookup.generation;

    EXPECT_EQ(registry.RemoveOwner("ExternalMod"), 1u);
    EXPECT_EQ(registry.RemoveOwner("ExternalMod"), 0u);
    EXPECT_FALSE(registry.Find("ExternalMod"));
    EXPECT_EQ(registry.Generation("ExternalMod"), 0u);

    // Existing lookup still retains its shared_ptr safely.
    std::uint64_t schemaRev = 0;
    std::uint64_t valueRev = 0;
    EXPECT_TRUE(firstLookup.provider->QueryRevisions(schemaRev, valueRev));
    EXPECT_EQ(schemaRev, 1u);

    auto second = std::make_shared<StubSettingsProvider>();
    ASSERT_TRUE(registry.Register("ExternalMod", second));
    const auto secondLookup = registry.Find("ExternalMod");
    ASSERT_TRUE(secondLookup);
    EXPECT_GT(secondLookup.generation, firstGen);
    EXPECT_EQ(secondLookup.provider.get(), second.get());
}
