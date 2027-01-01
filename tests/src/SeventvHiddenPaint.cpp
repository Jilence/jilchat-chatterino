// SPDX-FileCopyrightText: 2026 Contributors to Chatterino <https://chatterino.com>
//
// SPDX-License-Identifier: MIT

#include "providers/seventv/SeventvHiddenPaint.hpp"

#include "Test.hpp"

using namespace chatterino;

namespace {

SeventvHiddenPaint deserialize(const char *json, bool *error)
{
    rapidjson::Document doc;
    doc.Parse(json);
    return pajlada::Deserialize<SeventvHiddenPaint>::get(doc, error);
}

}  // namespace

TEST(SeventvHiddenPaint, RoundTrip)
{
    rapidjson::Document doc;
    const SeventvHiddenPaint paint{
        .id = "flare", .name = "Flare", .source = "BTTV"};
    const auto value =
        pajlada::Serialize<SeventvHiddenPaint>::get(paint, doc.GetAllocator());

    bool error = false;
    const auto loaded =
        pajlada::Deserialize<SeventvHiddenPaint>::get(value, &error);
    EXPECT_FALSE(error);
    EXPECT_EQ(loaded.id, "flare");
    EXPECT_EQ(loaded.name, "Flare");
    EXPECT_EQ(loaded.source, "BTTV");
}

TEST(SeventvHiddenPaint, Deserialize)
{
    bool error = false;
    EXPECT_EQ(deserialize(R"({"id": "01G"})", &error).id, "01G");
    EXPECT_FALSE(error);
    // saved before paints of other services could be hidden
    EXPECT_EQ(deserialize(R"({"id": "01G"})", &error).source, "7TV");

    for (const auto *json : {R"({"name": "Sunset"})", R"({"id": ""})", "[]"})
    {
        error = false;
        deserialize(json, &error);
        EXPECT_TRUE(error) << json;
    }
}

TEST(SeventvHiddenPaint, ComparesByID)
{
    // paints can be renamed
    EXPECT_EQ((SeventvHiddenPaint{"01G", "Sunset"}),
              (SeventvHiddenPaint{"01G", "Sunrise"}));
    EXPECT_FALSE((SeventvHiddenPaint{"01G", "Sunset"}) ==
                 (SeventvHiddenPaint{"01H", "Sunset"}));
    EXPECT_FALSE((SeventvHiddenPaint{"01G", "Sunset"}) ==
                 (SeventvHiddenPaint{"01G", "Sunset", "JilTV"}));
}
