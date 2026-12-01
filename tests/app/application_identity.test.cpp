#include <memory>

#include <gtest/gtest.h>

#include "albor/render/icon_set.h"
#include "albor_embedded_icons.h"

TEST(StudioApplicationIdentityChecks, the_build_embeds_every_icon_size_and_the_identity) {
    // act
    const std::shared_ptr<const albor::IconSet> icon = albor::generated::application_icon();
    // assert
    ASSERT_NE(icon, nullptr);
    ASSERT_EQ(icon->sizes().size(), 4U);
    EXPECT_EQ(icon->sizes()[0]->width(), 16U);
    EXPECT_EQ(icon->sizes()[1]->width(), 32U);
    EXPECT_EQ(icon->sizes()[2]->width(), 48U);
    EXPECT_EQ(icon->sizes()[3]->width(), 64U);
    EXPECT_EQ(albor::generated::APPLICATION_ID, "com.github.spice-projects.xyce-studio");
}
