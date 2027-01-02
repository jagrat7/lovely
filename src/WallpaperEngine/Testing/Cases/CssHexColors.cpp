#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <random>
#include <string>

#include "WallpaperEngine/Data/Builders/ColorBuilder.h"

using Catch::Matchers::WithinAbs;
using WallpaperEngine::Data::Builders::ColorBuilder;
using WallpaperEngine::Data::Model::Color;

namespace {
void checkColor (const Color& color, float r, float g, float b, float a) {
    CHECK_THAT (color.r, WithinAbs (r, 0.002f));
    CHECK_THAT (color.g, WithinAbs (g, 0.002f));
    CHECK_THAT (color.b, WithinAbs (b, 0.002f));
    CHECK_THAT (color.a, WithinAbs (a, 0.002f));
}
} // namespace

TEST_CASE ("Six digit css hex colors keep every channel and take the alpha argument") {
    checkColor (ColorBuilder::parse ("#ff8040"), 1.0f, 128 / 255.0f, 64 / 255.0f, 1.0f);
    checkColor (ColorBuilder::parse ("#ffffff", 0.25f), 1.0f, 1.0f, 1.0f, 0.25f);
    checkColor (ColorBuilder::parse ("#000000"), 0.0f, 0.0f, 0.0f, 1.0f);
}

TEST_CASE ("Eight digit css hex colors carry their own alpha") {
    checkColor (ColorBuilder::parse ("#ff804080"), 1.0f, 128 / 255.0f, 64 / 255.0f, 128 / 255.0f);
    checkColor (ColorBuilder::parse ("#FFFFFFFF", 0.0f), 1.0f, 1.0f, 1.0f, 1.0f);
}

TEST_CASE ("Short css hex colors expand by doubling each digit") {
    checkColor (ColorBuilder::parse ("#fff", 0.5f), 1.0f, 1.0f, 1.0f, 0.5f);
    checkColor (ColorBuilder::parse ("#f00"), 1.0f, 0.0f, 0.0f, 1.0f);
    checkColor (ColorBuilder::parse ("#08f8"), 0.0f, 136 / 255.0f, 1.0f, 136 / 255.0f);
}

TEST_CASE ("Malformed css hex colors are refused instead of parsed as garbage") {
    REQUIRE_THROWS (ColorBuilder::parse ("#ggg"));
    REQUIRE_THROWS (ColorBuilder::parse ("#12345"));
    REQUIRE_THROWS (ColorBuilder::parse ("#-1234567"));
    REQUIRE_THROWS (ColorBuilder::parse ("#"));
}

TEST_CASE ("Float and byte triples are unaffected by the hex path") {
    checkColor (ColorBuilder::parse ("1 1 1", 0.5f), 1.0f, 1.0f, 1.0f, 0.5f);
    checkColor (ColorBuilder::parse ("255,128,0"), 1.0f, 128 / 255.0f, 0.0f, 1.0f);
    checkColor (ColorBuilder::parse ("0.5 0.25 0.125 0.75"), 0.5f, 0.25f, 0.125f, 0.75f);
}

TEST_CASE ("Valid 3, 4, 6, and 8-digit CSS hex colors round-trip every channel") {
    std::mt19937 rng (0xC010A5U);
    std::uniform_int_distribution<int> byteDist (0, 255);
    std::uniform_int_distribution<int> nibbleDist (0, 15);
    std::uniform_real_distribution<float> alphaDist (0.0f, 1.0f);
    std::uniform_int_distribution<int> caseDist (0, 1);

    auto hexDigit = [&] (const int nibble) {
	const char* digits = caseDist (rng) ? "0123456789ABCDEF" : "0123456789abcdef";
	return digits[nibble];
    };

    for (int i = 0; i < 64; i++) {
	const int r = byteDist (rng);
	const int g = byteDist (rng);
	const int b = byteDist (rng);
	const int a = byteDist (rng);
	const float fallbackAlpha = alphaDist (rng);

	std::string hex6 = "#";
	for (const int channel : { r, g, b }) {
	    hex6 += hexDigit (channel >> 4);
	    hex6 += hexDigit (channel & 0xF);
	}
	CAPTURE (hex6, fallbackAlpha);
	checkColor (ColorBuilder::parse (hex6, fallbackAlpha), r / 255.0f, g / 255.0f, b / 255.0f, fallbackAlpha);

	std::string hex8 = hex6;
	hex8 += hexDigit (a >> 4);
	hex8 += hexDigit (a & 0xF);
	CAPTURE (hex8, fallbackAlpha);
	checkColor (ColorBuilder::parse (hex8, fallbackAlpha), r / 255.0f, g / 255.0f, b / 255.0f, a / 255.0f);

	const int rn = nibbleDist (rng);
	const int gn = nibbleDist (rng);
	const int bn = nibbleDist (rng);
	const int an = nibbleDist (rng);
	const std::string hex3 { '#', hexDigit (rn), hexDigit (gn), hexDigit (bn) };
	CAPTURE (hex3, fallbackAlpha);
	checkColor (
	    ColorBuilder::parse (hex3, fallbackAlpha), (rn * 17) / 255.0f, (gn * 17) / 255.0f, (bn * 17) / 255.0f,
	    fallbackAlpha
	);

	const std::string hex4 = hex3 + hexDigit (an);
	CAPTURE (hex4, fallbackAlpha);
	checkColor (
	    ColorBuilder::parse (hex4, fallbackAlpha), (rn * 17) / 255.0f, (gn * 17) / 255.0f, (bn * 17) / 255.0f,
	    (an * 17) / 255.0f
	);
    }
}

TEST_CASE ("CSS hex strings with invalid length or non-hex characters are always rejected") {
    std::mt19937 rng (0xBAD0F00DU);
    constexpr char kHex[] = "0123456789abcdefABCDEF";
    constexpr char kNonHex[] = "ghijklmnopqrstuvwxyzGHIJKLMNOPQRSTUVWXYZ!@$%^&*()_-+=, /";
    std::uniform_int_distribution<size_t> hexIdx (0, sizeof (kHex) - 2);
    std::uniform_int_distribution<size_t> nonHexIdx (0, sizeof (kNonHex) - 2);

    for (const size_t badLen : { size_t { 0 }, size_t { 1 }, size_t { 2 }, size_t { 5 }, size_t { 7 }, size_t { 9 },
				 size_t { 12 } }) {
	for (int i = 0; i < 8; i++) {
	    std::string input = "#";
	    for (size_t k = 0; k < badLen; k++) {
		input += kHex[hexIdx (rng)];
	    }
	    CAPTURE (input);
	    REQUIRE_THROWS (ColorBuilder::parse (input));
	}
    }

    for (const size_t validLen : { size_t { 3 }, size_t { 4 }, size_t { 6 }, size_t { 8 } }) {
	std::uniform_int_distribution<size_t> posDist (0, validLen - 1);
	for (int i = 0; i < 16; i++) {
	    std::string input = "#";
	    for (size_t k = 0; k < validLen; k++) {
		input += kHex[hexIdx (rng)];
	    }
	    input[1 + posDist (rng)] = kNonHex[nonHexIdx (rng)];
	    CAPTURE (input);
	    REQUIRE_THROWS (ColorBuilder::parse (input));
	}
    }
}
