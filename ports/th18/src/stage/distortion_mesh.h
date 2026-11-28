#pragma once
#include <vector>
#include "presentation/anm.h"

// 42b1f0: ECL629 and STD15 share a hidden controller and sixteen queued strips.
struct DistortionMesh {
    explicit DistortionMesh(int row_count);
    ~DistortionMesh();

    void set_rectangle(float x, float y, float width, float height);
    void copy_strips();

    static constexpr int columns = 17;
    int rows = 0;
    std::vector<AnmScreenVertex> vertices;
    AnmVm* controller = nullptr;
    AnmVm* strips[columns - 1]{};
};

void distortion_displace(AnmScreenVertex& vertex, float direction[3], float weight,
                         float phase_x, float phase_y);
void distortion_register_draw_tasks();

void distortion_prepare_surfaces();
void distortion_update_composites();
void distortion_set_playfield_tint(uint32_t color);
