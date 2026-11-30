#pragma once

#include "practice/practice.h"
#include <optional>
#include <string>
#include <string_view>

struct ReplayPractice {
    std::optional<PracticeSettings> run;
    bool hidden_koishi = false;
    std::optional<bool> border_xy;
};

ReplayPractice read_prac_param(std::string_view json, int player, int difficulty);
std::string write_prac_param(const ReplayPractice& practice);
