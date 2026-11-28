#include "practice/practice.h"
#include "cards/card_manager.h"
#include "cards/card_passive.h"
#include "cards/card_profile.h"
#include "core/app.h"
#include "core/game_session.h"
#include "player/player.h"
#include "presentation/title.h"
#include "replay/replay.h"
#include "stage/ecl_format.h"
#include "stage/enemy.h"
#include <cstring>
#include <iterator>
#include <utility>
#if defined(__EMSCRIPTEN__) && TH18_THPRAC
#include <emscripten.h>
#endif

namespace {
PracticeSettings thPracParam;
bool active;
#if TH18_THPRAC
#ifdef __EMSCRIPTEN__
bool enabled;
#else
constexpr bool enabled = true;
#endif
struct SectionInfo {
    int stage, difficulties, last_phase;
    bool dialogue, boss_music;
};
#include "sections.inc"

bool valid(const PracticeSettings& p) {
    if (p.stage < 1 || p.stage > 7 || p.player < 0 || p.player > 3 || p.difficulty < 0 || p.difficulty > 4 ||
        ((p.stage == 7) != (p.difficulty == 4)) || p.life < 0 || p.life > 7 || p.bomb < 0 || p.bomb > 7 ||
        p.life_fragment < 0 || p.life_fragment > 2 || p.bomb_fragment < 0 || p.bomb_fragment > 2 || p.power < 100 ||
        p.power > 400 || p.funds < 0 || p.funds > 999990)
        return false;
    if (p.section == 0)
        return !p.dlg && p.phase == 0;
    if (p.section >= 10000) {
        const int chapter = p.section - 10000 - p.stage * 100;
        return chapter >= 1 && chapter <= chapters[p.stage - 1] && p.phase == 0 && !p.dlg;
    }
    if (p.section < 1 || p.section > int(std::size(sections)))
        return false;
    const auto& section = sections[p.section - 1];
    return p.stage == section.stage && (section.difficulties & (1 << p.difficulty)) && p.phase >= 0 &&
           p.phase <= section.last_phase && (!p.dlg || section.dialogue);
}

// ecl_resource_create has loaded the run's private stage, default, boss and midboss files.
class ECLHelper {
  public:
    explicit ECLHelper(ecl::EclResource& res) : files(res.files) { SetFile(0); }
    void SetFile(unsigned index) {
        file = static_cast<uint8_t*>(files[index]);
        offset = 0;
    }
    void SetPos(unsigned value) { offset = value; }
    unsigned GetPos() const { return offset; }
    template <typename T> ECLHelper& operator<<(T value) {
        std::memcpy(file + offset, &value, sizeof(value));
        offset += sizeof(value);
        return *this;
    }
    template <typename K, typename T> ECLHelper& operator<<(std::pair<K, T> entry) {
        SetPos(entry.first);
        return *this << entry.second;
    }

  private:
    void** files;
    uint8_t* file;
    unsigned offset;
};
using std::pair;
#include "section-patches.inc"
#endif
} // namespace

const PracticeSettings* practice_settings() {
    return active ? &thPracParam : nullptr;
}
void practice_clear() {
    active = false;
}
void practice_restore(const PracticeSettings& settings) {
#if TH18_THPRAC
    active = valid(settings);
    if (active)
        thPracParam = settings;
#endif
}
void practice_apply_ecl(ecl::EclResource& resource) {
#if TH18_THPRAC
    if (!active || thPracParam.stage != g_status.current_stage)
        return;
    ECLHelper file(resource);
    if (thPracParam.section >= 10000)
        THStageWarp(file, thPracParam.stage, thPracParam.section % 100);
    else if (thPracParam.section)
        THPatch(file, thPracParam.section);
#endif
}
bool practice_boss_music() {
#if TH18_THPRAC
    if (active && thPracParam.stage == g_status.current_stage && !thPracParam.dlg && thPracParam.section > 0 &&
        thPracParam.section < 10000)
        return sections[thPracParam.section - 1].boss_music;
#endif
    return false;
}
void practice_apply_resources() {
#if TH18_THPRAC
    if (!active || g_status.current_stage != thPracParam.stage)
        return;
    const auto& p = thPracParam;
    g_status.score = session().score = p.score_div10;
    g_status.lives = p.life;
    g_status.unk_070 = p.life_fragment;
    g_status.unk_07c = p.bomb;
    g_status.unk_080 = p.bomb_fragment;
    g_status.power = p.power;
    g_status.money = p.funds;
    std::memcpy(g_status.unk_054, &p.funds, sizeof(p.funds));
    if (p.hiddenKoishi)
        stage::g_enemy_manager->contact_disabled = 1;
    for (int i = 0; i < card_manager_card_count(); ++i) {
        auto* card = card_manager_card_at(i);
        int charge;
        switch (card_id(card)) {
        case Kozuchi:
            charge = p.kozuchi;
            break;
        case Kaname:
            charge = p.kaname;
            break;
        case Moon:
            charge = p.moon;
            break;
        case MikoFlash:
            charge = p.mikoflash;
            break;
        case Vampire:
            charge = p.vampire;
            break;
        case Sun:
            charge = p.sun;
            break;
        case Lily:
            card->extra_54 = p.lily_cycle == -1 ? 10000 - p.lily_count
                                                : p.lily_count + (p.lily_count >= 10 ? p.lily_cycle + 2 : 0);
            charge = p.lily_cd;
            break;
        case Bassdrum:
            charge = p.bassdrum;
            break;
        case Psyco:
            charge = p.psyco;
            break;
        case Cylinder:
            charge = p.cylinder;
            break;
        case Riceball:
            charge = p.riceball;
            break;
        case Mukade:
            card_passive_set_damage_events(p.mukade);
            continue;
        default:
            continue;
        }
        card->count_f = card->param_48 * (float(charge) / 10000.0f);
        card->count = static_cast<int>(card->count_f);
    }
#endif
}

#if defined(__EMSCRIPTEN__) && TH18_THPRAC
extern "C" EMSCRIPTEN_KEEPALIVE void th18_practice_enabled(int on) {
    enabled = on != 0;
}
extern "C" EMSCRIPTEN_KEEPALIVE int th18_practice_start(int stage, int section, int player, int difficulty,
                                                        int life, int life_fragment, int bomb, int bomb_fragment,
                                                        int power, int funds, unsigned score_div10, int phase,
                                                        int dialogue) {
    const PracticeSettings requested{stage,         section, player, difficulty,  life,  life_fragment, bomb,
                                     bomb_fragment, power,   funds,  score_div10, phase, dialogue != 0};
    AppContext* app = app_context();
    if (!enabled || !valid(requested) || app->state != 4 || app->next_state != 4)
        return 0;
    uint32_t menu, substate;
    title_compare_state(menu, substate);
    if ((menu != 1 && menu != 8) || substate != 2)
        return 0;
    replay_close();
    practice_restore(requested);
    // THPrac converts each displayed remaining cooldown to completed recharge.
    thPracParam.kozuchi = thPracParam.kaname = thPracParam.moon = thPracParam.mikoflash = 10000;
    thPracParam.vampire = thPracParam.sun = thPracParam.lily_cd = thPracParam.bassdrum = 10000;
    thPracParam.psyco = thPracParam.cylinder = thPracParam.riceball = 10000;
    thPracParam.lily_cycle = 0;
    app->practice_lives = 0;
    app->selected_player = g_status.player = player;
    g_status.shot = 0;
    app->difficulty = g_status.difficulty = difficulty;
    app->selected_spell = app->extra_ending_view = -1;
    app->start_stage = app->current_stage = g_status.start_stage = g_status.current_stage = stage;
    card_manager_restore_deck(2);
    app->initial_card_count = card_profile_deck_count(2);
    for (int i = 0; i < app->initial_card_count; ++i)
        app->initial_cards[i] = card_profile_deck_id(2, i);
    session().mode = GameMode::Practice;
    app_begin_stage_loading();
    app->next_state = 7;
    return 1;
}
#endif
