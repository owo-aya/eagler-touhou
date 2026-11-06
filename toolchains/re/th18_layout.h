#pragma once
#include <cstdint>

constexpr uint32_t kCardRng = 0x4cf280;
constexpr uint32_t kRng = 0x4cf288;
constexpr uint32_t kStatus = 0x4cccdc;
constexpr uint32_t kInput = 0x4ca210;
constexpr uint32_t kBattleInput = 0x4ca428;
constexpr uint32_t kMenuPointer = 0x4cf43c;
constexpr uint32_t kTitleScenePointer = 0x4cf3f8;
constexpr uint32_t kSessionPointer = 0x4cf2e4;
constexpr uint32_t kReplayPointer = 0x4cf418;
constexpr uint32_t kCardManagerPointer = 0x4cf298;
constexpr uint32_t kConfigLoad = 0x4543a0;
constexpr uint32_t kUserPath = 0x568c61;
constexpr uint32_t kReplayStageCards = 0x462d20;
// Loader entry: MOV ECX,[4cf2e4]; JMP 4424e0. No resource lock is held here.
constexpr uint32_t kStageLoaderEntry = 0x4432b0;
constexpr uint32_t kTitleLoaderEntry = 0x464b80;
// 453460: after input sampling and before the state machine/callbacks.
constexpr uint32_t kResourcePollBegin = 0x45357e;
constexpr uint32_t kResourcePollEnd = 0x4535d4;
constexpr uint32_t kAudioRequests = 0x56d204;
constexpr uint32_t kSoundUpdate = 0x476d20;
constexpr uint32_t kAnmManagerPointer = 0x51f65c;
constexpr uint32_t kReplayStageStart = 0x462ea0;
// 417880 is also called for destruction with a null shop/replay manager.
// 4178d4 is reached only with both objects present, after clearing battle input
// and immediately before choosing the result record/restore branch.
constexpr uint32_t kReplayShopResult = 0x4178d4;
constexpr uint32_t kApp = 0x4ccdf0;
constexpr uint32_t kPlayerPointer = 0x4cf410;
constexpr uint32_t kEnemyManagerPointer = 0x4cf2d0;

constexpr uint32_t kStatusCurrentStage = kStatus;
constexpr uint32_t kStatusStartStage = kStatus + 4;
constexpr uint32_t kStatusPlayer = kStatus + 0x18;
constexpr uint32_t kStatusShot = kStatus + 0x1c;
constexpr uint32_t kStatusScore = kStatus + 0x20;
constexpr uint32_t kStatusDifficulty = kStatus + 0x24;
constexpr uint32_t kStatusMoney = kStatus + 0x58;
constexpr uint32_t kStatusPower = kStatus + 0x5c;
constexpr uint32_t kStatusLives = kStatus + 0x6c;

constexpr uint32_t kAppState = kApp + 0x7f4;
constexpr uint32_t kAppNextState = kApp + 0x7f8;

constexpr uint32_t kPlayerX = 0x620;
constexpr uint32_t kPlayerY = 0x624;
constexpr uint32_t kPlayerState = 0x476ac;

constexpr uint32_t kInputUpdate = 0x404e90;
constexpr uint32_t kSchedulerReturn = 0x4013ed;
