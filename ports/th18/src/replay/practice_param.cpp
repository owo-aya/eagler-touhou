#include "replay/practice_param.h"
#include <array>
#include <charconv>
#include <cstdint>

namespace {
// The early optional fix was not recorded. Only infer a rule for releases
// whose actual practice runs identify which behavior the recorder used.
std::optional<bool> legacy_border_xy(std::string_view version) {
    std::array<unsigned,4> parts{};
    for (size_t i=0;i<parts.size();++i) {
        const size_t dot=version.find('.');
        auto part=version.substr(0,dot);
        if (part.empty() || (dot==version.npos)!=(i+1==parts.size())) return {};
        const auto end=part.data()+part.size();
        const auto parsed=std::from_chars(part.data(),end,parts[i]);
        if (parsed.ec!=std::errc{} || parsed.ptr!=end) return {};
        if (dot!=version.npos) version.remove_prefix(dot+1);
    }
    if (parts<std::array<unsigned,4>{2,2,1,11}) return false;
    if (parts>=std::array<unsigned,4>{2,2,2,6} && parts<=std::array<unsigned,4>{2,3,1,1}) return true;
    return {};
}

struct Field {
    std::string_view name;
    int PracticeSettings::* member;
};
constexpr Field integers[] = {
    {"section", &PracticeSettings::section}, {"phase", &PracticeSettings::phase},
    {"life", &PracticeSettings::life}, {"life_fragment", &PracticeSettings::life_fragment},
    {"bomb", &PracticeSettings::bomb}, {"bomb_fragment", &PracticeSettings::bomb_fragment},
    {"power", &PracticeSettings::power}, {"funds", &PracticeSettings::funds},
    {"kozuchi", &PracticeSettings::kozuchi}, {"kaname", &PracticeSettings::kaname},
    {"moon", &PracticeSettings::moon}, {"mikoflash", &PracticeSettings::mikoflash},
    {"vampire", &PracticeSettings::vampire}, {"sun", &PracticeSettings::sun},
    {"lily_count", &PracticeSettings::lily_count}, {"lily_cycle", &PracticeSettings::lily_cycle},
    {"lily_cd", &PracticeSettings::lily_cd}, {"bassdrum", &PracticeSettings::bassdrum},
    {"psyco", &PracticeSettings::psyco}, {"cylinder", &PracticeSettings::cylinder},
    {"riceball", &PracticeSettings::riceball}, {"mukade", &PracticeSettings::mukade}
};

void trim(std::string_view& text) {
    const auto begin = text.find_first_not_of(" \t\r\n");
    text.remove_prefix(begin == text.npos ? text.size() : begin);
}
bool take(std::string_view& text, char c) {
    trim(text);
    if (text.empty() || text.front() != c) return false;
    text.remove_prefix(1);
    return true;
}

// TH18 practice metadata is a flat JSON object of strings, integers and booleans.
bool quoted(std::string_view& text, std::string_view& value) {
    if (!take(text, '"')) return false;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\\') { ++i; continue; }
        if (text[i] != '"') continue;
        value = text.substr(0, i);
        text.remove_prefix(i + 1);
        return true;
    }
    return false;
}
}

ReplayPractice read_prac_param(std::string_view text, int player, int difficulty) {
    if (!take(text, '{')) return {};
    PracticeSettings result{};
    result.player = player;
    result.difficulty = difficulty;
    result.life = result.bomb = result.power = 0;
    int mode = 0;
    bool th18 = false;
    std::string_view version;
    std::optional<bool> border_xy;
    while (!take(text, '}')) {
        std::string_view key;
        if (!quoted(text, key) || !take(text, ':')) return {};
        trim(text);
        if (text.empty()) return {};
        if (text.front() == '"') {
            std::string_view value;
            if (!quoted(text, value)) return {};
            if (key == "game") th18 = value == "th18";
            else if (key == "version") version = value;
        } else if (text.starts_with("true") || text.starts_with("false")) {
            const bool value = text.front() == 't';
            text.remove_prefix(value ? 4 : 5);
            if (key == "dlg") result.dlg = value;
            if (key == "hiddenKoishi") result.hiddenKoishi = value;
            if (key == "borderXY") border_xy = value;
        } else {
            int64_t value = 0;
            const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
            if (parsed.ec != std::errc{}) return {};
            text.remove_prefix(static_cast<size_t>(parsed.ptr - text.data()));
            if (key == "mode") mode = static_cast<int>(value);
            else if (key == "stage") result.stage = static_cast<int>(value) + 1;
            else if (key == "score") result.score_div10 = static_cast<uint32_t>(value / 10);
            else if (key == "dlg") result.dlg = value != 0;
            else if (key == "hiddenKoishi") result.hiddenKoishi = value != 0;
            else for (const auto& field : integers)
                if (field.name == key) result.*field.member = static_cast<int>(value);
        }
        trim(text);
        if (text.empty()) return {};
        if (text.front() != '}' && !take(text, ',')) return {};
    }
    if (!th18) return {};
    if (!border_xy.has_value() && (mode == 1 || (mode == 2 && result.phase != 0)))
        border_xy = legacy_border_xy(version);
    if (mode == 1) return {result, result.hiddenKoishi, border_xy};
    return {std::nullopt, mode == 0 && result.hiddenKoishi, border_xy};
}

std::string write_prac_param(const ReplayPractice& practice) {
    std::string text = R"({"version":"2.3.1.1","game":"th18","borderXY":)";
    text += practice.border_xy.value_or(false) ? "true" : "false";
    if (practice.hidden_koishi) text += R"(,"hiddenKoishi":true)";
    if (!practice.run) return text + R"(,"mode":0})";
    const auto& settings = *practice.run;
    text += R"(,"mode":1,"stage":)";
    text += std::to_string(settings.stage - 1);
    text += ",\"score\":" + std::to_string(uint64_t(settings.score_div10) * 10);
    for (const auto& field : integers) {
        text += ",\""; text += field.name; text += "\":";
        text += std::to_string(settings.*field.member);
    }
    if (settings.dlg) text += ",\"dlg\":true";
    text += '}';
    return text;
}
