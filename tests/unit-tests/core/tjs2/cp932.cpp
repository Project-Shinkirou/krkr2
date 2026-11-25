#include <catch2/catch_test_macros.hpp>

#include "encoding/Cp932.h"

TEST_CASE("Legacy script decoding accepts CP932 extensions") {
    std::u16string decoded;
    REQUIRE(TVPDecodeCp932("x\x82\xa0\xfa\x40", decoded));
    CHECK(decoded == u"x\u3042\u2170");
}

TEST_CASE("Legacy script decoding rejects incomplete or unmapped CP932") {
    std::u16string decoded;
    CHECK_FALSE(TVPDecodeCp932("x\x82", decoded));
    CHECK_FALSE(TVPDecodeCp932("x\x82\x20", decoded));
}
