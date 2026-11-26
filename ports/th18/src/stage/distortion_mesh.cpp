#include "stage/distortion_mesh.h"
#include <algorithm>
#include <cstdlib>
#include "core/thread.h"
#include "numeric/crt_trig.h"
#include "numeric/d3dx_camera.h"
#include "platform/gfx.h"

namespace {
int active_meshes;
const void* sampled_scene;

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

// The port composites the native playfield into its scene before this pass.
// With no mesh the scene already contains the image the native pass copies.
ThreadStatus prepare_distortion(void*) {
    if (!active_meshes || !gfx_game_surfaces_prepared()) return THREAD_CONTINUE;
    anm_flush_batch();
    gfx_select_camera(3);
    gfx_set_render_state(GfxLighting, false);
    gfx_set_render_state(GfxCull, GfxCullNone);
    gfx_set_render_state(GfxDepthTest, false);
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
    const float scale = gfx_render_scale();
    const AnmScreenVertex area[] = {
        {32*scale,16*scale,0,1,0xff000000,0,0}, {416*scale,16*scale,0,1,0xff000000,0,0},
        {32*scale,464*scale,0,1,0xff000000,0,0}, {416*scale,464*scale,0,1,0xff000000,0,0}
    };
    gfx_draw_vertices(GfxTriangleStrip, 2, area, sizeof(AnmScreenVertex));
    sampled_scene = gfx_sample_scene(); // 455610: preserve RGB and make the sampled playfield opaque.
    return THREAD_CONTINUE;
}

ThreadStatus draw_distortion(void*) {
    if (!active_meshes || !gfx_game_surfaces_prepared()) return THREAD_CONTINUE;
    gfx_set_depth_write(false);
    gfx_select_camera(3);
    gfx_set_render_state(GfxAlphaTest, false);
    anm_draw_layer(35); // 455530: controllers and strips in actual ANM queue order.
    anm_flush_batch();
    gfx_set_render_state(GfxAlphaTest, true);
    return THREAD_CONTINUE;
}
}

void distortion_register_draw_tasks() {
    Thread* prepare = thread_create(prepare_distortion);
    prepare->flags |= 2;
    thread_set_priority(prepare, 0x0e);
    thread_enqueue_render(prepare);
    Thread* draw = thread_create(draw_distortion);
    draw->flags |= 2;
    thread_set_priority(draw, 0x0f);
    thread_enqueue_render(draw);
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
    ++active_meshes;
}

DistortionMesh::~DistortionMesh() {
    if (!rows) return;
    // 41be50: mark the controller first, then its independent strips.
    // A22 owns their buffers and returns the VM slots on the following pass.
    anm_vm_retire(controller);
    for (auto& strip : strips) anm_vm_retire(strip);
    --active_meshes;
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
    const auto& camera = gfx_screen_anm_camera(3);
    const float screen_w = 640 * gfx_render_scale(), screen_h = 480 * gfx_render_scale();
    for (int col = 0; col < columns - 1; ++col) {
        auto* strip = static_cast<AnmScreenVertex*>(strips[col]->draw_buffer);
        strips[col]->texture = sampled_scene;
        for (int row = 0; row < rows; ++row) {
            for (int side = 0; side < 2; ++side) {
                auto& out = strip[2 * row + side];
                out = vertices[(col + side) * rows + row];
                // Both the submitted vertex and @R's source texel belong to
                // the same native offscreen camera crop in the port scene.
                out.x = out.x * camera.scene_scale + camera.scene_x;
                out.y = out.y * camera.scene_scale + camera.scene_y;
                out.u = out.u * camera.scene_scale + camera.scene_x / screen_w;
                out.v = out.v * camera.scene_scale + camera.scene_y / screen_h;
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
