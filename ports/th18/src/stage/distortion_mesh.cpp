#include "stage/distortion_mesh.h"
#include <algorithm>
#include <cstdlib>
#include "core/thread.h"
#include "numeric/crt_trig.h"
#include "numeric/d3dx_camera.h"
#include "platform/gfx.h"

namespace {
AnmVm composites[4];

// 455d80: the first script 66 is a controller. Each subsequent VM owns
// the XYZRHW strip that render type 0x0c submits directly from its buffer.
void create_mesh_vm(AnmResource* resource, int points, AnmVm*& slot) {
    AnmVm* vm = anm_vm_alloc(resource);
    anm_vm_bind_script(vm, resource, 66);
    vm->flags3 |= 0x1000u;
    vm->draw_layer = 35;
    vm->rot_z = 0;
    anm_vm_update_self(vm);
    vm->node_flags = 0;
    anm_queue_add(vm);
    anm_manage_vm(vm, &slot);

    vm->draw_buffer_size = 2 * points * sizeof(AnmScreenVertex);
    vm->draw_buffer = std::malloc(vm->draw_buffer_size);
    if (points < 3) {
        vm->flags2 &= ~(0x1fu << 26);
    } else {
        vm->frame_counter = points;
        vm->flags2 = (vm->flags2 & ~(0x1fu << 26)) | (0x0cu << 26);
        auto* strip = static_cast<AnmScreenVertex*>(vm->draw_buffer);
        for (int i = 0; i < 2 * points; ++i) {
            strip[i].z = 0;
            strip[i].rhw = 1;
            strip[i].color = 0xffffffffu;
        }
    }
}

// 455610: complete the alpha of the first target's camera-3 crop.
ThreadStatus prepare_distortion(void*) {
    if (!gfx_game_surfaces_prepared()) return THREAD_CONTINUE;
    anm_flush_batch();
    gfx_set_render_state(GfxLighting, false);
    gfx_set_render_state(GfxCull, GfxCullNone);
    gfx_set_render_state(GfxDepthCompare, GfxAlways);
    gfx_set_render_state(GfxBlend, true);
    gfx_set_render_state(GfxAlphaTest, false);
    gfx_set_render_state(GfxBlendOperation, GfxBlendAdd);
    gfx_set_render_state(GfxSourceBlend, GfxBlendZero);
    gfx_set_render_state(GfxDestinationBlend, GfxBlendOne);
    gfx_set_render_state(GfxSeparateAlphaBlend, true);
    gfx_set_render_state(GfxSourceAlphaBlend, GfxBlendOne);
    gfx_set_render_state(GfxDestinationAlphaBlend, GfxBlendZero);
    gfx_set_render_state(GfxAlphaBlendOperation, GfxBlendAdd);
    gfx_set_texture(nullptr);
    gfx_set_texture_stage(GfxColorOperation, GfxSelectArgument2);
    gfx_set_texture_stage(GfxColorArgument2, GfxDiffuse);
    gfx_set_texture_stage(GfxAlphaOperation, GfxSelectArgument2);
    gfx_set_texture_stage(GfxAlphaArgument2, GfxDiffuse);
    gfx_set_vertex_format(GfxScreenPosition | GfxVertexColor | GfxTextureCoordinates);
    const auto& vp = gfx_screen_anm_camera(3).viewport;
    const float x = float(vp.X), y = float(vp.Y), r = float(vp.X + vp.Width), b = float(vp.Y + vp.Height);
    const AnmScreenVertex area[] = {
        {x,y,0,1,0xff000000,0,0}, {r,y,0,1,0xff000000,0,0},
        {x,b,0,1,0xff000000,0,0}, {r,b,0,1,0xff000000,0,0}
    };
    gfx_draw_vertices(GfxTriangleStrip, 2, area, sizeof(AnmScreenVertex));
    gfx_set_texture_stage(GfxAlphaOperation, GfxModulate);
    gfx_set_texture_stage(GfxColorOperation, GfxModulate);
    gfx_set_texture_stage(GfxColorArgument1, GfxTexture);
    gfx_set_texture_stage(GfxAlphaArgument1, GfxTexture);
    gfx_set_render_state(GfxAlphaTest, true);
    anm_reset_blend_cache();
    gfx_set_render_state(GfxSourceAlphaBlend, GfxSourceAlpha);
    gfx_set_render_state(GfxDestinationAlphaBlend, GfxBlendOne);
    gfx_set_render_state(GfxAlphaBlendOperation, GfxBlendAdd);
    gfx_set_layer_target(1);
    gfx_clear_area({int(x), int(y), int(r), int(b)}, GfxClearDepth, 0);
    return THREAD_CONTINUE;
}

ThreadStatus switch_target(void* ctx) {
    if (!gfx_game_surfaces_prepared()) return THREAD_CONTINUE;
    const auto index = int(reinterpret_cast<intptr_t>(ctx));
    gfx_set_layer_target(index);
    if (index < 0) {
        gfx_set_render_state(GfxScissor, false);
        gfx_clear_surface(GfxClearColor | GfxClearDepth, 0xff000000, 1);
    } else {
        const auto& vp = gfx_screen_anm_camera(index == 0 ? 3 : 1).main_viewport;
        gfx_clear_area({int(vp.X),int(vp.Y),int(vp.X+vp.Width),int(vp.Y+vp.Height)}, GfxClearDepth, 0);
    }
    return THREAD_CONTINUE;
}

ThreadStatus draw_composite(void* ctx) {
    if (!gfx_game_surfaces_prepared()) return THREAD_CONTINUE;
    const auto pass = int(reinterpret_cast<intptr_t>(ctx));
    if (pass < 3) gfx_set_depth_write(false);
    if (pass < 2) gfx_select_camera(3);
    gfx_set_render_state(GfxAlphaTest, false);
    anm_draw_vm(&composites[pass]);
    composites[pass].color = 0xffffffffu;
    if (pass == 0) anm_draw_layer(35);
    anm_flush_batch();
    gfx_set_render_state(GfxAlphaTest, true);
    return THREAD_CONTINUE;
}

// 455d40 ends B5c by flushing outstanding sprites and clearing both gameplay cameras.
ThreadStatus finish_frame(void*) {
    anm_flush_batch();
    gfx_set_camera_shake(3, 0, 0);
    gfx_set_camera_shake(1, 0, 0);
    return THREAD_CONTINUE;
}

void render_pass(int priority, ThreadStatus (*callback)(void*), intptr_t arg) {
    Thread* task = thread_create(callback);
    task->flags |= 2;
    thread_set_ctx(task, reinterpret_cast<void*>(arg));
    thread_set_priority(task, priority);
    thread_enqueue_render(task);
}
}

void distortion_prepare_surfaces() {
    auto* resource = anm_manager()->resources[0];
    if (!resource || !resource->segment_textures[2]) return;
    anm_resize_target_sprites(resource);
    const int size = int(gfx_render_scale()*2) - 2;
    for (int i = 0; i < 4; ++i) {
        static constexpr int scripts[] = {66, 72, 69, 75};
        anm_vm_bind_script(&composites[i], resource, scripts[i] + size);
        anm_vm_update_self(&composites[i]);
    }
    if (size == 1) composites[2].flags3 &= ~0x2000u;
}

void distortion_register_draw_tasks() {
    render_pass(0x0e, prepare_distortion, 0);
    render_pass(0x0f, draw_composite, 0);
    render_pass(0x19, switch_target, 0);
    render_pass(0x1a, draw_composite, 1);
    render_pass(0x2c, switch_target, 1);
    render_pass(0x2d, draw_composite, 2);
    render_pass(0x3a, switch_target, -1);
    render_pass(0x3b, draw_composite, 3);
    render_pass(0x5c, finish_frame, 0);
}

void distortion_update_composites() {
    for (auto& vm : composites)
        anm_vm_update_self(&vm);
}

void distortion_set_playfield_tint(uint32_t color) {
    // 45822e: B51 publishes the tint that 455b10 consumes and resets on its next draw.
    composites[2].color = color | 0xff000000u;
}

DistortionMesh::DistortionMesh(int row_count) {
    // 42b202: the owner still exists while the render target is unavailable.
    if (!gfx_game_surfaces_prepared()) return;
    rows = row_count;
    vertices.resize(columns * rows);
    auto* resource = anm_get(0, "text.anm");
    create_mesh_vm(resource, 2, controller);
    anm_set_tree_visible(controller, false);
    controller->callback_index = 4;
    controller->callback_object = this;
    for (auto& strip : strips) {
        create_mesh_vm(resource, rows, strip);
        strip->flags2 &= ~0x1e0u; // 42b3a7: normal alpha blend.
        strip->flags3 &= ~0x300000u;
    }
}

DistortionMesh::~DistortionMesh() {
    if (!rows) return;
    // 41be50: mark the controller first, then its independent strips.
    // A22 owns their buffers and returns the VM slots on the following pass.
    anm_vm_retire(controller);
    for (auto& strip : strips) anm_vm_retire(strip);
}

void DistortionMesh::set_rectangle(float x, float y, float width, float height) {
    if (!rows) return;
    const float screen_w = 640 * gfx_render_scale(), screen_h = 480 * gfx_render_scale();
    const float dx = width / (columns - 1), dy = height / (rows - 1);
    float px = screen_w * 0.5f + x;
    for (int col = 0; col < columns; ++col, px += dx) {
        float py = (screen_h - 448) * 0.5f + y;
        for (int row = 0; row < rows; ++row, py += dy) {
            vertices[col * rows + row] = {px, py, 0, 1, 0xffffffffu,
                std::max(0.f, px / screen_w), std::max(0.f, py / screen_h)};
        }
    }
    copy_strips(); // 42b52a also publishes the undeformed grid.
}

void DistortionMesh::copy_strips() {
    if (!rows) return;
    for (int col = 0; col < columns - 1; ++col) {
        auto* strip = static_cast<AnmScreenVertex*>(strips[col]->draw_buffer);
        for (int row = 0; row < rows; ++row) {
            for (int side = 0; side < 2; ++side) {
                auto& out = strip[2 * row + side];
                out = vertices[(col + side) * rows + row];
            }
        }
    }
}

void distortion_displace(AnmScreenVertex& vertex, float direction[3], float weight,
                         float phase_x, float phase_y) {
    th18math::vec3_normalize(direction, direction);
    const float distance = weight * 32.0f;
    vertex.x += crt_sin(phase_x) * weight * 8.0f + distance * direction[0];
    vertex.y += crt_sin(phase_y) * weight * 8.0f + distance * direction[1];
}
