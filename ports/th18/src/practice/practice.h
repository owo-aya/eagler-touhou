#pragma once
#include <cstdint>

namespace ecl {
struct EclResource;
}

struct PracticeSettings {
    int stage = 1, section = 0, player = 0, difficulty = 1;
    int life = 7, life_fragment = 0, bomb = 7, bomb_fragment = 0;
    int power = 400, funds = 0;
    uint32_t score_div10 = 0;
    int phase = 0;
    bool dlg = false;
    int kozuchi = 0, kaname = 0, moon = 0, mikoflash = 0, vampire = 0, sun = 0;
    int lily_count = 0, lily_cycle = -1, lily_cd = 0, bassdrum = 0, psyco = 0, cylinder = 0, riceball = 0;
    int mukade = 0;
    bool hiddenKoishi = false;
};

const PracticeSettings* practice_settings();
void practice_set_enabled(bool on);
bool practice_enabled();
void practice_restore(const PracticeSettings& settings);
void practice_clear();
void practice_apply_ecl(ecl::EclResource& resource);
void practice_apply_resources();
bool practice_boss_music();
