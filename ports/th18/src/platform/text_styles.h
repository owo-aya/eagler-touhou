#pragma once

struct TextFontStyle {
    int height, meiryo_height;
    bool mincho;
    int weight, meiryo_weight;
};

// 4704c0: height without/with Meiryo, Mincho face, weight without/with Meiryo.
constexpr TextFontStyle kTextFontStyles[] = {
    {32, 48, false, 400, 400},
    {32, 32, true,  600, 600},
    {15, 16, false, 700, 400},
    {15, 15, true,  700, 700},
    {40, 60, false, 400, 400},
    {40, 40, true,  600, 600},
    {15, 16, false, 700, 400},
    {15, 15, true,  700, 700},
    {28, 42, false, 400, 400},
    {24, 36, false, 400, 400},
    {64, 96, false, 400, 400},
    {64, 64, true,  600, 600},
};
