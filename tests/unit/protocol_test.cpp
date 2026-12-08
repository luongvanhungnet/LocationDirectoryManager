#include "shared/protocol/frame.hpp"
#include <gtest/gtest.h>
TEST(Protocol, FragmentedAndCoalesced) {
    ldm::Decoder d;
    auto s = ldm::frame({{"text", "Địa điểm"}});
    auto both = s + s;
    EXPECT_TRUE(d.feed(both.data(), 2).empty());
    auto values = d.feed(both.data() + 2, both.size() - 2);
    ASSERT_EQ(values.size(), 2);
    EXPECT_EQ(values[0]["text"], "Địa điểm");
}
TEST(Protocol, RejectOversize) {
    ldm::Decoder d;
    const char s[] = {127, 0, 0, 0};
    EXPECT_THROW(d.feed(s, 4), std::runtime_error);
}
TEST(Protocol, RejectMalformed) {
    ldm::Decoder d;
    const char s[] = {0, 0, 0, 1, 'x'};
    EXPECT_THROW(d.feed(s, 5), nlohmann::json::parse_error);
}
