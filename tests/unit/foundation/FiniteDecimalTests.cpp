#include "Horo/Foundation/FiniteDecimal.h"

#include <catch2/catch_test_macros.hpp>

TEST_CASE("Finite decimals require one complete representable value", "[foundation][configuration]") {
    REQUIRE(Horo::ParseFiniteDecimal<float>("-1.25e+2") == -125.0F);
    REQUIRE(Horo::ParseFiniteDecimal<double>(".5") == 0.5);
    REQUIRE(Horo::ParseFiniteDecimal<double>("-0e-900") == 0.0);
    for (const auto text : {"", " 1", "1 ", "+1", "0x1p2", "-0X1.8P+1", "1,5", "1x", "1e", "inf", "NaN", "1e999", "1e-999"}) {
        CAPTURE(text);
        REQUIRE_FALSE(Horo::ParseFiniteDecimal<double>(text));
    }
    REQUIRE_FALSE(Horo::ParseFiniteDecimal<float>("1e40"));
    REQUIRE(Horo::ParseFiniteDecimal<double>("1e40").has_value());
}
