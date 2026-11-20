#include "anm.h"
#include "msg.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <vector>
#include <list>
#include <intrin.h>
#include <xmmintrin.h>

#include "dev/compare.h"
#include "../platform/gfx.h"
#include "../core/rng.h"
#include "../core/app.h"
#include "../core/thread.h"
#include "../projectiles/laser.h"
#include "../resources/dat.h"
#include "../storage/storage.h"
#include "../stage/stage.h"
#include "../stage/background.h"
#include "../stage/session.h"
#include "../stage/extra_effects.h"
#include "text.h"

// windows.h 的 min/max 宏会破坏 std::min 的显式实参。
#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

bool anm_vm_update_self(AnmVm* vm);

// ANM v8 运行时（原版 AnmManager / AnmVm）的 P1 实现。
// 已确认的原版地址见 anm.h；未确认/未实现的部分只在函数体里按 opcode 注释说明。
// 绘制走 platform/gfx.h 的 gfx_device()，本层不保存第二份设备指针。

namespace {

constexpr int kResourceSlots = 33;
CRITICAL_SECTION g_anm_lock;
bool g_anm_lock_enabled;
uint8_t g_anm_lock_depth;
AnmVm* g_independent_head;
AnmVm* g_independent_tail;

void unlink_child(AnmVm* vm) {
    if(vm->parent==nullptr)return;
    auto* parent=static_cast<AnmVm*>(vm->parent);
    if(vm->sibling_prev)vm->sibling_prev->sibling_next=vm->sibling_next;
    else parent->child_head=vm->sibling_next;
    if(vm->sibling_next)vm->sibling_next->sibling_prev=vm->sibling_prev;
    vm->sibling_prev=vm->sibling_next=nullptr;vm->parent=nullptr;vm->root=nullptr;
}
void unlink_independent(AnmVm* vm) {
    if(!vm->independently_managed)return;
    if(vm->independent_prev)vm->independent_prev->independent_next=vm->independent_next;
    else g_independent_head=vm->independent_next;
    if(vm->independent_next)vm->independent_next->independent_prev=vm->independent_prev;
    else g_independent_tail=vm->independent_prev;
    vm->independent_prev=vm->independent_next=nullptr;vm->independently_managed=0;
}

bool managed_vm(AnmVm* vm)
{
    while (vm->parent != nullptr) vm = static_cast<AnmVm*>(vm->parent);
    return vm->owner_slot != nullptr || vm->independently_managed;
}

void collect_managed_delete(AnmVm* vm, std::list<AnmVm*>& pending)
{
    // 488110先标记整个子树；所有节点都要等本pass遍历完才归还。
    while(vm->child_head)collect_managed_delete(vm->child_head,pending);
    if ((vm->flags3 & 0x180u) != 0x100u) pending.push_front(vm);
    vm->flags3 = (vm->flags3 & ~0x80u) | 0x100u;
    unlink_child(vm);
}

ThreadStatus update_managed(void* context)
{
    const bool second = context != nullptr;
    // 488220的Session门；488250第二队列不检查这一条件。
    if (!second && stage_session() != nullptr) {
        const uint32_t flags = stage_session_flags();
        if ((flags & 5u) != 0 && (flags & 2u) != 0) return THREAD_CONTINUE;
    }
    anm_lock();
    AnmManager* manager = anm_manager();
    std::list<AnmVm*> pending;
    AnmVm* vm = static_cast<AnmVm*>(second ? manager->queue_head2 : manager->queue_head);
    while (vm != nullptr) {
        AnmVm* next = static_cast<AnmVm*>(vm->node_next);
        if (managed_vm(vm)) {
            const uint32_t state = vm->flags3 & 0x180u;
            if (state == 0x80u) collect_managed_delete(vm, pending);
            else if (state == 0) {
                // 487f76/4880b6 consume this update's result, not persistent VM fields.
                if (anm_vm_update_self(vm))
                    collect_managed_delete(vm, pending);
            }
        }
        vm = next;
    }
    for (AnmVm* ended : pending) anm_vm_free(ended);
    anm_unlock();
    return THREAD_CONTINUE;
}

AnmManager* g_manager = nullptr;

AnmVmPoolSlot* pool_slot(AnmVm* vm)
{
    const auto first = reinterpret_cast<uintptr_t>(g_manager) + offsetof(AnmManager, vm_pool);
    const auto address = reinterpret_cast<uintptr_t>(vm);
    if (address < first || address >= first + sizeof(g_manager->vm_pool)) return nullptr;
    return &g_manager->vm_pool[(address - first) / sizeof(AnmVmPoolSlot)];
}

void unlink_queued_vm(AnmVm* vm)
{
    AnmManager* manager = anm_manager();
    auto* previous = static_cast<AnmVm*>(vm->node_prev);
    auto* next = static_cast<AnmVm*>(vm->node_next);
    // 4885d0 tests the node itself against each queue's endpoints.
    if (manager->queue_head == vm) manager->queue_head = next;
    if (manager->queue_head2 == vm) manager->queue_head2 = next;
    if (manager->queue_tail == vm) manager->queue_tail = previous;
    if (manager->queue_tail2 == vm) manager->queue_tail2 = previous;
    if (previous != nullptr) previous->node_next = next;
    if (next != nullptr) next->node_prev = previous;
    vm->node_next = vm->node_prev = nullptr;
}

int g_last_blend = -1;
int g_last_filter = -1;
uint8_t g_last_address_u = 0,g_last_address_v = 0;
float g_screen_w = 1280.0f;
float g_screen_h = 960.0f;

struct ScreenVertex {float x,y,z,rhw;uint32_t color;float u,v;};
// 570520: persistent scratch, including rejected quads. 47feb0 does not replace XYZ.
ScreenVertex g_screen_sprite[4] = {{0,0,0,1,0,0,0},{0,0,0,1,0,1,0},
                                  {0,0,0,1,0,0,1},{0,0,0,1,0,1,1}};
struct SpriteBatch {
    bool active=false;
    bool depth=false;
    const void* texture=nullptr;
    uint32_t blend=0,sampling=0;
    std::vector<ScreenVertex> vertices;
    size_t first_vertex=0; // 3820e74; vertices.size() is 3820e70.
} g_sprite_batch;

void flush_sprite_batch() {
    auto& batch=g_sprite_batch;
    const size_t count=batch.vertices.size()-batch.first_vertex;
    if(count==0)return;
    auto* dev=gfx_device();
    // 47e730 consumes only this batch; 47e6e0 resets the frame's write cursor.
    dev->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_MODULATE);
    dev->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_MODULATE);
    dev->SetTextureStageState(0,D3DTSS_COLORARG0,0);
    dev->SetTextureStageState(0,D3DTSS_ALPHAARG0,0);
    dev->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE|D3DFVF_TEX1);
    dev->DrawPrimitiveUP(D3DPT_TRIANGLELIST,UINT(count/3),batch.vertices.data()+batch.first_vertex,sizeof(ScreenVertex));
    batch.first_vertex=batch.vertices.size();
}

void append_sprite(AnmVm* vm,const ScreenVertex* vertices,bool depth=false) {
    auto& batch=g_sprite_batch;
    auto* dev=gfx_device();
    const uint32_t blend=(vm->flags2>>5)&15,sampling=vm->flags3&0x200fu;
    // 47dce0/47d910: submit before changing the state of pending vertices.
    if(batch.texture!=vm->texture || batch.blend!=blend || batch.sampling!=sampling || batch.depth!=depth)
        flush_sprite_batch();
    if(batch.first_vertex==batch.vertices.size()) {
        // 47e182 binds before 47d910 applies VM state. The device retains
        // this texture while its resource owner can release its own reference.
        dev->SetTexture(0,static_cast<IDirect3DTexture9*>(const_cast<void*>(vm->texture)));
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE,TRUE);
        dev->SetRenderState(D3DRS_LIGHTING,FALSE);
        dev->SetRenderState(D3DRS_ZENABLE,depth?TRUE:FALSE);
        // 47e800 inherits Fog/ZWRITE; their App setters flush before a change.
        dev->SetRenderState(D3DRS_CULLMODE,D3DCULL_NONE);
        // Raw passes can replace the separate-alpha state between batches.
        dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE,TRUE);
        dev->SetRenderState(D3DRS_SRCBLENDALPHA,D3DBLEND_ONE);
        dev->SetRenderState(D3DRS_DESTBLENDALPHA,D3DBLEND_ZERO);
        dev->SetRenderState(D3DRS_BLENDOPALPHA,D3DBLENDOP_ADD);
        anm_apply_blend(vm);
        dev->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE);
        dev->SetTextureStageState(0,D3DTSS_COLORARG2,D3DTA_DIFFUSE);
        dev->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE);
        dev->SetTextureStageState(0,D3DTSS_ALPHAARG2,D3DTA_DIFFUSE);
    }
    batch.texture=vm->texture;batch.blend=blend;batch.sampling=sampling;batch.depth=depth;
    // 47e810: a full frame arena rejects the append; flushing does not rewind it.
    if((batch.vertices.size()+6)*sizeof(ScreenVertex)>=0x700000)return;
    for(int index:{0,1,2,1,2,3})batch.vertices.push_back(vertices[index]);
}

ThreadStatus draw_managed(void* context)
{
    const int pass = static_cast<int>(reinterpret_cast<intptr_t>(context));
    const int layer = pass & 255;
    if ((layer == 0 || layer == 2) && stage_background_has_render_camera()) {
        stage_background_render_anm(layer);
        return THREAD_CONTINUE;
    }
    if (pass & 0x100) {
        if (layer == 37) {gfx_select_camera(2);gfx_set_depth_write(false);}
        if (layer == 41) gfx_select_camera(2, true);
    } else {
        if (layer == 3) {gfx_select_camera(3);gfx_set_fog(false);}
        if (layer == 20 || layer == 23) {gfx_select_camera(1);gfx_set_depth_write(false);}
        if (layer == 24) {gfx_select_camera(2);gfx_set_depth_write(false);}
        if (layer == 28 || layer == 29) gfx_select_camera(2, true);
    }
    anm_draw_layer(layer);
    if (layer == 28 || layer == 29 || (layer == 41 && (pass & 0x100)))
        gfx_select_camera(2);
    return THREAD_CONTINUE;
}

// ANM 的随机变量使用 DAT_004cf280，和游戏弹幕的 DAT_004cf288 分开。
uint32_t anm_random_u32()
{
    compare_visual_rng(1, uint32_t(uintptr_t(_ReturnAddress())), 32);
    Rng& random = card_rng();
    const uint32_t a = ((random.state ^ 0x9630u) + 0x9aadu) & 0xffffu;
    const uint32_t b = ((((a >> 14) + a * 4) ^ 0x9630u) + 0x9aadu) & 0xffffu;
    random.state = static_cast<uint16_t>(((b >> 14) + b * 4) & 0xffffu);
    random.counter += 2;
    return (a << 16) | b;
}

float anm_random01()
{
    compare_visual_rng_float(uint32_t(uintptr_t(_ReturnAddress())));
    // 4027d0/402810 execute WAIT/FNINIT before floating RNG reads.
    // Integer random expressions keep the inherited x87 environment.
    __asm finit
    return static_cast<float>(anm_random_u32()) * 2.3283064e-10f;
}

// 4097d0 returns the accumulated angles before wrapping this VM's own angles.
const float* total_rotation(AnmVm* vm)
{
    std::memcpy(vm->combined_rotation, &vm->rot_a, sizeof(vm->combined_rotation));
    if (vm->root != nullptr && (vm->flags3 & 0x40000u) == 0) {
        const float* root_rotation = total_rotation(vm->root);
        for (int axis = 0; axis < 3; ++axis) {
            vm->combined_rotation[axis] += root_rotation[axis];
            float& angle = (&vm->rot_a)[axis];
            int wraps = 0;
            while (angle > 3.1415927410125732f) {
                angle -= 6.2831854820251465f;
                if (wraps++ >= 0x21) break;
            }
            while (angle < -3.1415927410125732f) {
                angle += 6.2831854820251465f;
                if (wraps++ >= 0x21) break;
            }
        }
    }
    return vm->combined_rotation;
}

void scene_position(const AnmVm* vm, float* out);

// 4063d0: scale the local position, then inherit +5bc or add the origin.
// Gameplay coordinates stay relative to the playfield until this conversion
// to the port's 640x480 scene. +5c0 is the separate direct-parent scale link.
void transform_scene_position(const AnmVm* vm, float* out)
{
    const uint32_t mode = (vm->flags3 >> 22) & 7;
    const uint32_t type = (vm->flags2 >> 26) & 31;
    const bool background_3d = (type == 8 || type == 0xf) && gfx_anm_camera().background;
    // 4063d0: modes 1/3 scale positions, 2/4 scale by S/2, and mode 0
    // already contains native pixels. Keep this helper's result in 640 space.
    const float factor = (mode == 2 || mode == 4) ? 0.5f :
        (mode == 0 && !background_3d ? 1.0f / gfx_render_scale() : 1.0f);
    for (int axis = 0; axis < 3; ++axis) out[axis] *= factor;
    if (vm->root != nullptr && (vm->flags3 & 0x40000u) == 0) {
        if (vm->flags3 & 0x2000000u) {
            const float c = std::cos(vm->root->rot_z), s = std::sin(vm->root->rot_z);
            const float x = out[0], y = out[1];
            out[0] = x * c - y * s;
            out[1] = y * c + x * s;
        }
        float root_position[3];
        scene_position(vm->root, root_position);
        for (int axis = 0; axis < 3; ++axis) out[axis] += root_position[axis];
    } else if ((vm->flags3 & 0x300000u) != 0) {
        out[0] += 224.0f;
        out[1] += 16.0f;
    }
}

// 4065a0: +30 is script motion, +5f0 is the caller's world position,
// and +4e4 is the offset supplied by 504/505/506.
void scene_position(const AnmVm* vm, float* out)
{
    const float* offset = reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(vm) + 0x4e4);
    out[0] = vm->pos_x + vm->extra_x + offset[0];
    out[1] = vm->pos_y + vm->extra_y + offset[1];
    out[2] = vm->pos_z + vm->extra_z + offset[2];
    transform_scene_position(vm, out);
}

float* float_variable(AnmVm* vm, float* argument)
{
    const int id = static_cast<int>(*argument);
    uint8_t* raw = reinterpret_cast<uint8_t*>(vm);
    switch (id)
    {
    case 10004: return reinterpret_cast<float*>(raw + 0x4b4);
    case 10005: return reinterpret_cast<float*>(raw + 0x4b8);
    case 10006: return reinterpret_cast<float*>(raw + 0x4bc);
    case 10007: return reinterpret_cast<float*>(raw + 0x4c0);
    case 10013: return &vm->pos_x; // 0x477fdd
    case 10014: return &vm->pos_y; // 0x477fe6
    case 10015: return &vm->pos_z;
    case 10023: return &vm->rot_a;
    case 10024: return &vm->rot_b;
    case 10025: return &vm->rot_z;
    case 10027: return reinterpret_cast<float*>(raw + 0x4d8);
    case 10028: return reinterpret_cast<float*>(raw + 0x4dc);
    case 10033: return reinterpret_cast<float*>(raw + 0x4c4);
    case 10034: return reinterpret_cast<float*>(raw + 0x4c8);
    case 10035: return reinterpret_cast<float*>(raw + 0x4cc);
    default: return argument;
    }
}

float float_argument(AnmVm* vm, const uint8_t* payload, uint16_t mask, int index)
{
    float value = *reinterpret_cast<const float*>(payload + index * 4);
    if ((mask & (1u << index)) == 0)
        return value;
    const int id = static_cast<int>(value);
    const uint8_t* raw = reinterpret_cast<const uint8_t*>(vm);
    if (id >= 10000 && id <= 10003)
        return static_cast<float>(*reinterpret_cast<const int32_t*>(raw + 0x4a4 + (id - 10000) * 4));
    if (id == 10008 || id == 10009)
        return static_cast<float>(*reinterpret_cast<const int32_t*>(raw + 0x4d0 + (id - 10008) * 4));
    if (id == 10010)
        return (anm_random01() * 2.0f - 1.0f) * *reinterpret_cast<const float*>(raw + 0x4dc);
    if (id == 10011)
        return anm_random01() * *reinterpret_cast<const float*>(raw + 0x4d8);
    if (id == 10012)
        return (anm_random01() * 2.0f - 1.0f) * *reinterpret_cast<const float*>(raw + 0x4d8);
    if (id == 10022) return static_cast<float>(anm_random_u32());
    if (id >= 10016 && id <= 10021) return stage_background_anm_value(id);
    if (id == 10026) return total_rotation(vm)[2];
    if (id == 10029) return static_cast<float>(*reinterpret_cast<const int32_t*>(raw + 0x4e0));
    // 477ea0: gameplay-RNG variants used by pl01 missile / Master Spark particles.
    if (id == 10030) return rng_float_pm1() * *reinterpret_cast<const float*>(raw + 0x4dc);
    if (id == 10031) return rng_float01() * *reinterpret_cast<const float*>(raw + 0x4d8);
    if (id == 10032) return rng_float_pm1() * *reinterpret_cast<const float*>(raw + 0x4d8);
    return *float_variable(vm, &value);
}

// 47d470/47d890 keep both trig results in x87 until multiplying the radius.
void polar_position(float angle,float radius,float* x,float* y)
{
    __asm {
        fld angle
        fsincos
        fmul radius
        mov eax,x
        fstp dword ptr [eax]
        fmul radius
        mov eax,y
        fstp dword ptr [eax]
    }
}

struct WorldStripVertex {float x,y,z;uint32_t color;float u,v;};

// 47bef0 case18/19: generate local cylinder/ring vertices after interpolation.
void update_world_strip(AnmVm* vm) {
    const uint32_t type=(vm->flags2>>26)&31;
    if(type!=0x18 && type!=0x19)return;
    const auto* raw=reinterpret_cast<const uint8_t*>(vm);
    const auto* f=reinterpret_cast<const float*>(raw+0x4b4);
    const int points=int32_t(vm->frame_counter);
    const int repeat=*reinterpret_cast<const int32_t*>(raw+0x4a8);
    const auto wrap=[](float angle) {
        int wraps=0;
        while(angle>3.1415927410125732f){angle-=6.2831854820251465f;if(wraps++>=0x21)break;}
        while(angle< -3.1415927410125732f){angle+=6.2831854820251465f;if(wraps++>=0x21)break;}
        return angle;
    };
    float angle=wrap(f[3]-f[0]*0.5f);
    const float angle_step=f[0]/float(points-1);
    const float v_step=float(repeat)/float(points-1);
    float height=f[1]*0.5f,first_radius=f[2],second_radius=f[2];
    if(type==0x19) {
        first_radius-=height;second_radius+=height;height=0;
    }
    const uint32_t color=(vm->flags2&0xe0000u)?vm->color_alt:vm->color;
    auto* vertices=static_cast<WorldStripVertex*>(vm->draw_buffer);
    float v=0;
    for(int i=0;i<points;++i) {
        float x,z;polar_position(angle,first_radius,&x,&z);
        vertices[0]={x,height,z,color,vm->uv[0][0]+vm->uv_offset_u,v+vm->uv_offset_v};
        polar_position(angle,second_radius,&x,&z);
        vertices[1]={x,-height,z,color,vm->uv[1][0]+vm->uv_offset_u,v+vm->uv_offset_v};
        v+=v_step;angle=wrap(angle+angle_step);vertices+=2;
    }
}

// TH 像素格式（anm_file.h PixelFormat）→ D3D9 格式 + 每像素字节数。
// 原版用表 DAT_004b4944（D3DFORMAT）与 DAT_004b4920（bpp）。
struct TextureFormat {
    D3DFORMAT d3d;
    uint32_t bytes;
};

const TextureFormat kFormats[8] = {
    {D3DFMT_UNKNOWN, 0},      // 0
    {D3DFMT_A8R8G8B8, 4},     // 1 BGRA8888
    {D3DFMT_UNKNOWN, 0},      // 2
    {D3DFMT_R5G6B5, 2},       // 3 RGB565
    {D3DFMT_UNKNOWN, 0},      // 4
    {D3DFMT_A4R4G4B4, 2},     // 5 ARGB4444
    {D3DFMT_UNKNOWN, 0},      // 6
    {D3DFMT_L8, 1},           // 7 GRAY8
};

struct SpriteVertex {
    float x, y, z;
    uint32_t color;
    float u, v;
};

constexpr uint32_t kFvfSprite = D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1;

void set_matrix(IDirect3DDevice9* dev, D3DTRANSFORMSTATETYPE state, const D3DMATRIX& m)
{
    dev->SetTransform(state, &m);
}

// 正交投影：像素坐标 (0,0) 左上，(g_screen_w, g_screen_h) 右下。
void setup_projection(IDirect3DDevice9* dev)
{
    D3DMATRIX proj;
    std::memset(&proj, 0, sizeof(proj));
    proj._11 = 2.0f / g_screen_w;
    proj._22 = -2.0f / g_screen_h;
    proj._33 = 1.0f;
    proj._41 = -1.0f;
    proj._42 = 1.0f;
    proj._44 = 1.0f;
    set_matrix(dev, D3DTS_PROJECTION, proj);

    D3DMATRIX view;
    std::memset(&view, 0, sizeof(view));
    view._11 = view._22 = view._33 = view._44 = 1.0f;
    set_matrix(dev, D3DTS_VIEW, view);
}

void fill_transparent_rgb(IDirect3DTexture9* texture)
{
    IDirect3DSurface9* surface;
    texture->GetSurfaceLevel(0, &surface);
    D3DSURFACE_DESC description;
    surface->GetDesc(&description);
    D3DLOCKED_RECT locked;
    surface->LockRect(&locked, nullptr, 0);
    // 4858e0: only alpha-bearing neighbours contribute, in-place, left/right/up/down.
    if (description.Format == D3DFMT_A8R8G8B8 || description.Format == D3DFMT_UNKNOWN)
    for (UINT y = 0; y < description.Height; ++y) {
        auto* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(locked.pBits) + y * locked.Pitch);
        for (UINT x = 0; x < description.Width; ++x) {
            if (row[x] >> 24) continue;
            uint32_t red = 0, green = 0, blue = 0, count = 0;
            const auto accumulate = [&](uint32_t color) {
                if (color >> 24) {
                    red += (color >> 16) & 255;
                    green += (color >> 8) & 255;
                    blue += color & 255;
                    ++count;
                }
            };
            if (x != 0) accumulate(row[x - 1]);
            if (x + 1 < description.Width) accumulate(row[x + 1]);
            if (y != 0) accumulate(*reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(row + x) - locked.Pitch));
            if (y + 1 < description.Height) accumulate(*reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(row + x) + locked.Pitch));
            if (count > 1) { red /= count; green /= count; blue /= count; }
            row[x] = (red << 16) | (green << 8) | blue;
        }
    }
    if (description.Format == D3DFMT_A1R5G5B5 || description.Format == D3DFMT_A4R4G4B4 ||
        description.Format == D3DFMT_A8R3G3B2) {
        const uint32_t alpha_mask = description.Format == D3DFMT_A1R5G5B5 ? 0x8000 :
            description.Format == D3DFMT_A4R4G4B4 ? 0xf000 : 0xff00;
        const int red_shift = description.Format == D3DFMT_A1R5G5B5 ? 10 :
            description.Format == D3DFMT_A4R4G4B4 ? 8 : 5;
        const int green_shift = description.Format == D3DFMT_A1R5G5B5 ? 5 :
            description.Format == D3DFMT_A4R4G4B4 ? 4 : 2;
        const uint32_t channel_mask = description.Format == D3DFMT_A1R5G5B5 ? 31 :
            description.Format == D3DFMT_A4R4G4B4 ? 15 : 7;
        const uint32_t blue_mask = description.Format == D3DFMT_A8R3G3B2 ? 3 : channel_mask;
        for (UINT y = 0; y < description.Height; ++y) {
            auto* row = reinterpret_cast<uint16_t*>(static_cast<uint8_t*>(locked.pBits) + y * locked.Pitch);
            for (UINT x = 0; x < description.Width; ++x) {
                if (row[x] & alpha_mask) continue;
                uint32_t red = 0, green = 0, blue = 0, count = 0;
                const auto accumulate = [&](uint16_t color) {
                    if (color & alpha_mask) {
                        red += (color >> red_shift) & channel_mask;
                        green += (color >> green_shift) & channel_mask;
                        blue += color & blue_mask;
                        ++count;
                    }
                };
                if (x != 0) accumulate(row[x - 1]);
                if (x + 1 < description.Width) accumulate(row[x + 1]);
                if (y != 0) accumulate(*reinterpret_cast<uint16_t*>(reinterpret_cast<uint8_t*>(row + x) - locked.Pitch));
                if (y + 1 < description.Height) accumulate(*reinterpret_cast<uint16_t*>(reinterpret_cast<uint8_t*>(row + x) + locked.Pitch));
                if (count > 1) { red /= count; green /= count; blue /= count; }
                row[x] = static_cast<uint16_t>((row[x] & alpha_mask) |
                    (red << red_shift) | (green << green_shift) | blue);
            }
        }
    }
    surface->UnlockRect();
    surface->Release();
}

// sub_486bc0：单段贴图上传。原版走 D3DXCreateTexture + D3DXLoadSurfaceFromMemory，
// 字节流布局相同（thtx 头 +0x10 起像素数据，行跨度 = w * bpp）。
int32_t upload_segment(AnmResource* res, uint32_t index)
{
    const AnmSegment& segment = res->segments[index];
    const AnmHeader* header = segment.header;
    const TextureFormat& format = kFormats[header->format];

    if (header->has_data == 0 && segment.name[0] != '@') {
        using CreateTextureImage = HRESULT(WINAPI*)(IDirect3DDevice9*, const void*, UINT,
            UINT, UINT, UINT, DWORD, D3DFORMAT, D3DPOOL, DWORD, DWORD, D3DCOLOR,
            void*, PALETTEENTRY*, IDirect3DTexture9**);
        using LoadSurface = HRESULT(WINAPI*)(IDirect3DSurface9*, const PALETTEENTRY*,
            const RECT*, IDirect3DSurface9*, const PALETTEENTRY*, const RECT*, DWORD, D3DCOLOR);
        const HMODULE library = GetModuleHandleA("d3dx9_43.dll");
        const auto create = reinterpret_cast<CreateTextureImage>(GetProcAddress(
            library, "D3DXCreateTextureFromFileInMemoryEx"));
        const auto copy = reinterpret_cast<LoadSurface>(GetProcAddress(
            library, "D3DXLoadSurfaceFromSurface"));
        IDirect3DTexture9* source;
        const HRESULT created=create(gfx_device(), segment.external_data, static_cast<UINT>(segment.external_size), 0, 0, 0, 0, format.d3d,
            D3DPOOL_MANAGED, 1, 0xffffffffu, 0, nullptr, nullptr, &source);
        if(created!=D3D_OK) {storage_log("anm: image upload failed %s",segment.name);return -1;} // 486196 -> 486c06.
        fill_transparent_rgb(source);
        D3DSURFACE_DESC description;
        source->GetLevelDesc(0, &description);
        UINT width = header->width, height = header->height;
        const bool low_res = header->low_res_scale != 0 && gfx_render_scale() < 2.0f;
        if (low_res) {
            width = static_cast<UINT>(width * gfx_render_scale() * 0.5f);
            height = static_cast<UINT>(height * gfx_render_scale() * 0.5f);
        }
        IDirect3DTexture9* texture = source;
        if (description.Width != header->width || description.Height != header->height || low_res) {
            gfx_device()->CreateTexture(width, height, 0, 0, format.d3d,
                D3DPOOL_MANAGED, &texture, nullptr);
            IDirect3DSurface9* input;
            IDirect3DSurface9* output;
            source->GetSurfaceLevel(0, &input);
            texture->GetSurfaceLevel(0, &output);
            const LONG x = static_cast<int16_t>(header->x), y = static_cast<int16_t>(header->y);
            const RECT source_rect{x, y,
                std::min<LONG>(description.Width, x + header->width),
                std::min<LONG>(description.Height, y + header->height)};
            copy(output, nullptr, nullptr, input, nullptr, &source_rect, low_res ? 0x30004 : 1, 0);
            input->Release();
            output->Release();
            source->Release();
        }
        fill_transparent_rgb(texture);
        res->segment_textures[index] = texture;
        return 0;
    }

    IDirect3DTexture9* texture = nullptr;
    const HRESULT created=gfx_device()->CreateTexture(header->width, header->height, 1, 0, format.d3d,
                                D3DPOOL_MANAGED, &texture, nullptr);
    // 48648e propagates THTX creation failure; the @ empty-texture branch
    // at 486cc5 does not inspect HRESULT.
    if(header->has_data!=0 && created!=D3D_OK) {storage_log("anm: texture upload failed %s",segment.name);return -1;}

    const AnmThxHeader* thx = reinterpret_cast<const AnmThxHeader*>(segment.thtx);
    D3DLOCKED_RECT locked;
    texture->LockRect(0, &locked, nullptr, 0);
    // THTX 的 width/height 可以小于段声明尺寸（ascii.anm 的 512x288 数据放进 512x512 贴图），
    // 只拷 THTX 覆盖的行，剩余行清零。
    const uint32_t row_bytes = thx != nullptr ? thx->width * format.bytes : 0;
    const uint8_t* src = thx != nullptr ? thx->data : nullptr;
    for (uint32_t y = 0; y < header->height; ++y) {
        uint8_t* dst = static_cast<uint8_t*>(locked.pBits) + static_cast<size_t>(y) * locked.Pitch;
        if (thx != nullptr && y < thx->height) {
            std::memcpy(dst, src + static_cast<size_t>(y) * row_bytes, row_bytes);
        } else {
            std::memset(dst, 0, static_cast<size_t>(header->width) * format.bytes);
        }
    }
    texture->UnlockRect(0);
    res->segment_textures[index] = texture;
    return 0;
}

void build_segment_sprites(AnmResource* res, uint32_t index)
{
    const AnmSegment& segment = res->segments[index];
    D3DSURFACE_DESC description;
    static_cast<IDirect3DTexture9*>(res->segment_textures[index])->GetLevelDesc(0, &description);
    uint32_t first = 0;
    for (uint32_t i = 0; i < index; ++i)
        first += res->segments[i].header->sprites;
    const float texture_width = static_cast<float>(description.Width);
    const float texture_height = static_cast<float>(description.Height);
    const float scale_x = texture_width / segment.header->width;
    const float scale_y = texture_height / segment.header->height;
    for (uint32_t i = 0; i < segment.header->sprites; ++i) {
        const AnmSpriteDef& def = *segment.sprite(i);
        AnmSpriteEntry& sprite = res->sprites[first + i];
        sprite.resource_index = res->index;
        sprite.segment_index = index;
        sprite.texture_key = (res->index << 8) | index;
        sprite.x0 = def.x * scale_x;
        sprite.y0 = def.y * scale_y;
        sprite.x1 = (def.x + def.w) * scale_x;
        sprite.y1 = (def.y + def.h) * scale_y;
        sprite.texture_height = texture_height;
        sprite.texture_width = texture_width;
        sprite.u0 = sprite.x0 / texture_width;
        sprite.v0 = sprite.y0 / texture_height;
        sprite.u1 = sprite.x1 / texture_width;
        sprite.v1 = sprite.y1 / texture_height;
        sprite.width = (sprite.x1 - sprite.x0) / scale_x;
        sprite.height = (sprite.y1 - sprite.y0) / scale_y;
        sprite.texture_scale_x = scale_x;
        sprite.texture_scale_y = scale_y;
    }
}

// 指令流表和 sprite 表是两张独立的表。op300 可以引用任意段里的 sprite，
// 并不要求它与当前脚本同号或同段（标题脚本 36 使用无脚本段里的 sprite 4）。
void build_scripts(AnmResource* res)
{
    uint32_t entry = 0;
    for (uint32_t seg_index = 0; seg_index < res->segment_count; ++seg_index)
    {
        const AnmSegment& segment = res->segments[seg_index];
        const AnmHeader* header = segment.header;
        for (uint32_t s = 0; s < header->scripts; ++s)
        {
            AnmScriptEntry& script = res->scripts[entry++];
            const AnmScriptOffset& offset = segment.script_offsets[s];
            script.id = offset.id;
            script.stream = segment.base + offset.offset;
            script.segment_index = seg_index;
        }
    }
}

AnmResource* load_resource(int index, const char* name)
{
    storage_log("anm: load %s idx=%d", name, index);
    AnmManager* manager = anm_manager();
    storage_log("anm: manager ok");
    AnmResource* res = static_cast<AnmResource*>(calloc(1, sizeof(AnmResource)));
    res->index = static_cast<uint32_t>(index);
    std::strcpy(reinterpret_cast<char*>(res->name), name);
    storage_log("anm: res ok name_off=%d", static_cast<int>(offsetof(AnmResource, name)));
    manager->resources[index] = res;

    if (anm_load_file(res, name) != 0) {
        std::free(res); // 4867e0 leaves the published slot unchanged on CPU-load failure.
        return nullptr;
    }
    storage_log("anm: load_file ok segs=%u sprites=%u scripts=%u", res->segment_count,
                res->sprite_count, res->script_count);
    return res;
}

void initialize_templates(AnmResource* res) {
    // 486920: each script has a template advanced through frame -1 once.
    // 407420 copies that state, including its interpolation blocks, on every bind.
    for (uint32_t i = 0; i < res->script_count; ++i) {
        AnmVm* vm = anm_vm_at(res, res->scripts[i].id);
        anm_vm_reset(vm);
        vm->anm_index = vm->anm_table_index = static_cast<int32_t>(res->index);
        vm->script = &res->scripts[i];
        vm->script_index = vm->sprite_index = res->scripts[i].id;
        vm->script_cursor = 0;
        vm->flags2 = 6;
        vm->flags3 = 0x20000;
        vm->time = static_cast<uint32_t>(-1);
        vm->expr_stack_a2 = -1.0f;
        anm_vm_update(vm);
    }
}

} // namespace

AnmManager* anm_manager()
{
    if (g_manager != nullptr)
        return g_manager;

    InitializeCriticalSection(&g_anm_lock);
    g_anm_lock_enabled = true;
    g_manager = static_cast<AnmManager*>(calloc(1, sizeof(AnmManager)));
    g_manager->resources = static_cast<AnmResource**>(calloc(kResourceSlots, sizeof(AnmResource*)));
    for(auto& request:g_manager->copy_requests)request.resource_index=-1; // 483b29..483b3e.
    // 4839f2 initializes generation to zero; 483b70 inserts each free slot at the head.
    for (uint32_t i = 0; i < kAnmHeapSlot; ++i) {
        AnmVmPoolSlot& slot = g_manager->vm_pool[i];
        slot.index = i;
        slot.vm.handle_mask = i;
        slot.next_free = g_manager->free_vm_slots;
        g_manager->free_vm_slots = &slot;
    }
    g_manager->color_r = 0x80;
    g_manager->color_g = 0x80;
    g_manager->color_b = 0x80;
    g_manager->color_a = 0x80;
    // 483820：两个原逻辑pass，各按自己的队列顺序推进VM自身。
    for (int second = 0; second < 2; ++second) {
        Thread* task = thread_create(update_managed);
        task->flags |= 2;
        thread_set_ctx(task, reinterpret_cast<void*>(static_cast<intptr_t>(second)));
        thread_set_priority(task, second ? 0x0b : 0x22);
        thread_enqueue_logic(task);
    }
    // sub_483820：两队列沿同一组实际B任务分段绘制。
    constexpr uint8_t priorities[33] = {
        0x05,0x07,0x09,0x0a,0x0b,0x0d,0x10,0x12,0x14,0x15,0x16,
        0x18,0x1b,0x1c,0x1f,0x20,0x23,0x25,0x28,0x2b,0x2e,0x2f,
        0x36,0x38,0x3c,0x3d,0x40,0x42,0x45,0x47,0x54,0x56,0x59
    };
    for (int layer = 0; layer < 33; ++layer) {
        Thread* task = thread_create(draw_managed);
        thread_set_ctx(task, reinterpret_cast<void*>(static_cast<intptr_t>(layer)));
        thread_set_priority(task, priorities[layer]);
        thread_enqueue_render(task);
    }
    constexpr uint8_t second_layers[] = {37,38,39,40,41,41,43,44,45};
    constexpr uint8_t second_priorities[] = {0x39,0x3e,0x41,0x43,0x44,0x46,0x55,0x57,0x5a};
    for (int i = 0; i < 9; ++i) {
        Thread* task = thread_create(draw_managed);
        thread_set_ctx(task, reinterpret_cast<void*>(static_cast<intptr_t>(second_layers[i] | 0x100)));
        thread_set_priority(task, second_priorities[i]);
        thread_enqueue_render(task);
    }
    return g_manager;
}

void anm_set_screen(float width, float height)
{
    g_screen_w = width;
    g_screen_h = height;
}

int32_t anm_load_file(AnmResource* res, const char* name)
{
    size_t size = 0;
    res->file_data = static_cast<uint8_t*>(file_read(name, &size, false));
    if (res->file_data == nullptr)
        return -1;

    res->segment_count = anm_count_segments(res->file_data);
    res->segments = static_cast<AnmSegment*>(malloc(res->segment_count * sizeof(AnmSegment)));
    anm_parse_segments(res->file_data, res->segments, res->segment_count);
    for(uint32_t i=0;i<res->segment_count;++i) {
        AnmSegment& segment=res->segments[i];
        segment.external_data=nullptr;segment.external_size=0;
        if(segment.header->has_data==0 && segment.name[0]!='@') {
            segment.external_data=file_read(segment.name,&segment.external_size,true);
            if(segment.external_data==nullptr)storage_log("anm: image read failed %s",segment.name);
        }
    }

    uint32_t sprites = 0;
    uint32_t scripts = 0;
    for (uint32_t i = 0; i < res->segment_count; ++i)
    {
        sprites += res->segments[i].header->sprites;
        scripts += res->segments[i].header->scripts;
    }
    res->sprite_count = sprites;
    res->script_count = scripts;

    res->segment_textures = static_cast<void**>(calloc(res->segment_count, sizeof(void*)));
    res->sprites = static_cast<AnmSpriteEntry*>(malloc(sprites * sizeof(AnmSpriteEntry)));
    res->scripts = static_cast<AnmScriptEntry*>(calloc(scripts, sizeof(AnmScriptEntry)));
    build_scripts(res);

    // Template indices are script IDs, independent of sprite IDs.
    uint32_t vm_count = 0;
    for (uint32_t i = 0; i < scripts; ++i)
        if (vm_count <= static_cast<uint32_t>(res->scripts[i].id))
            vm_count = static_cast<uint32_t>(res->scripts[i].id) + 1;
    res->vms = static_cast<uint8_t*>(calloc(vm_count, sizeof(AnmVm)));
    return 0;
}

AnmResource* anm_load_resource(int index, const char* name)
{
    return load_resource(index, name);
}

AnmResource* anm_get(int index, const char* name)
{
    AnmManager* manager = anm_manager();
    AnmResource* res = manager->resources[index];
    if (res != nullptr)
        return res;
    res = load_resource(index, name);
    if (res == nullptr) return nullptr;
    res->upload_state = 1;
    while (!(app_context()->runtime_flags & 0x180)) {
        Sleep(1);
        if (res->upload_state == 0) break;
    }
    return res;
}

void anm_upload_step(AnmManager* manager, AnmResource* res)
{
    const uint32_t segment = res->upload_state - 1;
    if(upload_segment(res, segment)<0) {res->upload_state=0;return;} // 4869c1, no Session failure.
    build_segment_sprites(res, segment);
    if (segment + 1 == res->segment_count) {
        initialize_templates(res);
        res->upload_state = 0;
    } else {
        ++res->upload_state;
    }
}

void anm_pump_resources() {
    for (int i = 0; i < kResourceSlots; ++i) {
        AnmResource* resource = g_manager->resources[i];
        if (resource && resource->upload_state != 0) {
            anm_upload_step(g_manager, resource);
            break;
        }
    }
}

void anm_lock() {
    if (g_anm_lock_enabled) { EnterCriticalSection(&g_anm_lock); ++g_anm_lock_depth; }
}
void anm_unlock() {
    if (g_anm_lock_enabled) { LeaveCriticalSection(&g_anm_lock); --g_anm_lock_depth; }
}
void anm_shutdown() {
    while (g_manager->queue_head) anm_vm_free(static_cast<AnmVm*>(g_manager->queue_head));
    while (g_manager->queue_head2) anm_vm_free(static_cast<AnmVm*>(g_manager->queue_head2));
    for (int i = 0; i < kResourceSlots; ++i) anm_release_resource(i);
    std::free(g_manager->resources);
    std::free(g_manager);
    g_manager = nullptr;
    g_anm_lock_enabled = false;
    DeleteCriticalSection(&g_anm_lock);
}

void anm_load_image(AnmResource* res, uint32_t segment_index, const void* data, size_t size)
{
    using LoadSurfaceImage = HRESULT(WINAPI*)(IDirect3DSurface9*, const PALETTEENTRY*, const RECT*,
                                      const void*, UINT, const RECT*, DWORD, D3DCOLOR, void*);
    static const auto load = reinterpret_cast<LoadSurfaceImage>(GetProcAddress(
        GetModuleHandleA("d3dx9_43.dll"), "D3DXLoadSurfaceFromFileInMemory"));
    auto* texture = static_cast<IDirect3DTexture9*>(res->segment_textures[segment_index]);
    IDirect3DSurface9* surface;
    texture->GetSurfaceLevel(0, &surface);
    load(surface, nullptr, nullptr, data, static_cast<UINT>(size), nullptr, 1, 0, nullptr);
    surface->Release();
    fill_transparent_rgb(texture);
}

// sub_488350：把 VM 插入绘制队列（尾插），返回句柄。
// 节点是 VM 内 +0x574 的三指针 {self, next, prev}。
uint32_t anm_queue_add(AnmVm* vm)
{
    AnmManager* manager = anm_manager();
    const bool second = (vm->node_flags & 4u) != 0;
    AnmVm* head = static_cast<AnmVm*>(second ? manager->queue_head2 : manager->queue_head);
    AnmVm* tail = static_cast<AnmVm*>(second ? manager->queue_tail2 : manager->queue_tail);

    vm->node_self = vm;
    if (vm->node_flags & 2u) {
        // sub_488400 / sub_488540：同一绘制队列的前端插入。
        vm->node_next = head;
        vm->node_prev = nullptr;
        if (head != nullptr)
            head->node_prev = vm;
        else
            tail = vm;
        head = vm;
    } else {
        vm->node_next = nullptr;
        vm->node_prev = tail;
        if (tail != nullptr)
            tail->node_next = vm;
        else
            head = vm;
        tail = vm;
    }
    if (second) {
        manager->queue_head2 = head;
        manager->queue_tail2 = tail;
    } else {
        manager->queue_head = head;
        manager->queue_tail = tail;
    }

    manager->queue_id = (manager->queue_id + 1) & 0x1ffff;
    if (manager->queue_id == 0)
        manager->queue_id = 1;
    vm->handle = (manager->queue_id << 15) | (vm->handle_mask & kAnmHeapSlot);
    return vm->handle;
}

AnmVm* anm_vm_from_handle(uint32_t handle)
{
    if (!handle) return nullptr;
    auto* manager = anm_manager();
    const uint32_t index = handle & kAnmHeapSlot;
    if (index != kAnmHeapSlot) {
        AnmVmPoolSlot& slot = manager->vm_pool[index];
        return slot.occupied && slot.vm.handle == handle ? &slot.vm : nullptr;
    }
    for (void* head : {manager->queue_head, manager->queue_head2})
        for (auto* vm = static_cast<AnmVm*>(head); vm; vm = static_cast<AnmVm*>(vm->node_next))
            if (vm->handle == handle) return vm;
    return nullptr;
}

// sub_488260：按层号绘制队列中匹配的 VM。
// 层号换算与原版一致：0x26..0x2d 归一到 0x19..0x20，第一队列其余按原值。
void anm_begin_batch() {
    // 47e6e0 and 4553b0: once per drawn frame, independently of logic skips.
    g_sprite_batch.vertices.clear();
    g_sprite_batch.first_vertex=0;
    g_sprite_batch.texture=nullptr;
    g_sprite_batch.active=true;
    anm_reset_blend_cache();
    g_last_filter=-1; // 4553b0 resets +3120e0e; U/V cache bytes persist.
    auto* manager=anm_manager();
    manager->cached_sprite=nullptr; // 4553b0: invalidate the pointer, retain Texture0.
    manager->primitive_current=manager->primitive_first=manager->primitive_vertices;
}
void anm_flush_batch() {flush_sprite_batch();}
// 4754e0 for a full native screen rectangle, using the current target and camera.
void anm_draw_screen_cover(uint32_t color) {
    struct Vertex { float x, y, z, rhw; uint32_t color; };
    const GfxAnmCamera& camera = gfx_anm_camera();
    const float x = camera.scene_x;
    const float y = camera.scene_y;
    const float width = 640*gfx_render_scale()*camera.scene_scale;
    const float height = 480*gfx_render_scale()*camera.scene_scale;
    const Vertex vertices[] = {{x,y,0,1,color},{x+width,y,0,1,color},
                               {x,y+height,0,1,color},{x+width,y+height,0,1,color}};
    IDirect3DDevice9* device = gfx_device();
    anm_flush_batch();
    device->SetTexture(0, nullptr);
    device->SetRenderState(D3DRS_ZENABLE, FALSE);
    device->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
    device->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_SELECTARG2);
    device->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
    device->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_SELECTARG2);
    device->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    device->SetRenderState(D3DRS_DESTBLEND,D3DBLEND_INVSRCALPHA); // 475689; inherit other factors/test.
    device->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE);
    device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(Vertex));
    anm_manager()->cached_sprite=nullptr; // 4756cb: the rectangle invalidates Texture0's pointer.
    anm_reset_blend_cache(); // 4756df, after the fade rectangle's direct state override.
    device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_MODULATE);
    device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_MODULATE);
    device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE);
    device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE);
}

void anm_end_batch() {
    flush_sprite_batch();
    gfx_device()->SetTexture(0,nullptr); // 471bdb/472f31/47308a, before EndScene.
    g_sprite_batch.texture=nullptr;
    g_sprite_batch.active=false;
}

void anm_draw_layer(int layer)
{
    anm_lock(); // 488260 holds 521738 across the queue traversal and drawing.
    AnmManager* manager = anm_manager();
    for (int second = 0; second < 2; ++second)
      for (AnmVm* vm = static_cast<AnmVm*>(second ? manager->queue_head2 : manager->queue_head); vm != nullptr; vm = static_cast<AnmVm*>(vm->node_next))
      {
        if (((vm->node_flags & 4u) != 0) != (second != 0)) continue;
        int32_t effective = vm->draw_layer - 0xd;
        if (static_cast<uint32_t>(vm->draw_layer - 0x25) > 8)
            effective = vm->draw_layer;
        if (vm->node_flags & 4u)
        {
            effective = vm->draw_layer;
            if (static_cast<uint32_t>(effective - 0x18) < 9)
                effective += 0xd;
            else if (effective < 0x25 || effective > 0x2d)
                effective = 0x27;
        }
        if (effective != layer)
            continue;
        anm_draw_vm(vm);
      }
    anm_unlock();
}

void anm_reset_blend_cache() {g_last_blend=11;}

void anm_apply_texture_transform(AnmVm* vm) {
    auto* manager=anm_manager();
    const auto* sprite=&manager->resources[vm->anm_table_index]->sprites[vm->sprite_id];
    // 480847/480da4 deliberately omit Voffset: a same-sprite VM can inherit it.
    if(manager->cached_sprite!=sprite || vm->uv_offset_u!=0 ||
       vm->uv_scale_u!=1 || vm->uv_scale_v!=1) {
        manager->cached_sprite=sprite;
        D3DMATRIX matrix;
        std::memcpy(&matrix,vm->texture_matrix,sizeof(matrix));
        matrix._11=vm->uv_scale_u*vm->texture_matrix[0];
        matrix._22=vm->uv_scale_v*vm->texture_matrix[5];
        matrix._31=vm->uv[0][0]+vm->uv_offset_u;
        matrix._32=vm->uv[0][1]+vm->uv_offset_v;
        gfx_device()->SetTransform(D3DTS_TEXTURE0,&matrix);
    }
}

void anm_draw_world_strip(AnmVm* vm,const void* vertices,int count) {
    if((vm->flags2&3u)!=3u)return;
    anm_flush_batch();
    gfx_set_depth_write((vm->flags2&0x2000u)==0);
    // 480ac0 always replaces both matrices, even with the type8 freeze bit set.
    std::memset(vm->matrix_src,0,sizeof(vm->matrix_src));
    vm->matrix_src[0]=vm->matrix_src[5]=vm->matrix_src[10]=vm->matrix_src[15]=1;
    std::memcpy(vm->matrix_world,vm->matrix_src,sizeof(vm->matrix_world));
    vm->matrix_world[0]*=vm->scale_extra_x*vm->scale_x;
    vm->matrix_world[5]*=vm->scale_extra_y*vm->scale_y;
    vm->flags2&=~8u;
    using MatrixRotation=D3DMATRIX*(WINAPI*)(D3DMATRIX*,float);
    using MatrixMultiply=D3DMATRIX*(WINAPI*)(D3DMATRIX*,const D3DMATRIX*,const D3DMATRIX*);
    static const HMODULE d3dx=GetModuleHandleW(L"d3dx9_43.dll");
    static const MatrixRotation rotations[]={
        reinterpret_cast<MatrixRotation>(GetProcAddress(d3dx,"D3DXMatrixRotationX")),
        reinterpret_cast<MatrixRotation>(GetProcAddress(d3dx,"D3DXMatrixRotationY")),
        reinterpret_cast<MatrixRotation>(GetProcAddress(d3dx,"D3DXMatrixRotationZ"))
    };
    static const auto multiply=reinterpret_cast<MatrixMultiply>(GetProcAddress(d3dx,"D3DXMatrixMultiply"));
    auto* matrix=reinterpret_cast<D3DMATRIX*>(vm->matrix_world);
    // 480be3..c63 reads local angles in XYZ order, without root inheritance.
    const float angles[]={vm->rot_a,vm->rot_b,vm->rot_z};
    for(int axis=0;axis<3;++axis)if(angles[axis]!=0) {
        D3DMATRIX rotation;rotations[axis](&rotation,angles[axis]);
        multiply(matrix,matrix,&rotation);
    }
    vm->flags2&=~4u;
    D3DMATRIX world;std::memcpy(&world,vm->matrix_world,sizeof(world));
    const auto* offset=reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(vm)+0x4e4);
    world._41=vm->extra_x+vm->pos_x+offset[0];
    if((vm->flags3&0x300000u) && !vm->parent)world._41+=float(int(640*gfx_render_scale())/2);
    world._42=vm->extra_y+vm->pos_y+offset[1];
    world._43=vm->extra_z+vm->pos_z+offset[2];
    auto* device=gfx_device();
    device->SetTransform(D3DTS_WORLD,&world);
    anm_apply_blend(vm);
    device->SetTexture(0,static_cast<IDirect3DTexture9*>(const_cast<void*>(vm->texture)));
    anm_apply_texture_transform(vm);
    device->SetFVF(D3DFVF_XYZ|D3DFVF_DIFFUSE|D3DFVF_TEX1);
    device->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_MODULATE);
    device->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_TEXTURE);
    device->SetTextureStageState(0,D3DTSS_COLORARG2,D3DTA_DIFFUSE);
    device->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_MODULATE);
    device->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_TEXTURE);
    device->SetTextureStageState(0,D3DTSS_ALPHAARG2,D3DTA_DIFFUSE);
    const auto& camera=gfx_anm_camera();
    if(camera.background)device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,count-2,vertices,24);
    else {
        // Screen passes use a virtual orthographic canvas in the port. XYZ keeps
        // the native perspective camera; map its viewport through the compositor.
        D3DVIEWPORT9 previous_viewport;
        D3DMATRIX previous_view,previous_projection;
        device->GetViewport(&previous_viewport);
        device->GetTransform(D3DTS_VIEW,&previous_view);
        device->GetTransform(D3DTS_PROJECTION,&previous_projection);
        D3DMATRIX projection=camera.projection;
        projection._31+=2*camera.shake_x/camera.viewport.Width;
        projection._32-=2*camera.shake_y/camera.viewport.Height;
        const D3DVIEWPORT9 viewport{
            DWORD(camera.viewport.X*camera.scene_scale+camera.scene_x),
            DWORD(camera.viewport.Y*camera.scene_scale+camera.scene_y),
            DWORD(camera.viewport.Width*camera.scene_scale),
            DWORD(camera.viewport.Height*camera.scene_scale),0,1};
        device->SetViewport(&viewport);
        device->SetTransform(D3DTS_VIEW,&camera.view);
        device->SetTransform(D3DTS_PROJECTION,&projection);
        device->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP,count-2,vertices,24);
        device->SetViewport(&previous_viewport);
        device->SetTransform(D3DTS_VIEW,&previous_view);
        device->SetTransform(D3DTS_PROJECTION,&previous_projection);
    }
}

// 47d910: blend, filtering, then U/V addressing; each transition submits first.
void anm_apply_blend(AnmVm* vm)
{
    IDirect3DDevice9* dev = gfx_device();
    const int mode = (vm->flags2 >> 5) & 15;
    if (g_last_blend != mode) {
        flush_sprite_batch(); // 47d932 precedes every blend-mode transition.
        g_last_blend = mode;
        dev->SetRenderState(D3DRS_ALPHATESTENABLE,TRUE);
        // sub_47d910先恢复独立alpha；406d00随后可覆盖它用于loading遮罩。
        dev->SetRenderState(D3DRS_SEPARATEALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_SRCBLENDALPHA, D3DBLEND_ONE);
        dev->SetRenderState(D3DRS_DESTBLENDALPHA, D3DBLEND_ZERO);
        dev->SetRenderState(D3DRS_BLENDOPALPHA, D3DBLENDOP_ADD);
        switch ((vm->flags2 >> 5) & 15)
        {
        case 1:
            dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
            break;
        case 2:
            dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
            dev->SetRenderState(D3DRS_BLENDOP, D3DBLENDOP_REVSUBTRACT);
            break;
        case 0:
            dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
            break;
        case 3:
            dev->SetRenderState(D3DRS_ALPHATESTENABLE, FALSE);
            dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_ONE);
            dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ZERO);
            break;
        case 4:
            dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_INVDESTCOLOR);
            dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCCOLOR);
            break;
        case 5:
            dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_DESTCOLOR);
            dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ZERO);
            break;
        case 6:
            dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_INVSRCCOLOR);
            dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVSRCALPHA);
            break;
        case 7:
            dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_DESTALPHA);
            dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_INVDESTALPHA);
            break;
        case 8:
        case 9:
            dev->SetRenderState(D3DRS_SRCBLEND, D3DBLEND_SRCALPHA);
            dev->SetRenderState(D3DRS_DESTBLEND, D3DBLEND_ONE);
            dev->SetRenderState(D3DRS_BLENDOP, ((vm->flags2 >> 5) & 15) == 8 ? D3DBLENDOP_MIN : D3DBLENDOP_MAX);
            break;
        }
        if(mode<=7 && mode!=2)dev->SetRenderState(D3DRS_BLENDOP,D3DBLENDOP_ADD);
    }
    // 47db8a/47dbf1/47dc4b: compare requested-state caches, not device values.
    const int filtering=(vm->flags3>>13)&1;
    if(g_last_filter!=filtering) {
        flush_sprite_batch();
        g_last_filter=filtering;
        const DWORD filter=filtering?D3DTEXF_POINT:D3DTEXF_LINEAR;
        dev->SetSamplerState(0,D3DSAMP_MINFILTER,filter);
        dev->SetSamplerState(0,D3DSAMP_MAGFILTER,filter);
    }
    const D3DTEXTUREADDRESS address[]={D3DTADDRESS_WRAP,D3DTADDRESS_CLAMP,D3DTADDRESS_MIRROR};
    const uint32_t u=(vm->flags3>>2)&3,v=vm->flags3&3;
    if(g_last_address_u!=u) {
        flush_sprite_batch();
        g_last_address_u=static_cast<uint8_t>(u);
        if(u<3)dev->SetSamplerState(0,D3DSAMP_ADDRESSU,address[u]);
    }
    if(g_last_address_v!=v) {
        flush_sprite_batch();
        g_last_address_v=static_cast<uint8_t>(v);
        if(v<3)dev->SetSamplerState(0,D3DSAMP_ADDRESSV,address[v]);
    }
    ++anm_manager()->draw_state_count; // 47dc9f, including unchanged/unknown modes.
}

void anm_prepare_untextured() {
    auto* dev=gfx_device();
    dev->SetTextureStageState(0,D3DTSS_COLOROP,D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0,D3DTSS_ALPHAOP,D3DTOP_SELECTARG1);
    dev->SetTextureStageState(0,D3DTSS_COLORARG1,D3DTA_DIFFUSE);
    dev->SetTextureStageState(0,D3DTSS_ALPHAARG1,D3DTA_DIFFUSE);
    dev->SetTextureStageState(0,D3DTSS_COLORARG0,0);
    dev->SetTextureStageState(0,D3DTSS_ALPHAARG0,0);
    dev->SetFVF(D3DFVF_XYZRHW|D3DFVF_DIFFUSE);
}

namespace {
// 4063d0/4065a0 in original native pixels, before any offscreen crop/composite.
void native_sprite_position(const AnmVm* vm,float* position);

void native_sprite_transform(const AnmVm* vm,float* position) {
    const uint32_t mode=(vm->flags3>>22)&7;
    const float scale=(mode==1 || mode==3)?gfx_render_scale():
                      (mode==2 || mode==4)?gfx_render_scale()*0.5f:1;
    if(mode>=1 && mode<=4)for(int i=0;i<3;++i)position[i]*=scale;
    if(vm->root && (vm->flags3&0x40000u)==0) {
        if(vm->flags3&0x2000000u) {
            const float c=float(std::cos(double(vm->root->rot_z)));
            const float s=float(std::sin(double(vm->root->rot_z)));
            const float x=position[0],y=position[1];
            position[0]=x*c-y*s;position[1]=y*c+x*s;
        }
        float root[3];native_sprite_position(vm->root,root);
        for(int i=0;i<3;++i)position[i]+=root[i];
    } else if(vm->flags3&0x300000u) {
        // 4734e0 stores integer internal dimensions before deriving origins.
        const int32_t width=int32_t(640.0f*gfx_render_scale());
        const int32_t height=int32_t(480.0f*gfx_render_scale());
        position[0]+=float(width/2);
        position[1]+=(vm->flags3&0x300000u)==0x100000u?
            float((height-448)/2):float(int32_t(16.0f*gfx_render_scale()));
    }
}

void native_sprite_position(const AnmVm* vm,float* position) {
    const float* offset=reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(vm)+0x4e4);
    position[0]=vm->pos_x+vm->extra_x+offset[0];
    position[1]=vm->pos_y+vm->extra_y+offset[1];
    position[2]=vm->pos_z+vm->extra_z+offset[2];
    native_sprite_transform(vm,position);
}

// 47e8f0/47ed50: finish the quad in native pixels, before camera composition.
void native_planar_corners(AnmVm* vm,bool rotated,float corners[4][3]) {
    static const uint32_t anchors[7][4]={
        {0xbf000000,0x3f000000,0xbf000000,0x3f000000},
        {0,0x3f800000,0,0x3f800000},{0xbf800000,0,0xbf800000,0},
        {0xbf000000,0xbf000000,0x3f000000,0x3f000000},
        {0,0,0x3f800000,0x3f800000},{0xbf800000,0xbf800000,0,0},
        {0,1,3,6}
    };
    const unsigned ax=(vm->flags2>>22)&3,ay=(vm->flags2>>24)&3;
    const unsigned mode=(vm->flags3>>22)&7;
    const float size=mode==1?gfx_render_scale():mode==2?gfx_render_scale()*0.5f:1;
    float xs=vm->scale_extra_x*vm->scale_x,ys=vm->scale_extra_y*vm->scale_y;
    if(vm->parent && !(vm->flags3&0x40000u)) {
        const auto* parent=static_cast<const AnmVm*>(vm->parent);
        xs*=parent->scale_extra_x;xs*=parent->scale_x;
        ys*=parent->scale_extra_y;ys*=parent->scale_y;
    }
    if(vm->sprite_callback==1) {const float scale=stage::bullet_scale_for_vm(vm);xs*=scale;ys*=scale;}
    float c=1,s=0;
    if(rotated) {
        const float angle=total_rotation(vm)[2];
        __asm {
            fld angle
            fsincos
            fstp c
            fstp s
        }
    }
    float position[3];native_sprite_position(vm,position);
    const float z=vm->extra_z+vm->pos_z+reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(vm)+0x4e4)[2];
    for(int i=0;i<4;++i) {
        float x,y;std::memcpy(&x,&anchors[ax][i],4);std::memcpy(&y,&anchors[3+ay][i],4);
        x=vm->sprite_w*x-vm->origin_x;y=vm->sprite_h*y-vm->origin_y;
        if(mode==1 || mode==2){x*=size;y*=size;}
        if(rotated) {
            const float dx=xs*x,dy=ys*y;
            corners[i][0]=(dx*c-dy*s)+position[0];
            corners[i][1]=(dy*c+dx*s)+position[1];
        } else {
            corners[i][0]=x*xs+position[0];corners[i][1]=y*ys+position[1];
        }
        corners[i][2]=z;
    }
}

void transform_vertex(const float* matrix, const float* input, float* output) {
    for (int col=0;col<4;++col)
        output[col]=input[0]*matrix[col]+input[1]*matrix[4+col]+
                    input[2]*matrix[8+col]+input[3]*matrix[12+col];
}

uint32_t sprite_tint(uint32_t color) {
    const auto* manager=anm_manager();
    const unsigned tint[4]={manager->color_b,manager->color_g,manager->color_r,manager->color_a};
    uint32_t output=0;
    for(int i=0;i<4;++i)output|=std::min(255u,((color>>(i*8))&255)*tint[i]>>7)<<(i*8);
    return output;
}

void sprite_colors(AnmVm* vm) {
    const uint32_t mode=(vm->flags2>>17)&7;
    if(mode==2 || mode==3) {
        const uint32_t primary=sprite_tint(vm->color),secondary=sprite_tint(vm->color_alt);
        g_screen_sprite[0].color=primary;g_screen_sprite[3].color=secondary;
        g_screen_sprite[1].color=mode==2?secondary:primary;
        g_screen_sprite[2].color=mode==2?primary:secondary;
    } else if(mode==0 || mode==1 || mode==4) {
        uint32_t color=mode==1?vm->color_alt:vm->color;
        if(mode==4) {
            color=0;
            for(int shift=0;shift<32;shift+=8)
                color|=(((vm->color>>shift)&255)*((vm->color_alt>>shift)&255)/255)<<shift;
        }
        if((vm->flags3&0x8000000u) && vm->parent) {
            const uint32_t parent=static_cast<AnmVm*>(vm->parent)->inherited_color;
            uint32_t inherited=0;
            for(int shift=0;shift<32;shift+=8)
                inherited|=std::min(255u,((color>>shift)&255)*((parent>>shift)&255)>>7)<<shift;
            color=inherited;
        }
        vm->inherited_color=color;
        for(auto& vertex:g_screen_sprite)vertex.color=sprite_tint(color);
    }
}

uint32_t fog_sprite_color(const GfxAnmCamera& camera,uint32_t color,float amount,bool cubic) {
    uint32_t output=0;
    for(int i=0;i<3;++i) {
        const int channel=(color>>(8*i))&255;
        output|=uint32_t(uint8_t(channel-static_cast<int>((channel-camera.fog_rgb[i])*amount)))<<(8*i);
    }
    const float alpha=1-(cubic?amount*amount*amount:amount);
    return output|(uint32_t(uint8_t(static_cast<int>((color>>24)*alpha)))<<24);
}

// 47f090: both D3DXVec3Project calls share the translation-only world matrix.
bool billboard_sprite(AnmVm* vm,const GfxAnmCamera& camera) {
    const float angle=total_rotation(vm)[2];
    float c,s;
    __asm {
        fld angle
        fsincos
        fstp c
        fstp s
    }
    const float* offset=reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(vm)+0x4e4);
    D3DMATRIX world{};
    world._11=world._22=world._33=world._44=1;
    world._41=vm->extra_x+vm->pos_x+offset[0];
    world._42=vm->extra_y+vm->pos_y+offset[1];
    world._43=vm->extra_z+vm->pos_z+offset[2];
    using Project=float*(WINAPI*)(float*,const float*,const D3DVIEWPORT9*,
        const D3DMATRIX*,const D3DMATRIX*,const D3DMATRIX*);
    static const auto project=reinterpret_cast<Project>(
        GetProcAddress(GetModuleHandleW(L"d3dx9_43.dll"),"D3DXVec3Project"));
    const float origin[3]={};
    float projected[3],reference[3];
    project(projected,origin,&camera.viewport,&camera.projection,&camera.view,&world);
    if(!(projected[2]>=0 && projected[2]<=1))return false;
    // 47f1d5/47f220 share the same world matrix. Pre-adding position to the
    // reference changes D3DX's matrix multiplication and float rounding order.
    project(reference,camera.reference,&camera.viewport,&camera.projection,&camera.view,&world);
    const float dx=reference[0]-projected[0],dy=reference[1]-projected[1],dz=reference[2]-projected[2];
    const float distance=static_cast<float>(std::sqrt(static_cast<double>(dx*dx+dy*dy+dz*dz)))*0.5f;
    const float width=vm->rot_x*distance*vm->scale_x*vm->scale_extra_x;
    const float height=vm->rot_y*distance*vm->scale_y*vm->scale_extra_y;
    __asm {
        fld angle
        fsincos
        fstp c
        fstp s
    }
    const int ax=(vm->flags2>>22)&3,ay=(vm->flags2>>24)&3;
    const float left=ax==1?0:ax==2?-width:ax==0?-width*0.5f:s;
    const float right=ax==1?width:ax==2?0:ax==0?width*0.5f:s;
    const float top=ay==1?0:ay==2?-height:ay==0?-height*0.5f:s;
    const float bottom=ay==1?height:ay==2?0:ay==0?height*0.5f:s;
    const float x[4]={left,right,left,right},y[4]={top,top,bottom,bottom};
    for(int i=0;i<4;++i) {
        g_screen_sprite[i].x=x[i]*c-y[i]*s+projected[0];
        g_screen_sprite[i].y=x[i]*s+y[i]*c+projected[1];
        g_screen_sprite[i].z=projected[2];
    }
    return true;
}

// 47feb0 updates the world matrix, not 570520's screen positions.
void sprite_world_matrix(AnmVm* vm,float* matrix) {
    if((vm->flags2&0x10000u)==0) {
        std::memcpy(vm->matrix_world,vm->matrix_src,sizeof(vm->matrix_world));
        vm->matrix_world[0]*=vm->scale_extra_x*vm->scale_x;
        vm->matrix_world[5]*=vm->scale_extra_y*vm->scale_y;
        vm->flags2&=~8u;
        const float* angles=total_rotation(vm);
        for(int axis=0;axis<3;++axis)if(angles[axis]!=0) {
            float rotation[16]={},result[16];
            rotation[0]=rotation[5]=rotation[10]=rotation[15]=1;
            const int a=(axis+1)%3,b=(axis+2)%3;
            rotation[a*4+a]=rotation[b*4+b]=std::cos(angles[axis]);
            rotation[a*4+b]=std::sin(angles[axis]);rotation[b*4+a]=-rotation[a*4+b];
            for(int row=0;row<4;++row)for(int col=0;col<4;++col) {
                result[row*4+col]=0;
                for(int k=0;k<4;++k)result[row*4+col]+=vm->matrix_world[row*4+k]*rotation[k*4+col];
            }
            std::memcpy(vm->matrix_world,result,sizeof(result));
        }
        vm->flags2&=~4u;
    }
    std::memcpy(matrix,vm->matrix_world,sizeof(vm->matrix_world));
    const float* offset=reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(vm)+0x4e4);
    matrix[12]+=vm->extra_x+vm->pos_x+offset[0];
    matrix[13]+=vm->extra_y+vm->pos_y+offset[1];
    matrix[14]=vm->extra_z+vm->pos_z+offset[2];
    if((vm->flags3&0x300000u) && !vm->parent) {
        matrix[12]+=320*gfx_render_scale();
        matrix[13]+=(480*gfx_render_scale()-448)*0.5f;
    }
    if(vm->parent && (vm->flags3&0x40000u)==0) {
        const auto* parent=static_cast<const AnmVm*>(vm->parent);
        const float* po=reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(parent)+0x4e4);
        matrix[12]+=parent->extra_x+parent->pos_x+po[0];
        matrix[13]+=parent->extra_y+parent->pos_y+po[1];
        matrix[14]+=parent->extra_z+parent->pos_z+po[2];
    }
}

// 480160: +414 is a persistent matrix; only the submitted copy gets position.
void world_sprite_matrix(AnmVm* vm,D3DMATRIX& world) {
    if((vm->flags2&0x10000u)==0) {
        std::memcpy(vm->matrix_world,vm->matrix_src,sizeof(vm->matrix_world));
        vm->matrix_world[0]*=vm->scale_extra_x*vm->scale_x;
        vm->matrix_world[5]*=vm->scale_extra_y*vm->scale_y;
        vm->flags2&=~8u;
        const unsigned mode=(vm->flags3>>22)&7;
        if(mode==1 || mode==2) {
            const float scale=mode==1?gfx_render_scale():gfx_render_scale()*0.5f;
            vm->matrix_world[0]*=scale;
            vm->matrix_world[5]*=scale;
        }
        using MatrixRotation=D3DMATRIX*(WINAPI*)(D3DMATRIX*,float);
        using MatrixMultiply=D3DMATRIX*(WINAPI*)(D3DMATRIX*,const D3DMATRIX*,const D3DMATRIX*);
        static const HMODULE d3dx=GetModuleHandleW(L"d3dx9_43.dll");
        static const MatrixRotation rotations[]={
            reinterpret_cast<MatrixRotation>(GetProcAddress(d3dx,"D3DXMatrixRotationX")),
            reinterpret_cast<MatrixRotation>(GetProcAddress(d3dx,"D3DXMatrixRotationY")),
            reinterpret_cast<MatrixRotation>(GetProcAddress(d3dx,"D3DXMatrixRotationZ"))
        };
        static const auto multiply=reinterpret_cast<MatrixMultiply>(GetProcAddress(d3dx,"D3DXMatrixMultiply"));
        static constexpr int orders[6][3]={{0,1,2},{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
        const unsigned order=(vm->flags3>>4)&7;
        const float* angles=total_rotation(vm);
        auto* matrix=reinterpret_cast<D3DMATRIX*>(vm->matrix_world);
        if(order<6)for(int axis:orders[order])if(angles[axis]!=0) {
            D3DMATRIX rotation;
            rotations[axis](&rotation,angles[axis]);
            multiply(matrix,matrix,&rotation);
        }
        vm->flags2&=~4u;
    }
    std::memcpy(&world,vm->matrix_world,sizeof(world));
}

void draw_screen_sprite(AnmVm* vm,uint32_t type) {
    if((vm->color>>24)==0 && (vm->color_alt>>24)==0)return;
    const GfxAnmCamera& camera=gfx_anm_camera();
    const float scale=gfx_render_scale();
    const float* offset=reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(vm)+0x4e4);
    if(type<=3) {
        float corners[4][3];native_planar_corners(vm,type==1 || type==3,corners);
        for(int i=0;i<4;++i) {
            g_screen_sprite[i].x=corners[i][0];g_screen_sprite[i].y=corners[i][1];g_screen_sprite[i].z=corners[i][2];
        }
    } else if(type==4 || type==6) {
        if(!billboard_sprite(vm,camera))return;
    }
    if(type==6) {
        float p[3]={vm->extra_x+vm->pos_x+offset[0]-camera.eye[0],
                    vm->extra_y+vm->pos_y+offset[1]-camera.eye[1],
                    vm->extra_z+vm->pos_z+offset[2]-camera.eye[2]};
        if((vm->flags3&0x300000u) && !vm->parent) {
            p[0]+=320*scale;p[1]+=(480*scale-448)*0.5f;
        }
        const float distance=static_cast<float>(std::sqrt(static_cast<double>(p[0]*p[0]+p[1]*p[1]+p[2]*p[2])));
        const uint32_t mode=(vm->flags2>>17)&7;
        if(mode<=4) {
            uint32_t primary=mode==1?vm->color_alt:vm->color,secondary=vm->color_alt;
            if(mode==4) {
                primary=0;
                for(int shift=0;shift<32;shift+=8)
                    primary|=(((vm->color>>shift)&255)*((vm->color_alt>>shift)&255)/255)<<shift;
            }
            primary=sprite_tint(primary);secondary=sprite_tint(secondary);
            if(distance>camera.fog_start) {
                const float amount=(camera.fog_start-distance)/(camera.fog_start-camera.fog_end);
                if(amount>=1)return;
                primary=fog_sprite_color(camera,primary,amount,mode!=2 && mode!=3);
                secondary=fog_sprite_color(camera,secondary,amount,false);
            }
            if(mode<=1 && (vm->flags3&0x40000000u)) {
                if(distance<=vm->near_alpha_end)return;
                if(distance<vm->near_alpha_start) {
                    const float alpha=1-(vm->near_alpha_start-distance)/(vm->near_alpha_start-vm->near_alpha_end);
                    primary=(primary&0xffffffu)|(uint32_t(static_cast<int>((primary>>24)*alpha))<<24);
                }
            }
            for(auto& vertex:g_screen_sprite)vertex.color=primary;
            if(mode==2 || mode==3) {
                g_screen_sprite[3].color=secondary;
                g_screen_sprite[1].color=mode==2?secondary:primary;
                g_screen_sprite[2].color=mode==2?primary:secondary;
            }
        }
    } else if(type==5 || type==7) {
        float matrix[16];sprite_world_matrix(vm,matrix);
        if(type==7) {
            // 485110's nine VBO positions leave this final manager +3120e1c quad.
            const float corners[4][4]={{-256,-256,0,1},{0,-256,0,1},{-256,0,0,1},{0,0,0,1}};
            const uint32_t color=(vm->flags2&0xe0000u)?vm->color_alt:vm->color;
            for(int i=0;i<4;++i) {
                float p[4];transform_vertex(matrix,corners[i],p);
                const float x=p[0]-camera.eye[0],y=p[1]-camera.eye[1],z=p[2]-camera.eye[2];
                const float distance=static_cast<float>(std::sqrt(static_cast<double>(x*x+y*y+z*z)));
                uint32_t output=color;
                if(distance>camera.fog_start) {
                    const float amount=(camera.fog_start-distance)/(camera.fog_start-camera.fog_end);
                    output=amount>=1?(camera.fog_color&0xffffffu)|(color&0xff000000u):
                        (fog_sprite_color(camera,color,amount,false)&0xffffffu)|(color&0xff000000u);
                }
                g_screen_sprite[i].color=output;
            }
        }
    }
    for(auto& vertex:g_screen_sprite) {vertex.x+=camera.shake_x;vertex.y+=camera.shake_y;}
    if(type==0) {
        g_screen_sprite[0].x=std::nearbyint(g_screen_sprite[0].x)-0.5f;
        g_screen_sprite[1].x=std::nearbyint(g_screen_sprite[1].x)-0.5f;
        g_screen_sprite[0].y=std::nearbyint(g_screen_sprite[0].y)-0.5f;
        g_screen_sprite[2].y=std::nearbyint(g_screen_sprite[2].y)-0.5f;
        g_screen_sprite[1].y=g_screen_sprite[0].y;g_screen_sprite[2].x=g_screen_sprite[0].x;
        g_screen_sprite[3].x=g_screen_sprite[1].x;g_screen_sprite[3].y=g_screen_sprite[2].y;
    }
    for(int i=0;i<4;++i) {
        vm->screen_corners[i][0]=g_screen_sprite[i].x;vm->screen_corners[i][1]=g_screen_sprite[i].y;
        vm->screen_corners[i][2]=g_screen_sprite[i].z;
    }
    // 47df0f: four independent UVs; scale only the right/bottom edges.
    for(int i=0;i<4;++i) {
        g_screen_sprite[i].u=vm->uv[i][0]+vm->uv_offset_u;
        g_screen_sprite[i].v=vm->uv[i][1]+vm->uv_offset_v;
    }
    g_screen_sprite[1].u=(vm->uv[1][0]-vm->uv[0][0])*vm->uv_scale_u+g_screen_sprite[0].u;
    g_screen_sprite[3].u=(vm->uv[3][0]-vm->uv[2][0])*vm->uv_scale_u+g_screen_sprite[2].u;
    g_screen_sprite[2].v=(vm->uv[2][1]-vm->uv[0][1])*vm->uv_scale_v+g_screen_sprite[0].v;
    g_screen_sprite[3].v=(vm->uv[3][1]-vm->uv[1][1])*vm->uv_scale_v+g_screen_sprite[1].v;
    // 47dce0: strict comparisons in left/top/right/bottom order, after XYZ writes.
    const auto& viewport=camera.main_viewport;
    const float max_x=std::max(std::max(std::max(g_screen_sprite[0].x,g_screen_sprite[1].x),g_screen_sprite[2].x),g_screen_sprite[3].x);
    const float max_y=std::max(std::max(std::max(g_screen_sprite[0].y,g_screen_sprite[1].y),g_screen_sprite[2].y),g_screen_sprite[3].y);
    const float min_x=std::min(std::min(std::min(g_screen_sprite[0].x,g_screen_sprite[1].x),g_screen_sprite[2].x),g_screen_sprite[3].x);
    const float min_y=std::min(std::min(std::min(g_screen_sprite[0].y,g_screen_sprite[1].y),g_screen_sprite[2].y),g_screen_sprite[3].y);
    const bool rejected=max_x<viewport.X || max_y<viewport.Y ||
        viewport.X+viewport.Width<min_x || viewport.Y+viewport.Height<min_y;
    if(!rejected) {
        if(type!=6 && type!=7)sprite_colors(vm);
        ScreenVertex submitted[4];
        std::memcpy(submitted,g_screen_sprite,sizeof(submitted));
        for(auto& vertex:submitted) {
            vertex.x=vertex.x*camera.scene_scale+camera.scene_x;
            vertex.y=vertex.y*camera.scene_scale+camera.scene_y;
        }
        append_sprite(vm,submitted,camera.background);
        if(!g_sprite_batch.active)flush_sprite_batch();
        ++anm_manager()->draw_count;
    }
    if(type==5 || type==7)for(auto& vertex:g_screen_sprite)vertex.rhw=1;
}
void disable_depth_write() {
    gfx_set_depth_write(false);
}

AnmPrimitiveVertex primitive_vertex(float x,float y,uint32_t color) {
    const auto& camera=gfx_anm_camera();
    return {x*camera.scene_scale+camera.scene_x,y*camera.scene_scale+camera.scene_y,0,1,color};
}

void submit_untextured(D3DPRIMITIVETYPE type,int primitives,int vertices) {
    auto* manager=anm_manager();
    anm_prepare_untextured();
    gfx_device()->DrawPrimitiveUP(type,primitives,manager->primitive_current,sizeof(AnmPrimitiveVertex));
    manager->primitive_current+=vertices;
    ++manager->draw_count;
}

// 481d90: each call, including both calls from 482b40, owns its capacity check.
void draw_primitive_quad(const float* position,float width,float height,float angle,
                         uint32_t primary,uint32_t secondary,unsigned ax,unsigned ay) {
    auto* manager=anm_manager();
    auto* vertices=manager->primitive_current;
    if(vertices+4>=manager->primitive_vertices+0x10000)return;
    flush_sprite_batch();
    float c,s;
    __asm {
        fld angle
        fsincos
        fstp c
        fstp s
    }
    const float left=ax==1?0:ax==2?-width:ax==3?height:-width*0.5f;
    const float right=ax==0?width*0.5f:ax==1?width:ax==2?0:height;
    const float top=ay==1?0:ay==2?-height:ay==3?height:-height*0.5f;
    const float bottom=ay==0?height*0.5f:ay==1?height:ay==2?0:height;
    const float x[]={left,right,left,right};
    const float y[]={top,top,bottom,bottom};
    for(int i=0;i<4;++i)
        vertices[i]=primitive_vertex((x[i]*c-y[i]*s)+position[0],
                                     (x[i]*s+y[i]*c)+position[1],i&1?secondary:primary);
    disable_depth_write();
    submit_untextured(D3DPT_TRIANGLESTRIP,2,4);
}

void draw_primitive_vm(AnmVm* vm,uint32_t type) {
    float position[3];native_sprite_position(vm,position);
    float width=vm->rot_x*vm->scale_x,height=vm->rot_y*vm->scale_y,angle=vm->rot_z;
    if(vm->parent && (vm->flags3&0x40000u)==0) {
        const auto* parent=static_cast<const AnmVm*>(vm->parent);
        width*=parent->scale_x;height*=parent->scale_y;angle+=parent->rot_z;
    }
    const bool circle=type>=0x11 && type<=0x13;
    if(!circle)anm_apply_blend(vm);
    const unsigned mode=(vm->flags3>>22)&7;
    if(mode==1 || mode==2) {
        const float scale=mode==1?gfx_render_scale():gfx_render_scale()*0.5f;
        width*=scale;height*=scale;
    }
    if(circle)anm_apply_blend(vm);
    auto* manager=anm_manager();
    auto* vertices=manager->primitive_current;
    if(circle) {
        const int n=static_cast<int>(vm->frame_counter);
        const int count=type==0x11?n+2:type==0x12?n+1:(n+1)*2;
        if(vertices+count>=manager->primitive_vertices+0x10000)return;
        flush_sprite_batch();
        if(type==0x11)vertices[0]=primitive_vertex(position[0],position[1],vm->color);
        const float step=6.2831854820251465f/n;
        for(int i=0;i<=n;++i) {
            float x,y;
            if(type==0x13) {
                polar_position(angle,width-height*0.5f,&x,&y);
                vertices[i*2]=primitive_vertex(x+position[0],y+position[1],vm->color);
                polar_position(angle,width+height*0.5f,&x,&y);
                vertices[i*2+1]=primitive_vertex(x+position[0],y+position[1],vm->color);
            } else {
                polar_position(angle,width,&x,&y);
                vertices[i+(type==0x11)]=primitive_vertex(x+position[0],y+position[1],
                                                        type==0x11?vm->color_alt:vm->color);
            }
            angle+=step;
            int wraps=0;
            while(angle>3.1415927410125732f) {
                angle-=6.2831854820251465f;
                if(wraps++>0x20)break;
            }
            while(angle<-3.1415927410125732f) {
                angle+=6.2831854820251465f;
                if(wraps++>0x20)break;
            }
        }
        // 482c10 alone disables writes, submits again, then sets ZFUNC ALWAYS.
        if(type==0x11) {
            disable_depth_write();
            flush_sprite_batch();
            gfx_device()->SetRenderState(D3DRS_ZFUNC,D3DCMP_ALWAYS);
        }
        submit_untextured(type==0x11?D3DPT_TRIANGLEFAN:type==0x12?D3DPT_LINESTRIP:D3DPT_TRIANGLESTRIP,
                          type==0x13?n*2:n,count);
        return;
    }
    const unsigned ax=(vm->flags2>>22)&3,ay=(vm->flags2>>24)&3;
    const uint32_t primary=vm->color,secondary=vm->color_alt;
    if(type==0x10 || type==0x14 || type==0x15 || type==0x16) {
        const uint32_t right=type==0x14 || type==0x16?secondary:primary;
        if(type==0x15 || type==0x16) {
            const uint32_t faded_primary=(primary&0xffffffu)|((primary>>1)&0x7f000000u);
            const uint32_t faded_right=(right&0xffffffu)|((right>>1)&0x7f000000u);
            draw_primitive_quad(position,width+1,height+1,angle,faded_primary,faded_right,ax,ay);
        }
        draw_primitive_quad(position,width,height,angle,primary,right,ax,ay);
        return;
    }
    const int count=type==0x1a?2:type==0x1b?5:3;
    if(vertices+count>=manager->primitive_vertices+0x10000)return;
    flush_sprite_batch();
    float c,s;
    __asm {
        fld angle
        fsincos
        fstp c
        fstp s
    }
    // The native default anchor branch (two-bit value 3) uses the other argument.
    const float left=ax==1?0:ax==2?-width:ax==3?(type==0x1a?angle:height):-width*0.5f;
    const float right=ax==0?width*0.5f:ax==1?width:ax==2?0:left;
    const float top=ay==1?0:ay==2?-height:ay==3?height:-height*0.5f;
    const float bottom=ay==0?height*0.5f:ay==1?height:ay==2?0:height;
    const float middle=ay==0?0:ay==1?height*0.5f:ay==2?-height*0.5f:height;
    const uint32_t end=(vm->flags2&0xe0000u)?secondary:primary;
    if(type==0x1a) {
        // 481846 -> 48188b -> 482590: primary/selected-end colors, X anchor only.
        vertices[0]=primitive_vertex(left*c+position[0],left*s+position[1],primary);
        vertices[1]=primitive_vertex(right*c+position[0],right*s+position[1],end);
    } else {
        // 4818fc -> 481951 -> 482170 (outline); 482810 triangle uses both anchors.
        const float x[]={left,right,type==0x1b?right:left,left,left};
        const float y[]={top,type==0x1b?top:middle,bottom,bottom,top};
        for(int i=0;i<count;++i) {
            const uint32_t color=type==0x1b?(i==1 || i==2?end:primary):(i==1?secondary:primary);
            vertices[i]=primitive_vertex((x[i]*c-y[i]*s)+position[0],
                                         (x[i]*s+y[i]*c)+position[1],color);
        }
    }
    disable_depth_write();
    submit_untextured(type==0x1c?D3DPT_TRIANGLESTRIP:D3DPT_LINESTRIP,
                      type==0x1b?4:1,count);
}
} // namespace

void anm_draw_vm(AnmVm* vm)
{
    // 481233: callbacks run before the flags gate; their return is ignored.
    switch(vm->callback_index) {
    case kLoadingTransitionCallback:
        if ((vm->flags3 & 0x180u) == 0) app_draw_loading_transition(vm); // 4882e5
        break;
    case 8: msg_position_word(vm);break;
    case 3: extra_lightning_draw(vm);break;
    case 7: extra_maple_draw(vm);break;
    }
    if ((vm->flags2 & 3) != 3)
        return;
    if ((vm->flags3 & 0x180) != 0)
        return;
    // 481273 -> 454820 precedes type dispatch, alpha rejection and clipping.
    disable_depth_write();
    AnmManager* manager = anm_manager();
    const uint32_t render_type = (vm->flags2 >> 26) & 31;
    if(render_type<=7) {draw_screen_sprite(vm,render_type);return;}
    if(render_type==0x18 || render_type==0x19) {
        anm_draw_world_strip(vm,vm->draw_buffer,int32_t(vm->frame_counter)*2);
        return;
    }
    if((render_type>=0x10 && render_type<=0x16) || (render_type>=0x1a && render_type<=0x1c)) {
        draw_primitive_vm(vm,render_type);
        return;
    }
    if(render_type==0xa || render_type==0x17 || render_type>=0x1d)return;
    if((render_type==8 || render_type==0xf) && (vm->color>>24)==0 && (vm->color_alt>>24)==0)return;
    const bool batched=g_sprite_batch.active && render_type<=3;
    const bool background_3d = (render_type == 8 || render_type == 0xf) && gfx_anm_camera().background;
    IDirect3DTexture9* texture = static_cast<IDirect3DTexture9*>(const_cast<void*>(vm->texture));
    // 481210 type15 brackets 480160 with Fog, even if its primary alpha rejects.
    if(render_type==0xf)gfx_set_fog(true);
    if((render_type==8 || render_type==0xf) && (vm->color>>24)==0) {
        if(render_type==0xf)gfx_set_fog(false);
        return;
    }
    if(!batched)flush_sprite_batch();
    // 480160/480a50 apply this after their flags/alpha gates and pending batch.
    if(render_type==8 || render_type==0xf || render_type==0x18 || render_type==0x19)
        gfx_set_depth_write((vm->flags2&0x2000u)==0);

    const uint32_t geometry_type = render_type == 0xf ? 8 : render_type;
    // 颜色：VM 颜色 × 管理器颜色乘数（原版右移 7 后 clamp）。
    // 小端 ARGB：B@0x524 G@0x525 R@0x526 A@0x527。
    uint32_t color = geometry_type==8 && (vm->flags2&0xe0000u)?vm->color_alt:vm->color;
    if(geometry_type!=8) {
        const uint32_t color_mode = (vm->flags2 >> 17) & 7;
        if (color_mode == 1)
            color = vm->color_alt;
        else if (color_mode == 4)
        {
            uint32_t multiplied = 0;
            for (int shift = 0; shift < 32; shift += 8)
                multiplied |= (((vm->color >> shift) & 255) * ((vm->color_alt >> shift) & 255) / 255) << shift;
            color = multiplied;
        }
        if(color_mode==0 || color_mode==1 || color_mode==4) {
            if((vm->flags3&0x8000000u) && vm->parent) {
                const uint32_t parent_color=static_cast<AnmVm*>(vm->parent)->inherited_color;
                uint32_t inherited=0;
                for(int shift=0;shift<32;shift+=8)
                    inherited|=(std::min)(255u,((color>>shift)&255)*((parent_color>>shift)&255)>>7)<<shift;
                color=inherited;
            }
            vm->inherited_color=color;
        }
    }
    uint32_t r = ((color >> 16) & 0xff) * manager->color_r >> 7;
    uint32_t g = ((color >> 8) & 0xff) * manager->color_g >> 7;
    uint32_t b = (color & 0xff) * manager->color_b >> 7;
    uint32_t a = ((color >> 24) & 0xff) * manager->color_a >> 7;
    if (r > 0xff) r = 0xff;
    if (g > 0xff) g = 0xff;
    if (b > 0xff) b = 0xff;
    if (a > 0xff) a = 0xff;
    color = (a << 24) | (r << 16) | (g << 8) | b;

    IDirect3DDevice9* dev = gfx_device();
    if(!batched) {
        dev->SetRenderState(D3DRS_ALPHABLENDENABLE, TRUE);
        dev->SetRenderState(D3DRS_LIGHTING, FALSE);
        dev->SetRenderState(D3DRS_ZENABLE, background_3d ? TRUE : FALSE);
        dev->SetRenderState(D3DRS_CULLMODE, D3DCULL_NONE);
        dev->SetRenderState(D3DRS_TEXTUREFACTOR, color);

        // sub_47d910：混合由 op303 的 flags2 bit5..8 决定；op313 是坐标缩放。
        anm_apply_blend(vm);

        dev->SetTexture(0, texture);
        dev->SetTextureStageState(0, D3DTSS_COLOROP, D3DTOP_MODULATE);
        dev->SetTextureStageState(0, D3DTSS_COLORARG1, D3DTA_TEXTURE);
        dev->SetTextureStageState(0, D3DTSS_COLORARG2, D3DTA_DIFFUSE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAOP, D3DTOP_MODULATE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAARG1, D3DTA_TEXTURE);
        dev->SetTextureStageState(0, D3DTSS_ALPHAARG2, D3DTA_DIFFUSE);
    }

    // 文字画笔会逐字改位置后立即绘制，因此变换取当前字段，不依赖上次 update 的矩阵。
    D3DMATRIX world{};
    if(geometry_type==8)world_sprite_matrix(vm,world);
    else {
        float rotation_z = vm->rot_z;
        float rotation_x = vm->rot_a, rotation_y = vm->rot_b;
        if (geometry_type == 1 || (geometry_type >= 3 && geometry_type <= 8)) {
            const float* rotation = total_rotation(vm);
            rotation_x = rotation[0]; rotation_y = rotation[1]; rotation_z = rotation[2];
        }
        const float cz = std::cos(rotation_z), sz = std::sin(rotation_z);
        const float cx = std::cos(rotation_x), sx = std::sin(rotation_x);
        const float cy = std::cos(rotation_y), sy = std::sin(rotation_y);
        world._11 = cy * cz * vm->scale_x;
        world._12 = cy * sz * vm->scale_x;
        world._13 = -sy * vm->scale_x;
        world._21 = (sx * sy * cz - cx * sz) * vm->scale_y;
        world._22 = (sx * sy * sz + cx * cz) * vm->scale_y;
        world._23 = sx * cy * vm->scale_y;
        if (geometry_type == 0 || geometry_type == 2) {
            // 481210 -> 47e8f0: these types ignore both local and inherited rotation.
            world._11=vm->scale_x;world._12=world._13=0;
            world._21=world._23=0;world._22=vm->scale_y;
        } else if (geometry_type == 1 || geometry_type == 3) {
            // sub_481210 -> sub_47ed50：这两类是平面旋转精灵，仅使用Z角。
            // abcard12 同时写X/Z角；把X角送入D3D深度会裁掉大部分卡面。
            world._11 = cz * vm->scale_x;
            world._12 = sz * vm->scale_x;
            world._13 = 0.0f;
            world._21 = -sz * vm->scale_y;
            world._22 = cz * vm->scale_y;
            world._23 = 0.0f;
        }
        if (geometry_type<=3) {
            world._11*=vm->scale_extra_x;world._12*=vm->scale_extra_x;
            world._21*=vm->scale_extra_y;world._22*=vm->scale_extra_y;
        }
        if(vm->sprite_callback==1) {
            const float scale=stage::bullet_scale_for_vm(vm);
            world._11*=scale;world._12*=scale;world._13*=scale;
            world._21*=scale;world._22*=scale;world._23*=scale;
        }
        world._33 = 1.0f;
    }
    const float* offset = reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(vm) + 0x4e4);
    float position[3] = {vm->pos_x + vm->extra_x + offset[0],
                         vm->pos_y + vm->extra_y + offset[1],
                         vm->pos_z + vm->extra_z + offset[2]};
    if (geometry_type == 8) {
        // 480160 subtracts the scaled origin before coordinate inheritance,
        // not from the sprite vertices before rotating them.
        position[0] -= vm->origin_x * vm->scale_x * vm->scale_extra_x;
        position[1] -= vm->origin_y * vm->scale_y * vm->scale_extra_y;
    }
    if(background_3d)native_sprite_transform(vm,position);
    else transform_scene_position(vm, position);
    const float scene_scale = background_3d ? 1.0f : 2.0f;
    world._41 = position[0] * scene_scale;
    world._42 = position[1] * scene_scale;
    // 480160 keeps local Z after converting XY; it does not inherit root Z.
    world._43 = geometry_type == 8 ? (vm->pos_z + vm->extra_z + offset[2]) * scene_scale : 0.0f;
    if(geometry_type!=8)world._44 = 1.0f;
    // Express native 47e8f0 geometry in the port's 1280 virtual canvas.
    const uint32_t coordinate_mode = (vm->flags3 >> 22) & 7;
    // The current STD camera uses native world units.
    // 47e8f0: only modes 1/2 scale geometry. Mode 3's ASCII atlas already
    // contains native-resolution pixels, although its position is 640-based.
    const float size_scale = (background_3d || coordinate_mode == 2) ? 1.0f :
        coordinate_mode == 1 ? 2.0f : 2.0f / gfx_render_scale();
    if(geometry_type!=8) {
        world._11 *= size_scale;
        world._12 *= size_scale;
        world._13 *= size_scale;
        world._21 *= size_scale;
        world._22 *= size_scale;
        world._23 *= size_scale;
    }
    // sub_47e8f0：父VM的比例同样参与子精灵大小（abcard0 的 .75 外壳）。
    if (geometry_type != 8 && vm->parent != nullptr && (vm->flags3 & 0x40000u) == 0) {
        const AnmVm* parent = static_cast<const AnmVm*>(vm->parent);
        world._11 *= parent->scale_x;
        world._12 *= parent->scale_x;
        world._13 *= parent->scale_x;
        world._21 *= parent->scale_y;
        world._22 *= parent->scale_y;
        world._23 *= parent->scale_y;
        if (geometry_type<=3) {
            world._11*=parent->scale_extra_x;world._12*=parent->scale_extra_x;
            world._21*=parent->scale_extra_y;world._22*=parent->scale_extra_y;
        }
    }
    if(geometry_type==8 && !background_3d) {
        // Convert the native +/-128 vertex geometry to the screen port's projection.
        const float scale=2.0f/gfx_render_scale();
        float* matrix=reinterpret_cast<float*>(&world);
        for(int i=0;i<12;++i)matrix[i]*=scale;
    }
    if(!batched)set_matrix(dev, D3DTS_WORLD, world);

    const float width = geometry_type==8?256.0f:vm->sprite_w;
    const float height = geometry_type==8?256.0f:vm->sprite_h;
    const float half_w = width * 0.5f;
    const float half_h = height * 0.5f;
    const int anchor_x = (vm->flags2 >> 22) & 3;
    const int anchor_y = (vm->flags2 >> 24) & 3;
    const float left = (anchor_x == 1 ? 0.0f : (anchor_x == 2 ? -width : -half_w)) -
                      (geometry_type == 8 ? 0.0f : vm->origin_x);
    const float top = (anchor_y == 1 ? 0.0f : (anchor_y == 2 ? -height : -half_h)) -
                     (geometry_type == 8 ? 0.0f : vm->origin_y);
    const float right = left + width;
    const float bottom = top + height;
    uint32_t right_color = color;
    if (geometry_type == 0x14 || geometry_type == 0x16)
        right_color = vm->color_alt;
    SpriteVertex vertices[4] = {
        {left, top, 0.0f, color, vm->uv[0][0]+vm->uv_offset_u, vm->uv[0][1]+vm->uv_offset_v},
        {right, top, 0.0f, right_color, 0, vm->uv[1][1]+vm->uv_offset_v},
        {left, bottom, 0.0f, color, vm->uv[2][0]+vm->uv_offset_u, 0},
        {right, bottom, 0.0f, right_color, 0, 0},
    };
    vertices[1].u=(vm->uv[1][0]-vm->uv[0][0])*vm->uv_scale_u+vertices[0].u;
    vertices[3].u=(vm->uv[3][0]-vm->uv[2][0])*vm->uv_scale_u+vertices[2].u;
    vertices[2].v=(vm->uv[2][1]-vm->uv[0][1])*vm->uv_scale_v+vertices[0].v;
    vertices[3].v=(vm->uv[3][1]-vm->uv[1][1])*vm->uv_scale_v+vertices[1].v;

    if(geometry_type==8) {
        // 485110's XYZ vertex buffer carries unit UVs; Texture0 supplies the atlas.
        for(int i=0;i<4;++i) {vertices[i].u=float(i&1);vertices[i].v=float(i>>1);}
        anm_apply_texture_transform(vm);
    }

    if(!batched) {
        dev->SetFVF(kFvfSprite);
    }
    const float raster_scale = gfx_render_scale();
    if (geometry_type == 9 || geometry_type == 0xd || geometry_type == 0xe)
    {
        // 47bef0 builds XYZRHW vertices; 480f70 submits them unchanged (FVF 144).
        // The center has already passed 4063d0. Neither the STD projection nor
        // the camera's shake translation participates in this path.
        if ((vm->color >> 24) == 0) return;
        const int points = static_cast<int>(vm->frame_counter);
        const int repeat = *reinterpret_cast<const int32_t*>(reinterpret_cast<const uint8_t*>(vm) + 0x4a8);
        float outer = vm->scale_y + vm->scale_x * 0.5f;
        float inner = vm->scale_y - vm->scale_x * 0.5f;
        if (vm->parent && !(vm->flags3 & 0x40000)) {
            const auto* parent = static_cast<const AnmVm*>(vm->parent);
            outer *= parent->scale_x;
            inner *= parent->scale_y;
        }
        outer *= size_scale * 0.5f * raster_scale;
        inner *= size_scale * 0.5f * raster_scale;
        const uint32_t secondary = (vm->flags2 & 0xe0000) == 0 ? vm->color : vm->color_alt;
        const uint32_t outer_color = geometry_type == 9 ? vm->color : secondary;
        const float center_x = position[0] * raster_scale;
        const float center_y = position[1] * raster_scale;
        const float z = position[2] * raster_scale;
        const float span = geometry_type == 9 ? 6.283185482f : vm->rot_a;
        float angle = vm->rot_z - (geometry_type == 0xd ? span * 0.5f : 0.0f);
        if (geometry_type != 9) {
            int wraps = 0;
            while (angle > 3.1415927410125732f) {
                angle -= 6.2831854820251465f;
                if (wraps++ >= 0x21) break;
            }
            while (angle < -3.1415927410125732f) {
                angle += 6.2831854820251465f;
                if (wraps++ >= 0x21) break;
            }
        }
        const float angle_step = span / (points - 1);
        const float v_step = static_cast<float>(repeat) / (points - 1);
        float v = 0.0f;
        auto* strip=static_cast<ScreenVertex*>(vm->draw_buffer);
        const int generated = geometry_type == 9 ? points - 1 : points;
        for (int i = 0; i < generated; ++i) {
            const float c = std::cos(angle), s = std::sin(angle);
            strip[i * 2] = {center_x + outer * c, center_y + outer * s, z, 1,
                            outer_color, vm->uv[0][0] + vm->uv_offset_u, v + vm->uv_offset_v};
            strip[i * 2 + 1] = {center_x + inner * c, center_y + inner * s, z, 1,
                                secondary, vm->uv[1][0] + vm->uv_offset_u, v + vm->uv_offset_v};
            angle += angle_step;
            v += v_step;
            int wraps = 0;
            while (angle > 3.1415927410125732f) {
                angle -= 6.2831854820251465f;
                if (wraps++ >= 0x21) break;
            }
            while (angle < -3.1415927410125732f) {
                angle += 6.2831854820251465f;
                if (wraps++ >= 0x21) break;
            }
        }
        if (geometry_type == 9) {
            strip[(points - 1) * 2] = strip[0];
            strip[(points - 1) * 2 + 1] = strip[1];
            strip[(points - 1) * 2].v = v + vm->uv_offset_v;
            strip[(points - 1) * 2 + 1].v = v + vm->uv_offset_v;
        }
        dev->SetFVF(D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX1);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, points * 2 - 2, strip, sizeof(ScreenVertex));
        manager->draw_count++;
        return;
    }
    if (geometry_type == 8 && !background_3d) {
        // 480160保留三维顶点，54950用屏幕平面的透视相机；不能把旋转后的Z压在0..1。
        // 世界XY仍使用本层已映射到最终Scene的原点，camera1的离屏裁剪在此等价折入viewport。
        D3DVIEWPORT9 previous_viewport;
        D3DMATRIX previous_view, previous_projection;
        dev->GetViewport(&previous_viewport);
        dev->GetTransform(D3DTS_VIEW, &previous_view);
        dev->GetTransform(D3DTS_PROJECTION, &previous_projection);
        const int camera = gfx_current_camera();
        // 454b20 centers camera 3 on the offscreen playfield at X=320.
        // transform_scene_position already maps that origin to Scene X=224;
        // its viewport and perspective eye must undergo the same -96 shift.
        const D3DVIEWPORT9 viewport = camera == 2 ? D3DVIEWPORT9{0,0,640,480,0,1}
            : camera == 3 ? D3DVIEWPORT9{20,4,408,472,0,1}
                          : D3DVIEWPORT9{32,16,384,448,0,1};
        const float cotangent = 1.0f / std::tan(0.5235987901687622f * 0.5f);
        D3DMATRIX view{};
        view._11 = view._44 = 1;
        view._22 = view._33 = -1;
        view._41 = -static_cast<float>(viewport.X * 2 + viewport.Width);
        view._42 = static_cast<float>(viewport.Y * 2 + viewport.Height);
        view._43 = viewport.Height * cotangent;
        D3DMATRIX projection{};
        projection._11 = cotangent * viewport.Height / viewport.Width;
        projection._22 = cotangent;
        projection._33 = 20000.0f / 19998.0f;
        projection._34 = 1;
        projection._43 = -2.0f * projection._33;
        float shake_x, shake_y;
        gfx_get_camera_shake(camera, shake_x, shake_y);
        projection._31 = 2.0f * shake_x / viewport.Width;
        projection._32 = -2.0f * shake_y / viewport.Height;
        const float raster_scale = gfx_render_scale();
        const D3DVIEWPORT9 raster_viewport{DWORD(viewport.X*raster_scale),DWORD(viewport.Y*raster_scale),
            DWORD(viewport.Width*raster_scale),DWORD(viewport.Height*raster_scale),0,1};
        dev->SetViewport(&raster_viewport);
        set_matrix(dev, D3DTS_VIEW, view);
        set_matrix(dev, D3DTS_PROJECTION, projection);
        dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(SpriteVertex));
        dev->SetViewport(&previous_viewport);
        set_matrix(dev, D3DTS_VIEW, previous_view);
        set_matrix(dev, D3DTS_PROJECTION, previous_projection);
    } else dev->DrawPrimitiveUP(D3DPT_TRIANGLESTRIP, 2, vertices, sizeof(SpriteVertex));
    manager->draw_count++;
    if(render_type==0xf)gfx_set_fog(false);
}

void anm_vm_native_position(const AnmVm* vm, float position[3])
{
    native_sprite_position(vm,position);
}

float anm_vm_rotation_z(AnmVm* vm)
{
    return total_rotation(vm)[2];
}

void anm_vm_scene_position(const AnmVm* vm, float position[3])
{
    scene_position(vm, position);
}

void anm_vm_corners(AnmVm* vm, float corners[4][2])
{
    // 481d20 leaves unsupported types untouched; type3 is unrotated here.
    const uint32_t type=(vm->flags2>>26)&31;
    if(type>3)return;
    float native[4][3];native_planar_corners(vm,type==1,native);
    for(int i=0;i<4;++i){corners[i][0]=native[i][0];corners[i][1]=native[i][1];}
}

// 478540 after 481d20: projection UVs are in the original fixed 640x480 plane.
static void update_corner_uv(AnmVm* vm) {
    // Both native sites use a stack-local array; 404d00 does not initialize it.
    float corners[4][2];
    anm_vm_corners(vm,corners);
    for(int i=0;i<4;++i) {
        vm->uv[i][0]=corners[i][0]/640.0f;
        vm->uv[i][1]=corners[i][1]/480.0f;
        if(vm->uv[i][0]<0)vm->uv[i][0]=0;
        if(vm->uv[i][1]<0)vm->uv[i][1]=0;
    }
}

// sub_4781e0：读 VM 脚本变量（id 映射见 anm.h 注释）。
uint32_t anm_vm_get_var(AnmVm* vm, uint32_t id)
{
    switch (id)
    {
    case 10000: return vm->frame_counter;
    case 0x2711: return *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(vm) + 0x4a8);
    case 0x2712: return *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(vm) + 0x4ac);
    case 0x2713: return *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(vm) + 0x4b0);
    case 0x2714: return static_cast<uint32_t>(*reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(vm) + 0x4b4));
    case 0x2715: return static_cast<int32_t>(*reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(vm) + 0x4b8));
    case 0x2716: return static_cast<int32_t>(*reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(vm) + 0x4bc));
    case 0x2717: return static_cast<int32_t>(*reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(vm) + 0x4c0));
    case 0x2718: return *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(vm) + 0x4d0);
    case 0x2719: return *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(vm) + 0x4d4);
    case 0x272b: return static_cast<uint32_t>(*reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(vm) + 0x4d8));
    case 0x272c: return static_cast<int32_t>(*reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(vm) + 0x4dc));
    case 0x272d: return *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(vm) + 0x4e0);
    case 0x2731: return static_cast<uint32_t>(*reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(vm) + 0x4c4));
    case 0x2732: return static_cast<int32_t>(*reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(vm) + 0x4c8));
    case 0x2733: return static_cast<int32_t>(*reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(vm) + 0x4cc));
    case 10022: {
        const uint32_t range = *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(vm) + 0x4e0);
        return range == 0 ? 0 : anm_random_u32() % range; // 4615a0
    }
    default: return id;
    }
}

// sub_478480：写 VM 脚本变量地址；mask bit0 表示把 id 当作变量编号解析。
uint32_t* anm_vm_var_ptr(AnmVm* vm, uint32_t* id, uint8_t mask)
{
    if ((mask & 1) == 0)
        return id;
    switch (*id)
    {
    case 10000: return &vm->frame_counter;
    case 0x2711: return reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(vm) + 0x4a8);
    case 0x2712: return reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(vm) + 0x4ac);
    case 0x2713: return reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(vm) + 0x4b0);
    case 0x2718: return reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(vm) + 0x4d0);
    case 0x2719: return reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(vm) + 0x4d4);
    case 0x272d: return reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(vm) + 0x4e0);
    default: return id;
    }
}

// sub_477b00：设置 sprite（op 300）。直接读取资源的预整理 sprite 表，
// 把 UV/尺寸写进 VM。注意它不切换当前指令流（流由 VM 自己的脚本决定）。
// 原版参数 <0 时改用文字系统的字模 ANM（ascii.anm）取 sprite 0x120。
void anm_set_sprite(AnmVm* vm, AnmResource* res, int sprite)
{
    if (res == nullptr || res->file_data == nullptr)
        return;
    const AnmSpriteEntry& entry = res->sprites[sprite];
    vm->uv[0][0] = vm->uv[2][0] = entry.u0;
    vm->uv[1][0] = vm->uv[3][0] = entry.u1;
    vm->uv[0][1] = vm->uv[1][1] = entry.v0;
    vm->uv[2][1] = vm->uv[3][1] = entry.v1;
    vm->sprite_w = vm->rot_x = entry.width;
    vm->sprite_h = vm->rot_y = entry.height;
    std::memset(vm->matrix_src, 0, sizeof(vm->matrix_src));
    vm->matrix_src[0] = entry.width * 0.00390625f; // 477b00 / 004b9088: 1/256.
    vm->matrix_src[5] = entry.height * 0.00390625f;
    vm->matrix_src[10] = vm->matrix_src[15] = 1.0f;
    std::memcpy(vm->matrix_world, vm->matrix_src, sizeof(vm->matrix_world));
    std::memset(vm->texture_matrix,0,sizeof(vm->texture_matrix));
    vm->texture_matrix[0]=(entry.width/entry.texture_width)*entry.texture_scale_x;
    vm->texture_matrix[5]=(entry.height/entry.texture_height)*entry.texture_scale_y;
    vm->texture_matrix[10]=vm->texture_matrix[15]=1.0f;
    vm->texture = res->segment_textures[entry.segment_index];
    vm->sprite_index = sprite;
    vm->sprite_id = static_cast<uint16_t>(sprite);
    vm->flags2 |= 1u;
}

void anm_copy_game_region(AnmVm* target)
{
    AnmResource* resource = anm_manager()->resources[target->anm_table_index];
    const AnmSpriteEntry& sprite = resource->sprites[target->sprite_id];
    const RECT destination{static_cast<LONG>(sprite.x0), static_cast<LONG>(sprite.y0),
        static_cast<LONG>(sprite.x1 - 1), static_cast<LONG>(sprite.y1 - 1)};
    auto* texture = static_cast<IDirect3DTexture9*>(resource->segment_textures[sprite.segment_index]);
    if(texture==nullptr)return; // 4875ab.
    IDirect3DSurface9* surface;
    if(texture->GetSurfaceLevel(0,&surface)!=D3D_OK)return; // 4875d3.
    const RECT source{LONG(32*gfx_render_scale()),LONG(16*gfx_render_scale()),
                      LONG(416*gfx_render_scale())-1,LONG(464*gfx_render_scale())-1};
    const HRESULT copied=gfx_copy_game_surface(surface, destination, source);
    // 487580: copied pixels become opaque without changing the shared sprite geometry.
    if(copied==D3D_OK) {
        D3DLOCKED_RECT locked;
        surface->LockRect(&locked, &destination, 0);
        for (LONG y = 0; y < destination.bottom - destination.top; ++y) {
            auto* row = static_cast<uint8_t*>(locked.pBits) + y * locked.Pitch;
            for (LONG x = 0; x < destination.right - destination.left; ++x)
                row[x * 4 + 3] = 255;
        }
        surface->UnlockRect();
    }
    surface->Release();
}

void anm_queue_game_region(AnmVm* target) {
    auto* resource=anm_manager()->resources[target->anm_table_index];
    const auto& sprite=resource->sprites[target->sprite_id];
    for(auto& request:anm_manager()->copy_requests) {
        if(request.resource_index>=0)continue;
        request.resource_index=target->anm_table_index;
        request.segment_index=sprite.segment_index;
        request.source_x=int32_t(32*gfx_render_scale());
        request.source_y=int32_t(16*gfx_render_scale());
        request.source_width=int32_t(384*gfx_render_scale());
        request.source_height=int32_t(448*gfx_render_scale());
        request.destination_x=int32_t(sprite.x0);request.destination_y=int32_t(sprite.y0);
        request.destination_width=int32_t(sprite.width);request.destination_height=int32_t(sprite.height);
        break;
    }
}

bool anm_copy_pending() {return anm_manager()->copy_requests[0].resource_index>=0;}

void anm_process_copy_requests() {
    for(auto& request:anm_manager()->copy_requests) {
        if(request.resource_index<0)continue;
        auto* resource=anm_manager()->resources[request.resource_index];
        auto* texture=static_cast<IDirect3DTexture9*>(resource->segment_textures[request.segment_index]);
        // 4731fe/473237: empty texture or GetSurfaceLevel failure still clears this slot.
        if(texture) {
            anm_end_batch();
            IDirect3DSurface9* surface;
            if(texture->GetSurfaceLevel(0,&surface)==D3D_OK) {
                const RECT source{request.source_x,request.source_y,
                    request.source_x+request.source_width,request.source_y+request.source_height};
                const RECT destination{request.destination_x,request.destination_y,
                    request.destination_x+request.destination_width,request.destination_y+request.destination_height};
                if(gfx_copy_game_surface(surface,destination,source)==D3D_OK)
                    texture->AddDirtyRect(nullptr); // 4732ba..4732d8.
                surface->Release();
            }
        }
        request.resource_index=-1;
    }
}

static void set_vm_label(AnmVm* vm, int label)
{
    if (vm->callback_index == kLoadingTransitionCallback) app_label_loading_transition(vm, label);
    if(vm->callback_index==2)extra_charge_label(vm,label);
    vm->label = label;
}

// 488be0: a missing handle is a no-op; +598 lists this VM's direct children.
void anm_set_label(AnmVm* vm, int label)
{
    if (vm == nullptr) return;
    set_vm_label(vm, label);
    for (AnmVm* child = vm->child_head; child; child = child->sibling_next)
        set_vm_label(child, label);
}

void anm_interrupt(AnmVm* vm, int label)
{
    if (vm == nullptr) return;
    // 488c60 dispatches each label immediately before that VM's own script step.
    set_vm_label(vm, label);
    anm_vm_update_self(vm);
    for (AnmVm* child = vm->child_head; child; child = child->sibling_next) {
        set_vm_label(child, label);
        anm_vm_update_self(child);
    }
}

AnmVm* anm_find_child(AnmVm* vm, int script, int index)
{
    // 489140/489230 resolve the root handle before 4890b0 searches its children.
    if (vm == nullptr) return nullptr;
    for(AnmVm* child=vm->child_head;child;child=child->sibling_next) {
        if (script == -1 || static_cast<int16_t>(child->script_index) == script) {
            if (index == 0)
                return child;
            --index;
        }
        if (AnmVm* found = anm_find_child(child, script, index))
            return found;
        if (static_cast<int16_t>(vm->script_index) == -2 && child->sibling_next == nullptr)
            return child;
    }
    return nullptr;
}

// sub_41b430：VM 重置（清脚本状态、颜色、变换）。
void anm_vm_reset(AnmVm* vm)
{
    vm->flags2 = 3u;
    vm->script_cursor = -1;
    vm->script = nullptr;
    vm->local_slowdown = 0;
    vm->sprite_index = 0;
    vm->sprite_id = 0;
    vm->color = 0xffffffff;
    vm->color_alt = 0;
    vm->inherited_color = 0;
    vm->pos_x = 0.0f;
    vm->pos_y = 0.0f;
    vm->pos_z = 0.0f;
    vm->rot_z = 0.0f;
    vm->rot_a = vm->rot_b = 0.0f;
    vm->rot_x = 0.0f;
    vm->rot_y = 0.0f;
    vm->origin_x = vm->origin_y = 0.0f;
    // 41b430 clears both stored corners and automatic capture on reset.
    std::memset(vm->uv, 0, sizeof(vm->uv));
    vm->flags3 &= ~0x8000u;
    vm->uv_offset_u = vm->uv_offset_v = 0.0f;
    vm->uv_scale_u = vm->uv_scale_v = 1.0f;
    vm->uv_velocity_u = vm->uv_velocity_v = 0.0f;
    vm->scale_x = 1.0f;
    vm->scale_y = 1.0f;
    vm->scale_extra_x = vm->scale_extra_y = 1.0f;
    vm->scale_velocity_x = vm->scale_velocity_y = 0;
    std::memset(vm->texture_matrix,0,sizeof(vm->texture_matrix));
    vm->draw_buffer=nullptr;vm->draw_buffer_size=0; // 41b430 clears the runtime tail.
    *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(vm) + 0x4d8) = 1.0f;
    *reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(vm) + 0x4dc) = 3.1415927410125732f;
    *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(vm) + 0x4e0) = 0x10000;
    std::memset(vm->matrix_world, 0, sizeof(vm->matrix_world));
    vm->matrix_world[0] = 1.0f;
    vm->matrix_world[5] = 1.0f;
    vm->matrix_world[10] = 1.0f;
    vm->matrix_world[15] = 1.0f;
}

AnmVm* anm_vm_alloc_raw(AnmResource* res)
{
    AnmVm* vm = static_cast<AnmVm*>(calloc(1, sizeof(AnmVm)));
    anm_vm_reset(vm);
    vm->anm_index = static_cast<int32_t>(res->index);
    vm->anm_table_index = static_cast<int32_t>(res->index);
    return vm;
}

AnmVm* anm_vm_alloc(AnmResource* res)
{
    AnmManager* manager = anm_manager();
    anm_lock();
    AnmVmPoolSlot* slot = manager->free_vm_slots;
    if (slot != nullptr) {
        manager->free_vm_slots = slot->next_free;
        slot->next_free = nullptr;
        slot->vm = {};
        anm_vm_reset(&slot->vm);
        slot->vm.anm_index = slot->vm.anm_table_index = static_cast<int32_t>(res->index);
        slot->vm.handle_mask = slot->index;
        slot->occupied = 1;
        anm_unlock();
        return &slot->vm;
    }
    anm_unlock();
    AnmVm* vm = anm_vm_alloc_raw(res);
    vm->handle_mask = kAnmHeapSlot;
    return vm;
}

void anm_manage_vm(AnmVm* vm, AnmVm** owner_slot)
{
    anm_lock(); // Port ownership links share the native VM pool/queue critical section.
    if (vm->owner_slot != nullptr) *vm->owner_slot = nullptr;
    vm->owner_slot = owner_slot;
    if (owner_slot != nullptr) *owner_slot = vm;
    unlink_independent(vm);
    if(owner_slot==nullptr && vm->parent==nullptr) {
        vm->independently_managed=1;vm->independent_prev=g_independent_tail;
        if(g_independent_tail)g_independent_tail->independent_next=vm;
        else g_independent_head=vm;
        g_independent_tail=vm;
    }
    anm_unlock();
}

void anm_set_tree_visible(AnmVm* vm, bool visible) {
    if (visible) vm->flags2 |= 2u;
    else vm->flags2 &= ~2u;
    for (AnmVm* child = vm->child_head; child; child = child->sibling_next)
        anm_set_tree_visible(child, visible);
}

void anm_vm_delete(AnmVm* vm) {
    if (vm == nullptr || (vm->flags3 & 0x10000000u)) return;
    vm->flags3 = (vm->flags3 & ~0x100u) | 0x80u;
    for (AnmVm* child = vm->child_head; child; child = child->sibling_next)
        anm_vm_delete(child);
}

void anm_vm_retire(AnmVm*& slot)
{
    if (AnmVm* vm = slot) {
        anm_vm_delete(vm);
        anm_manage_vm(vm, nullptr);
        slot = nullptr;
    }
}

void anm_vm_free(AnmVm* vm)
{
    if (vm == nullptr)
        return;
    AnmVmPoolSlot* slot = pool_slot(vm);
    if (slot != nullptr) anm_lock();
    unlink_independent(vm);
    if(vm->callback_index==7)extra_maple_free(vm);
    if(vm->callback_index==2)extra_charge_free(vm);
    if(vm->callback_index==3)extra_lightning_free(vm);
    if (vm->owner_slot != nullptr) *vm->owner_slot = nullptr;
    while(vm->child_head)anm_vm_free(vm->child_head);
    unlink_child(vm);
    if (vm->handle != 0) unlink_queued_vm(vm);
    std::free(vm->draw_buffer); // 41b6f0, after callback/queue teardown.
    if (slot != nullptr) {
        vm->draw_buffer = nullptr;
        vm->draw_buffer_size = 0;
        vm->script_cursor = -1;
        vm->handle = 0;
        slot->occupied = 0;
        slot->next_free = g_manager->free_vm_slots;
        g_manager->free_vm_slots = slot;
        anm_unlock();
    } else {
        std::free(vm);
    }
}

// 407420: replace script state with the resource template. Queue links and owner
// slots are port bookkeeping; keep them while clearing script callbacks/parents.
void anm_vm_bind_script(AnmVm* vm, AnmResource* res, int script_id)
{
    if(vm->callback_index==2)extra_charge_free(vm);
    if(vm->callback_index==3)extra_lightning_free(vm);
    // Child ownership was formerly tracked by the allocation table, outside
    // the script template. Keep it across a template copy just like queue links.
    AnmVm* child_head=vm->child_head;
    unlink_child(vm);
    AnmVm* independent_prev=vm->independent_prev;
    AnmVm* independent_next=vm->independent_next;
    const uint32_t independently_managed=vm->independently_managed;
    const float x = vm->extra_x, y = vm->extra_y, z = vm->extra_z;
    const uint32_t handle = vm->handle, mask = vm->handle_mask, queue = vm->node_flags;
    AnmVm* next = vm->queue_next;
    AnmVm** owner = vm->owner_slot;
    void* node_next = vm->node_next;
    void* node_prev = vm->node_prev;
    *vm = *anm_vm_at(res, script_id);
    // 407420 zeros +544..60b and copies only the template prefix through +543.
    // Neither an old allocation nor a template allocation is carried across.
    vm->draw_buffer=nullptr;vm->draw_buffer_size=0;
    vm->child_head=child_head;
    vm->independent_prev=independent_prev;vm->independent_next=independent_next;
    vm->independently_managed=independently_managed;
    vm->extra_x = x; vm->extra_y = y; vm->extra_z = z;
    vm->handle = handle; vm->handle_mask = mask;
    vm->node_flags = queue; vm->node_self = vm;
    vm->node_next = node_next; vm->node_prev = node_prev;
    vm->queue_next = next; vm->owner_slot = owner;
    vm->time = 0;
    vm->expr_stack_a2 = 0;
    vm->script_previous = -1;
    vm->script_latch=0;
    vm->interp_flags = 1;
    vm->elapsed_previous=-1;vm->elapsed=0;vm->elapsed_fraction=0;
    vm->elapsed_latch=0;vm->elapsed_flags=1;
}

void anm_vm_set_script(AnmVm* vm, AnmResource* res, int script_id)
{
    // 477d60 is the raw embedded-VM entry, not a 407420 template copy.
    const AnmScriptEntry* script=nullptr;
    for (uint32_t i = 0; i < res->script_count; ++i)
        if (res->scripts[i].id == script_id)
            script = &res->scripts[i];
    if(script==nullptr || script->stream==nullptr || res->upload_state!=0) {
        std::memset(vm,0,sizeof(*vm));
        return;
    }
    vm->script=script;
    vm->script_index=script_id;
    vm->anm_index=vm->anm_table_index=static_cast<int32_t>(res->index);
    vm->flags2&=~0x1800u;
    vm->flags3=(vm->flags3&~0x10000u)|0x20000u;
    vm->script_cursor = 0;
    if((vm->elapsed_flags&1u)==0){vm->elapsed_latch=0;vm->elapsed_flags|=1u;}
    vm->elapsed_previous=-1;vm->elapsed=0;vm->elapsed_fraction=0;
    if((vm->interp_flags&1u)==0){vm->script_latch=0;vm->interp_flags|=1u;}
    vm->script_previous=-1;
    vm->time = 0;
    vm->expr_stack_a2 = 0;
    vm->flags2 &= ~1u;
    anm_vm_update_self(vm);
    ++anm_manager()->raw_script_count;
    if((vm->flags3&0x30000u)==0x20000u)
        vm->flags3=(vm->flags3&~0x20000u)|0x10000u;
}

void anm_set_layer(AnmVm* vm,int layer)
{
    // 4066b0: changing to a playfield layer preserves the coordinate-scale mode.
    vm->draw_layer=layer;
    vm->flags3&=~0x300000u;
    if(layer>=3 && layer<=19)vm->flags3|=0x100000u;
    else if(layer>=20 && layer<=23)vm->flags3|=0x200000u;
    if((layer>=20 && layer<=32) || (layer>=37 && layer<=45))
        vm->flags3=(vm->flags3&~0x1800000u)|0x400000u;
}

// —— 插值器（原版块结构，sub_405aa0 / sub_406750 / sub_47c960） ——
// 1 分量块：+0x00 起始值，+0x04 结束值（type 7/0x11 当增量），
//   +0x08/+0x0c hermite A/B，+0x10 当前值，+0x14 上次帧号，+0x18 帧计数，
//   +0x1c 累计时间，+0x20 复位，+0x24 flags(bit0)，+0x28 持续时间，+0x2c 类型。
// 3 分量块（旋转/位置）：+0x00/+0x04/+0x08 起始值，+0x0c..+0x14 结束值（type 7/0x11 当增量），
//   +0x18..+0x20 hermite A，+0x24..+0x2c hermite B，+0x30..+0x38 当前值，
//   +0x3c 上次帧号，+0x40 帧计数，+0x44 累计时间，+0x48 复位，+0x4c flags(bit0 初始完成)，
//   +0x50 持续时间，+0x54 类型（7 每帧累加 / 0x11 双向累加 / 8 hermite / 其它线性缓动）。
// 2 分量块（缩放）：同样的字段整体前移 0x14 字节（+0x28 last / +0x2c frame / +0x30 time /
//   +0x34 reset / +0x38 flags / +0x3c duration / +0x40 type）。
float easing_ratio(uint32_t type, float current, float duration)
{
    // 402fb0 / jump table 4035d8: 1..3 accelerate (powers 2..4),
    // 4..6 decelerate (powers 2..4). These IDs also drive STD/ECL movement.
    if (duration == 0.0f)
        return 1.0f;
    const float t = current / duration;
    const float u = 1.0f - t;
    switch (type)
    {
    case 1: return t * t;
    case 2: {
        // 403005 rounds the square before the third SSE multiplication.
        volatile float square=t*t;
        return square*t;
    }
    case 3: return t * t * t * t;
    case 4: {
        // 402ff6 rounds MULSS before SUBSS; an x87 return may otherwise
        // keep the square extended until the caller stores the result.
        volatile float square=u*u;
        return 1.0f-square;
    }
    case 5: return 1.0f - u * u * u;
    case 6: return 1.0f - u * u * u * u;
    case 9:case 10:case 11: {
        const float x=t+t<1.0f?t+t:2.0f-(t+t);
        float power=x*x;
        if(type>=10)power*=x;
        if(type==11)power*=x;
        return t+t<1.0f?power*0.5f:(2.0f-power)*0.5f;
    }
    case 12:case 13:case 14: {
        const float x=t+t<1.0f?1.0f-(t+t):(t+t)-1.0f;
        float power=x*x;
        if(type>=13)power*=x;
        if(type==14)power*=x;
        return t+t<1.0f?0.5f-power*0.5f:power*0.5f+0.5f;
    }
    case 15:return 0.0f;
    case 16:return 1.0f;
    case 18:return float(std::sin(double((t*3.1415927410125732f)*0.5f)));
    case 19:return 1.0f-float(std::sin(double((t*3.1415927410125732f)*0.5f+1.5707963705062866f)));
    case 20: {
        const float sine=float(std::sin(double(((t+t)*3.1415927410125732f)*0.5f)));
        return t+t<1.0f?sine*0.5f:(1.0f-sine)*0.5f+0.5f;
    }
    case 21:
        if(t+t<1.0f)return (1.0f-float(std::sin(double(((t+t)*3.1415927410125732f)*0.5f+1.5707963705062866f))))*0.5f;
        return float(std::sin(double((((t+t)-1.0f)*3.1415927410125732f)*0.5f)))*0.5f+0.5f;
    case 22:case 23:case 24:case 25:case 26:
    case 27:case 28:case 29:case 30:case 31: {
        // 402fb0's five overshoot curves and their reversed counterparts.
        static const float curve[5][4]={
            {0.25f,0.5625f,0.1111111119389534f,0.8888888955116272f},
            {0.30000001192092896f,0.4899999797344208f,0.18367348611354828f,0.8163264989852905f},
            {0.3499999940395355f,0.42249995470046997f,0.28994083404541016f,0.7100591659545898f},
            {0.3799999952316284f,0.38440001010894775f,0.3756503462791443f,0.6243496537208557f},
            {0.4000000059604645f,0.36000001430511475f,0.4444444477558136f,0.5555555820465088f}};
        const float* c=curve[(type-22)%5];
        const float x=(type>=27?u:t)-c[0];
        const float value=(x*x/c[1]-c[2])/c[3];
        return type>=27?1.0f-value:value;
    }
    default: return t;
    }
}

static void interpolation_clock(int32_t& previous, int32_t& frame, float& time)
{
    previous = frame;
    // sub_402a80 / sub_406750 的全局速度分支。
    if (stage::g_speed_scale > .99f && stage::g_speed_scale < 1.01f) {
        ++frame;
        time += 1;
    } else {
        time += stage::g_speed_scale;
        frame = static_cast<int32_t>(time);
    }
}

void interp_eval3(uint8_t* base, float out[3])
{
    float* f = reinterpret_cast<float*>(base);
    int32_t* i = reinterpret_cast<int32_t*>(base);
    int32_t duration = i[20];
    uint32_t type = static_cast<uint32_t>(i[21]);

    if (duration >= 1)
    {
        if (i[18] != 0)
            i[18] = 0;
        interpolation_clock(i[15], i[16], f[17]);
        if (i[16] >= duration)
        {
            if ((i[19] & 1) == 0)
            {
                i[18] = 0;
                i[19] |= 1;
            }
            i[16] = duration;
            i[15] = duration - 1;
            f[17] = static_cast<float>(duration);
            i[20] = 0;
            if (type == 7 || type == 0x11)
                std::memcpy(out, f, sizeof(float) * 3);
            else
                std::memcpy(out, f + 3, sizeof(float) * 3);
            return;
        }
    }
    else if (duration == 0)
    {
        if (type == 7 || type == 0x11)
            std::memcpy(out, f, sizeof(float) * 3);
        else
            std::memcpy(out, f + 3, sizeof(float) * 3);
        return;
    }

    if (type == 7)
    {
        f[0] += f[3];
        f[1] += f[4];
        f[2] += f[5];
        std::memcpy(out, f, sizeof(float) * 3);
    }
    else if (type == 0x11)
    {
        f[0] += f[9];
        f[1] += f[10];
        f[2] += f[11];
        f[9] += f[3];
        f[10] += f[4];
        f[11] += f[5];
        std::memcpy(out, f, sizeof(float) * 3);
    }
    else if (type == 8)
    {
        float t = f[17] / static_cast<float>(duration);
        float t1 = t - 1.0f;
        float h1 = t1 * t1 * (t + t + 1.0f);
        float h2 = t1 * t * t;
        float h3 = t * t * (3.0f - (t + t));
        float h4 = (1.0f - t) * (1.0f - t) * t;
        out[0] = f[3] * h3 + f[0] * h1 + f[6] * h4 + f[9] * h2;
        out[1] = f[4] * h3 + f[1] * h1 + f[7] * h4 + f[10] * h2;
        out[2] = f[5] * h3 + f[2] * h1 + f[8] * h4 + f[11] * h2;
    }
    else
    {
        float t = easing_ratio(type, f[17], static_cast<float>(duration));
        out[0] = (f[3] - f[0]) * t + f[0];
        out[1] = (f[4] - f[1]) * t + f[1];
        out[2] = (f[5] - f[2]) * t + f[2];
    }
    f[12] = out[0];
    f[13] = out[1];
    f[14] = out[2];
}

// 47cc50: floating-point scalar interpolation (motion, rotation, ECL tasks).
float interp_eval1(uint8_t* base)
{
    float* f = reinterpret_cast<float*>(base);
    int32_t* i = reinterpret_cast<int32_t*>(base);
    int32_t duration = i[10];
    uint32_t type = static_cast<uint32_t>(i[11]);

    if (duration >= 1)
    {
        if (i[8] != 0)
            i[8] = 0;
        interpolation_clock(i[5], i[6], f[7]);
        if (i[6] >= duration)
        {
            if ((i[9] & 1) == 0)
            {
                i[8] = 0;
                i[9] |= 1;
            }
            i[6] = duration;
            i[5] = duration - 1;
            f[7] = static_cast<float>(duration);
            i[10] = 0;
            return (type == 7 || type == 0x11) ? f[0] : f[1];
        }
    }
    else if (duration == 0)
    {
        return (type == 7 || type == 0x11) ? f[0] : f[1];
    }

    if (type == 7)
    {
        f[0] += f[1];
        f[4] = f[0];
        return f[0];
    }
    if (type == 0x11)
    {
        f[0] += f[3];
        f[3] += f[1];
        f[4] = f[0];
        return f[0];
    }
    if (type == 8)
    {
        float t = f[7] / static_cast<float>(duration);
        float t1 = t - 1.0f;
        float h1 = t1 * t1 * (t + t + 1.0f);
        float h2 = t1 * t * t;
        float h3 = t * t * (3.0f - (t + t));
        float h4 = (1.0f - t) * (1.0f - t) * t;
        f[4] = f[1] * h3 + f[0] * h1 + f[2] * h4 + f[3] * h2;
        return f[4];
    }
    float t = easing_ratio(type, f[7], static_cast<float>(duration));
    f[4] = (f[1] - f[0]) * t + f[0];
    return f[4];
}

// 47cf40: alpha endpoints/current values are integers; only the clock is float.
static int32_t alpha_interp_eval(uint8_t* base)
{
    auto* i=reinterpret_cast<int32_t*>(base);
    auto* f=reinterpret_cast<float*>(base);
    const int duration=i[10],type=i[11];
    if(duration>0) {
        i[8]=0;interpolation_clock(i[5],i[6],f[7]);
        if(i[6]>=duration) {
            if((i[9]&1)==0){i[8]=0;i[9]|=1;}
            i[5]=duration-1;i[6]=duration;f[7]=float(duration);i[10]=0;
        }
    }
    if(i[10]==0)return type==7 || type==17?i[0]:i[1];
    if(type==7){i[0]+=i[1];i[4]=i[0];}
    else if(type==17){i[0]+=i[3];i[3]+=i[1];i[4]=i[0];}
    else if(type==8) {
        const float t=f[7]/float(duration),u=t-1.0f;
        i[4]=int32_t(t*t*(3.0f-(t+t))*float(i[1])+
            u*u*(t+t+1.0f)*float(i[0])+
            (1.0f-t)*(1.0f-t)*t*float(i[2])+u*t*t*float(i[3]));
    } else i[4]=int32_t(easing_ratio(type,f[7],float(duration))*float(i[1]-i[0])+float(i[0]));
    return i[4];
}

// 47d120/47c750: RGB interpolation truncates each delta before adding its
// integer start, then writes the low byte without clamping overshoot curves.
void color_interp_apply(uint8_t* base, uint32_t* color)
{
    auto* i=reinterpret_cast<int32_t*>(base);
    auto* f=reinterpret_cast<float*>(base);
    const int duration=i[20],type=i[21];
    if(duration>0) {
        i[18]=0;interpolation_clock(i[15],i[16],f[17]);
        if(i[16]>=duration) {
            if((i[19]&1)==0){i[18]=0;i[19]|=1;}
            i[15]=duration-1;i[16]=duration;f[17]=float(duration);i[20]=0;
        }
    }
    int channel[3];
    if(i[20]==0)for(int c=0;c<3;++c)channel[c]=i[(type==7 || type==17?0:3)+c];
    else {
        const float t=f[17]/float(duration),u=t-1.0f;
        const float ratio=easing_ratio(type,f[17],float(duration));
        for(int c=0;c<3;++c) {
            if(type==7){i[c]+=i[3+c];channel[c]=i[c];}
            else if(type==17){i[c]+=i[9+c];i[9+c]+=i[3+c];channel[c]=i[c];}
            else if(type==8)channel[c]=int32_t(float(i[3+c])*(t*t*(3.0f-(t+t))))+
                int32_t(float(i[6+c])*((1.0f-t)*(1.0f-t)*t))+
                int32_t(float(i[9+c])*(u*t*t))+int32_t(float(i[c])*(u*u*(t+t+1.0f)));
            else channel[c]=int32_t(float(i[3+c]-i[c])*ratio)+i[c];
            i[12+c]=channel[c];
        }
    }
    *color=(*color&0xff000000u)|(uint32_t(uint8_t(channel[2]))<<16)|
        (uint32_t(uint8_t(channel[1]))<<8)|uint8_t(channel[0]);
}

void interp_eval2(uint8_t* base, float out[2])
{
    float* f = reinterpret_cast<float*>(base);
    int32_t* i = reinterpret_cast<int32_t*>(base);
    int32_t duration = i[15];
    uint32_t type = static_cast<uint32_t>(i[16]);

    if (duration >= 1)
    {
        if (i[13] != 0)
            i[13] = 0;
        interpolation_clock(i[10], i[11], f[12]);
        if (i[11] >= duration)
        {
            if ((i[14] & 1) == 0)
            {
                i[13] = 0;
                i[14] |= 1;
            }
            i[11] = duration;
            i[10] = duration - 1;
            f[12] = static_cast<float>(duration);
            i[15] = 0;
            if (type == 7 || type == 0x11)
                std::memcpy(out, f, sizeof(float) * 2);
            else
                std::memcpy(out, f + 2, sizeof(float) * 2);
            return;
        }
    }
    else if (duration == 0)
    {
        if (type == 7 || type == 0x11)
            std::memcpy(out, f, sizeof(float) * 2);
        else
            std::memcpy(out, f + 2, sizeof(float) * 2);
        return;
    }

    if (type == 7)
    {
        f[0] += f[2];
        f[1] += f[3];
        std::memcpy(out, f, sizeof(float) * 2);
    }
    else if (type == 0x11)
    {
        f[0] += f[6];
        f[1] += f[7];
        f[6] += f[2];
        f[7] += f[3];
        std::memcpy(out, f, sizeof(float) * 2);
    }
    else if (type == 8)
    {
        float t = f[12] / static_cast<float>(duration);
        float t1 = t - 1.0f;
        float h1 = t1 * t1 * (t + t + 1.0f);
        float h2 = t1 * t * t;
        float h3 = t * t * (3.0f - (t + t));
        float h4 = (1.0f - t) * (1.0f - t) * t;
        out[0] = f[2] * h3 + f[0] * h1 + f[4] * h4 + f[6] * h2;
        out[1] = f[3] * h3 + f[1] * h1 + f[5] * h4 + f[7] * h2;
    }
    else
    {
        float t = easing_ratio(type, f[12], static_cast<float>(duration));
        out[0] = (f[2] - f[0]) * t + f[0];
        out[1] = (f[3] - f[1]) * t + f[1];
    }
    f[8] = out[0];
    f[9] = out[1];
}

// sub_478580：ANM 脚本解释器。
// 指令流：vm->script->stream（= 段基址 + script offset），游标 vm->script_cursor；
// 执行条件 instr->time <= (int)vm->time，执行后 cursor += instr->length。
bool anm_execute_script(AnmVm* vm)
{
    if (vm->script == nullptr)
        return false;

    // sub_478580 开头（LAB_00478806/LAB_0047885e）：label 非 0 时在当前脚本流里找
    // type 5 且 payload(float) == label 的指令，把游标设到该指令并清 label 与
    // flags2 的 0x4000 位；没有精确入口时使用脚本中的 label -1。
    if (vm->label != 0)
    {
        uint32_t offset = 0;
        int32_t destination = -1;
        int32_t fallback = -1;
        for (;;)
        {
            const AnmInstr* instr = reinterpret_cast<const AnmInstr*>(
                vm->script->stream + offset);
            if (instr->type == 0xffff)
                break;
            const int32_t instr_label = *reinterpret_cast<const int32_t*>(
                reinterpret_cast<const uint8_t*>(instr) + 8);
            if (instr->type == 5) {
                if (instr_label == vm->label) {
                    destination = static_cast<int32_t>(offset);
                    break;
                }
                if (instr_label == -1) fallback = static_cast<int32_t>(offset);
            }
            offset += instr->length;
        }
        if (destination < 0) destination = fallback;
        vm->label = 0;
        vm->flags2 &= ~0x4000u;
        if (destination >= 0) {
            const auto* entry = reinterpret_cast<const AnmInstr*>(vm->script->stream + destination);
            vm->saved_cursor = vm->script_cursor;
            vm->saved_time = static_cast<int32_t>(vm->time);
            vm->script_cursor = destination + entry->length;
            vm->expr_stack_a2 = static_cast<float>(entry->time);
            vm->time = static_cast<uint32_t>(entry->time);
            vm->flags2 |= 1u;
        }
    }

    while (vm->script_cursor >= 0)
    {
        if (vm->script == nullptr)
            return false;
        const AnmInstr* instr = reinterpret_cast<const AnmInstr*>(
            vm->script->stream + vm->script_cursor);
        if (instr->time > static_cast<int32_t>(vm->time))
            break;

        const uint16_t length = instr->length;
        const uint8_t* bytes = reinterpret_cast<const uint8_t*>(instr);
        const uint8_t* payload = bytes + sizeof(AnmInstr);
        // AnmInstr = {u16 type; u16 length; i16 time; u16 param_mask}，参数从 +8 起；
        // 参数表达式由 param_mask（+6）决定。
        const uint16_t mask = instr->param_mask;

        switch (instr->type)
        {
        case 1:  // delete
            vm->flags2 &= ~1u;
            vm->script_cursor = -1;
            return true; // 47b851 -> 47b827: this invocation returns 1.
        case 2:  // stop：停止脚本，保留当前图像
        case 0xffff:
            vm->script_cursor = -1;
            return false; // 47b861 -> 47b877: static does not return deletion.

        case 3:  // 等待中断；游标和脚本时间停在这条指令，插值仍继续
        case 4:
            if (instr->type == 4)
                vm->flags2 &= ~1u;
            vm->flags2 |= 0x4000u;
            // 478580 -> 409750: the wait subtracts one step; 405990 adds it
            // back after motion/interpolation, leaving the stream time held.
            if(stage::g_speed_scale>0.99f && stage::g_speed_scale<1.01f) {
                --vm->time;vm->expr_stack_a2-=1;
            } else {
                vm->expr_stack_a2-=stage::g_speed_scale;
                vm->time=uint32_t(int32_t(vm->expr_stack_a2));
            }
            return false;

        case 0:
        case 5:  // 中断入口；顺序执行只跳过标记
            vm->script_cursor += length;
            break;

        case 6:  // 0x4787c7 NEG：从脚本时钟减去等待帧数（插值器继续走）
        {
            uint32_t delta = *reinterpret_cast<const uint32_t*>(payload);
            if (mask & 1)
                delta = anm_vm_get_var(vm, delta);
            vm->time -= delta;
            vm->expr_stack_a2 -= static_cast<float>(delta);
            vm->script_cursor += length;
            break;
        }

        case 7:  // 从中断返回到原先等待位置和时间
            vm->script_cursor = vm->saved_cursor;
            vm->expr_stack_a2 = static_cast<float>(vm->saved_time);
            vm->time = static_cast<uint32_t>(vm->saved_time);
            break;

        case 100: // 0x64 赋值：payload[0..3] 变量 id，payload[4..7] 值
        {
            uint32_t value = *reinterpret_cast<const uint32_t*>(payload + 4);
            uint32_t id = *reinterpret_cast<const uint32_t*>(payload);
            if ((mask & 2) != 0)
                value = anm_vm_get_var(vm, value);
            uint32_t* target = anm_vm_var_ptr(vm, &id, mask);
            *target = value;
            vm->script_cursor += length;
            break;
        }

        case 101: case 103: case 105: case 107: case 109:
        {
            float* target = const_cast<float*>(reinterpret_cast<const float*>(payload));
            if (mask & 1)
                target = float_variable(vm, target);
            const float operand = float_argument(vm, payload, mask, 1);
            if (instr->type == 101) *target = operand;
            if (instr->type == 103) *target += operand;
            if (instr->type == 105) *target -= operand;
            if (instr->type == 107) *target *= operand;
            if (instr->type == 109) *target /= operand;
            vm->script_cursor += length;
            break;
        }
        case 102: case 104: case 106: case 108:
        {
            uint32_t id = *reinterpret_cast<const uint32_t*>(payload);
            uint32_t operand = *reinterpret_cast<const uint32_t*>(payload + 4);
            if (mask & 2)
                operand = anm_vm_get_var(vm, operand);
            int32_t* target = reinterpret_cast<int32_t*>(anm_vm_var_ptr(vm, &id, mask));
            if (instr->type == 102) *target += static_cast<int32_t>(operand);
            if (instr->type == 104) *target -= static_cast<int32_t>(operand);
            if (instr->type == 106) *target *= static_cast<int32_t>(operand);
            if (instr->type == 108) *target /= static_cast<int32_t>(operand);
            vm->script_cursor += length;
            break;
        }
        case 112: // 三参数整数加法，loading 用浮点变量转整数后设置亮度
        {
            uint32_t id = *reinterpret_cast<const uint32_t*>(payload);
            uint32_t left = *reinterpret_cast<const uint32_t*>(payload + 4);
            uint32_t right = *reinterpret_cast<const uint32_t*>(payload + 8);
            if (mask & 2) left = anm_vm_get_var(vm, left);
            if (mask & 4) right = anm_vm_get_var(vm, right);
            *anm_vm_var_ptr(vm, &id, mask) = left + right;
            vm->script_cursor += length;
            break;
        }
        case 113: // 三参数浮点加法（abcard12 记下并移动卡槽位置）
        case 115: // 三参数浮点减法
        case 117: // 三参数浮点乘法
        case 119: // 三参数浮点除法
        {
            float* target = const_cast<float*>(reinterpret_cast<const float*>(payload));
            if (mask & 1)
                target = float_variable(vm, target);
            const float left = float_argument(vm, payload, mask, 1);
            const float right = float_argument(vm, payload, mask, 2);
            if (instr->type == 113) *target = left + right;
            if (instr->type == 115) *target = left - right;
            if (instr->type == 117) *target = left * right;
            if (instr->type == 119) *target = left / right;
            vm->script_cursor += length;
            break;
        }

        case 118: // 三参数有符号整数除法（effect20的分段数计算）。
        {
            uint32_t id = *reinterpret_cast<const uint32_t*>(payload);
            int32_t left = *reinterpret_cast<const int32_t*>(payload + 4);
            int32_t right = *reinterpret_cast<const int32_t*>(payload + 8);
            if (mask & 2) left = static_cast<int32_t>(anm_vm_get_var(vm, left));
            if (mask & 4) right = static_cast<int32_t>(anm_vm_get_var(vm, right));
            *anm_vm_var_ptr(vm, &id, mask) = left / right;
            vm->script_cursor += length;
            break;
        }

        case 120: // 整数余数；effect47/142使用10022的有界随机整数。
        {
            uint32_t id = *reinterpret_cast<const uint32_t*>(payload);
            int32_t left = *reinterpret_cast<const int32_t*>(payload + 4);
            int32_t right = *reinterpret_cast<const int32_t*>(payload + 8);
            if (mask & 2) left = static_cast<int32_t>(anm_vm_get_var(vm, left));
            if (mask & 4) right = static_cast<int32_t>(anm_vm_get_var(vm, right));
            *anm_vm_var_ptr(vm, &id, mask) = left % right;
            vm->script_cursor += length;
            break;
        }
        case 121: {
            const float left=float_argument(vm,payload,mask,1),right=float_argument(vm,payload,mask,2);
            float* target=const_cast<float*>(reinterpret_cast<const float*>(payload));
            if(mask&1)target=float_variable(vm,target);
            *target=std::fmod(left,right);vm->script_cursor+=length;break;
        }
        case 122: {
            uint32_t id=*reinterpret_cast<const uint32_t*>(payload);
            uint32_t range=*reinterpret_cast<const uint32_t*>(payload+4);
            if(mask&2)range=anm_vm_get_var(vm,range);
            *anm_vm_var_ptr(vm,&id,mask)=range==0?0:anm_random_u32()%range;
            vm->script_cursor+=length;break;
        }
        case 124:
        case 125:
        {
            const float angle = float_argument(vm, payload, mask, 1);
            float* target = const_cast<float*>(reinterpret_cast<const float*>(payload));
            if (mask & 1) target = float_variable(vm, target);
            *target = instr->type == 124 ? std::sin(angle) : std::cos(angle);
            vm->script_cursor += length;
            break;
        }
        case 130: // 47d470：极坐标写两个独立变量。
        case 131: // 半径区间和随机角；原调用先取随机半径，再取随机角。
        {
            const float first = float_argument(vm, payload, mask, 2);
            const float second = float_argument(vm, payload, mask, 3);
            float angle = first, radius = second;
            if (instr->type == 131) {
                radius = (anm_random01() * 2.0f - 1.0f) * (second - first) + first;
                angle = (anm_random01() * 2.0f - 1.0f) * 3.1415927410125732f;
            }
            float* x = const_cast<float*>(reinterpret_cast<const float*>(payload));
            float* y = const_cast<float*>(reinterpret_cast<const float*>(payload + 4));
            if (mask & 1) x = float_variable(vm, x);
            if (mask & 2) y = float_variable(vm, y);
            polar_position(angle,radius,x,y);
            vm->script_cursor += length;
            break;
        }

        case 201: // sub_478480：计数变量先减1，大于0时跳回offset/time。
        {
            uint32_t id = *reinterpret_cast<const uint32_t*>(payload);
            --*anm_vm_var_ptr(vm, &id, mask);
            const int32_t count = mask & 1 ? anm_vm_get_var(vm, id) : id;
            if (count > 0) {
                vm->script_cursor = *reinterpret_cast<const int32_t*>(payload + 4);
                vm->time = *reinterpret_cast<const int32_t*>(payload + 8);
                vm->expr_stack_a2 = static_cast<float>(static_cast<int32_t>(vm->time));
            } else vm->script_cursor += length;
            break;
        }

        case 200: // 跳转：两个 int32，目标字节偏移与目标脚本时间
            vm->script_cursor = *reinterpret_cast<const int32_t*>(payload);
            vm->time = *reinterpret_cast<const int32_t*>(payload + 4);
            vm->expr_stack_a2 = static_cast<float>(static_cast<int32_t>(vm->time));
            break;

        case 202: // 整数相等时跳转；effect150/151 选择粒子所在层。
        case 204: // 整数不等时跳转；effect142随机选择纵向镜像。
        {
            uint32_t left = *reinterpret_cast<const uint32_t*>(payload);
            uint32_t right = *reinterpret_cast<const uint32_t*>(payload + 4);
            if (mask & 1) left = anm_vm_get_var(vm, left);
            if (mask & 2) right = anm_vm_get_var(vm, right);
            if (instr->type==202 ? left==right : left!=right) {
                vm->script_cursor = *reinterpret_cast<const int32_t*>(payload + 8);
                vm->time = *reinterpret_cast<const int32_t*>(payload + 12);
                vm->expr_stack_a2 = static_cast<float>(static_cast<int32_t>(vm->time));
            } else vm->script_cursor += length;
            break;
        }

        case 500: // sub_4888f0：创建依附于当前 VM 的独立脚本实例
        case 501: // 同上，param4=4，加入第二绘制队列
        case 502: // param4=2，第一绘制队列前端
        case 503: // param4=6，第二绘制队列前端
        case 505: // 第一队列子VM，执行初帧后另写+4e4/+4e8。
        {
            int32_t script_id = *reinterpret_cast<const int32_t*>(payload);
            if (mask & 1)
                script_id = static_cast<int32_t>(anm_vm_get_var(vm, script_id));
            AnmResource* res = anm_manager()->resources[vm->anm_index];
            AnmVm* child = anm_vm_alloc(res);
            anm_vm_bind_script(child, res, script_id);
            child->parent = vm;
            child->root = vm->root != nullptr ? vm->root : vm;
            child->flags3 = (child->flags3 & ~0x8000000u) | (vm->flags3 & 0x8000000u);
            child->node_flags = (instr->type == 501 || instr->type == 503 ? 4u : 0u) |
                                (instr->type == 502 || instr->type == 503 ? 2u : 0u);
            anm_vm_update(child);
            if (instr->type == 505) {
                float* position = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(child) + 0x4e4);
                position[0] = float_argument(vm, payload, mask, 1);
                position[1] = float_argument(vm, payload, mask, 2);
            }
            anm_queue_add(child);
            // 4888f0 links after initial execution, at the head of the parent's list.
            child->sibling_next=vm->child_head;
            if(vm->child_head)vm->child_head->sibling_prev=child;
            vm->child_head=child;
            vm->script_cursor += length;
            break;
        }

        case 508: { // 42af70 effect 1: charged particles driven by 405030.
            uint32_t effect=*reinterpret_cast<const uint32_t*>(payload);
            if(mask&1)effect=anm_vm_get_var(vm,effect);
            if(effect==1)extra_charge_start(vm);
            vm->script_cursor+=length;
            break;
        }
        case 509: // 原class66：复制直接父VM的脚本变量4a4..4e0。
            if (vm->parent != nullptr)
                std::memcpy(reinterpret_cast<uint8_t*>(vm) + 0x4a4,
                            static_cast<const uint8_t*>(vm->parent) + 0x4a4, 0x40);
            vm->script_cursor += length;
            break;

        case 504: // sub_488a40；pl00普通灵符script7每帧产生script12拖尾。
        case 506: // 同一独立发射，再用参数覆盖XY。
        {
            uint32_t script_id = *reinterpret_cast<const uint32_t*>(payload);
            if (mask & 1) script_id = anm_vm_get_var(vm, script_id);
            AnmResource* res = anm_manager()->resources[vm->anm_index];
            AnmVm* emitted = anm_vm_alloc(res);
            anm_vm_bind_script(emitted, res, script_id);
            emitted->draw_layer = vm->draw_layer;
            emitted->flags3 = (emitted->flags3 & ~0x8000000u) | 0x1000u | (vm->flags3 & 0x8000000u);
            emitted->extra_x = vm->extra_x;
            emitted->extra_y = vm->extra_y;
            emitted->extra_z = vm->extra_z;
            emitted->rot_a = vm->rot_a;
            emitted->rot_b = vm->rot_b;
            emitted->rot_z = vm->rot_z;
            float* position = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(emitted) + 0x4e4);
            std::memcpy(position, &vm->pos_x, 12);
            anm_vm_update(emitted);
            if (instr->type == 506) {
                position[0] = float_argument(vm, payload, mask, 1);
                position[1] = float_argument(vm, payload, mask, 2);
            }
            anm_queue_add(emitted);
            anm_manage_vm(emitted, nullptr);
            vm->script_cursor += length;
            break;
        }

        case 300: // 设置 sprite（原版 sub_477b00，参数 mask bit0 表示走表达式）
        case 301: // 479a5d: base + Rand32 % count，也消耗带 sprite callback 的随机数。
        {
            uint32_t sprite = *reinterpret_cast<const uint32_t*>(payload);
            if ((mask & 1) != 0)
                sprite = anm_vm_get_var(vm, sprite);
            if(instr->type==301) {
                uint32_t count=*reinterpret_cast<const uint32_t*>(payload+4);
                if(mask&2)count=anm_vm_get_var(vm,count);
                sprite+=anm_random_u32()%count;
            }
            vm->script_sprite_id = static_cast<uint16_t>(sprite);
            if (vm->sprite_callback == 1)
                sprite = stage::bullet_sprite_for_vm(vm, static_cast<int>(sprite));
            else if (vm->sprite_callback == 2 || vm->sprite_callback == 3)
                sprite = laser::sprite_for_vm(vm, static_cast<int>(sprite));
            vm->flags2 |= 1u;
            if (static_cast<int32_t>(sprite) < 0)
            {
                // 原版：参数为负时改用文字系统的字模 ANM，取 sprite 0x120。
                TextManager* text = text_manager();
                AnmResource* text_anm = text != nullptr
                    ? *reinterpret_cast<AnmResource**>(reinterpret_cast<uint8_t*>(text) + 0x19260)
                    : nullptr;
                anm_set_sprite(vm, text_anm, 0x120);
            }
            else
            {
                anm_set_sprite(vm, anm_manager()->resources[vm->anm_index],
                               static_cast<int>(sprite));
            }
            vm->script_cursor += length;
            break;
        }

        // 400 = 设置位置：3 个 float（原版 case 0x11）。flags2 bit0x400 时写到 +0x4e4
        // 的附加位移而不是 +0x30 的位置。
        case 400:
        {
            // Both 478580 case11 branches resolve Z/Y/X before writing XYZ.
            float values[3];
            for(int axis=2;axis>=0;--axis)values[axis]=float_argument(vm,payload,mask,axis);
            if ((vm->flags2 & 0x400) != 0)
            {
                float* extra = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(vm) + 0x4e4);
                extra[0] = values[0];
                extra[1] = values[1];
                extra[2] = values[2];
            }
            else
            {
                vm->pos_x = values[0];
                vm->pos_y = values[1];
                vm->pos_z = values[2];
            }
            vm->script_cursor += length;
            break;
        }

        // 401 = 设置旋转：3 个 float 写 +0x3c/+0x40/+0x44（原版 case 0x12），flags2 |= 4。
        case 401:
        {
            // case12 writes each axis before resolving the next alias.
            vm->rot_a = float_argument(vm, payload, mask, 0);
            vm->rot_b = float_argument(vm, payload, mask, 1);
            vm->rot_z = float_argument(vm, payload, mask, 2);
            vm->flags2 |= 4u;
            vm->script_cursor += length;
            break;
        }

        // 402 = 设置缩放：2 个 float 写 +0x54/+0x58（原版 case 0x13），flags2 |= 8。
        case 402:
        {
            vm->scale_x = float_argument(vm, payload, mask, 0);
            vm->scale_y = float_argument(vm, payload, mask, 1);
            vm->flags2 |= 8u;
            vm->script_cursor += length;
            break;
        }

        case 407: // sub_405a00..405aa0：位置插值，duration/type/x/y/z
        case 420: // 47a82e: 起点、终点和两端切向量构成 Hermite 轨迹。
        case 433: // 同一个位置插值器，目标由angle/radius换算。
        {
            // case18/case32 resolve duration before any target operands.
            int32_t duration=*reinterpret_cast<const int32_t*>(payload);
            if(instr->type!=420 && (mask&1))duration=anm_vm_get_var(vm,duration);
            uint8_t* base = reinterpret_cast<uint8_t*>(vm) + 0x90;
            float* f = reinterpret_cast<float*>(base);
            int32_t* i = reinterpret_cast<int32_t*>(base);
            std::memset(base, 0, 0x58);
            const float* position=vm->flags2&0x400u?
                reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(vm)+0x4e4):&vm->pos_x;
            std::memcpy(f,position,3*sizeof(float));
            if(instr->type!=420)i[20]=duration;
            if(instr->type==420) {
                // 47a82e resolves start/end tangents, duration, then target Z/Y/X.
                // Keep this order for random expressions; pl00 also needs bit 8.
                for(int axis=0;axis<3;++axis)f[6+axis]=float_argument(vm,payload,mask,1+axis);
                for(int axis=0;axis<3;++axis)f[9+axis]=float_argument(vm,payload,mask,7+axis);
                i[20]=*reinterpret_cast<const int32_t*>(payload);
                if(mask&1)i[20]=anm_vm_get_var(vm,i[20]);
                for(int axis=2;axis>=0;--axis)f[3+axis]=float_argument(vm,payload,mask,4+axis);
            } else if (instr->type == 433) {
                const float radius = float_argument(vm, payload, mask, 3);
                const float angle = float_argument(vm, payload, mask, 2);
                polar_position(angle,radius,f+3,f+4);
                f[5] = 0;
            } else {
                for(int axis=2;axis>=0;--axis)f[3+axis]=float_argument(vm,payload,mask,2+axis);
            }
            i[15] = -1;
            i[19] = 1;
            i[21] = instr->type==420?8:*reinterpret_cast<const int32_t*>(payload+4);
            vm->script_cursor += length;
            break;
        }

        case 429: // UV缩放，原+0x6c/+0x70。
            vm->uv_scale_u = float_argument(vm, payload, mask, 0);
            vm->uv_scale_v = float_argument(vm, payload, mask, 1);
            vm->flags2 |= 0x10;
            vm->script_cursor += length;
            break;

        case 430: // sub_47d500，UV缩放的二分量插值块+0x280。
        {
            uint8_t* base = reinterpret_cast<uint8_t*>(vm) + 0x280;
            auto* f = reinterpret_cast<float*>(base);
            auto* i = reinterpret_cast<int32_t*>(base);
            std::memset(base, 0, 0x44);
            f[0] = vm->uv_scale_u;
            f[1] = vm->uv_scale_v;
            f[2] = float_argument(vm, payload, mask, 2);
            f[3] = float_argument(vm, payload, mask, 3);
            i[10] = -1;
            i[14] = 1;
            const int duration = *reinterpret_cast<const int32_t*>(payload);
            i[15] = mask & 1 ? anm_vm_get_var(vm, duration) : duration;
            i[16] = payload[4];
            vm->flags2 |= 0x10;
            vm->script_cursor += length;
            break;
        }

        case 415: // sub_47d8d0：每帧角速度
        {
            // 478580 case20 reads Z, Y, X before 47d8d0 writes XYZ.
            const float z = float_argument(vm, payload, mask, 2);
            const float y = float_argument(vm, payload, mask, 1);
            const float x = float_argument(vm, payload, mask, 0);
            float* angular = reinterpret_cast<float*>(reinterpret_cast<uint8_t*>(vm) + 0x48);
            angular[0] = x;
            angular[1] = y;
            angular[2] = z;
            vm->flags3 |= 0x4000000u;
            vm->script_cursor += length;
            break;
        }

        case 416: { // 478580 case21 reads Y, X before 47d8b0 writes XY.
            const float y=float_argument(vm,payload,mask,1);
            const float x=float_argument(vm,payload,mask,0);
            vm->scale_velocity_x=x;
            vm->scale_velocity_y=y;
            vm->flags3|=0x4000000u;
            vm->script_cursor+=length;
            break;
        }

        case 418: // 47b2b4: capture the current native corners once.
            update_corner_uv(vm);
            vm->script_cursor+=length;
            break;
        case 419: { // 47b337: expression-capable low bit selects automatic capture.
            uint32_t value=*reinterpret_cast<const uint32_t*>(payload);
            if(mask&1)value=anm_vm_get_var(vm,value);
            vm->flags3=(vm->flags3&~0x8000u)|((value&1u)<<15);
            vm->script_cursor+=length;
            break;
        }

        case 302: // flags2 的渲染类型位 0x7c000000 = value << 26
        {
            uint32_t value = *reinterpret_cast<const uint32_t*>(payload);
            vm->flags2 = (vm->flags2 & ~0x7c000000u) | ((value << 26) & 0x7c000000u);
            vm->script_cursor += length;
            break;
        }

        case 303: // flags2 bit5..8 = value（原版 case 2）
        {
            uint32_t value = *reinterpret_cast<const uint32_t*>(payload);
            vm->flags2 = (vm->flags2 & ~0x1e0u) | ((value << 5) & 0x1e0u);
            vm->script_cursor += length;
            break;
        }

        case 304: { // 4066b0: layer, coordinate origin, then default coordinate scale.
            anm_set_layer(vm,*reinterpret_cast<const int32_t*>(payload));
            vm->script_cursor += length;
            break;
        }

        case 305: // 原版深度写入开关（不控制雾）。
            vm->flags2 = (vm->flags2 & ~0x2000u) | ((payload[0] & 1u) << 13);
            vm->script_cursor += length;
            break;

        case 306: // 478580 case5: compensate direct STD camera moves.
            vm->flags2 = (vm->flags2 & ~0x8000u) | ((payload[0] & 1u) << 15);
            vm->script_cursor += length;
            break;

        case 436: // 原class53：局部原点偏移。
            vm->origin_x = float_argument(vm, payload, mask, 0);
            vm->origin_y = float_argument(vm, payload, mask, 1);
            vm->script_cursor += length;
            break;

        case 307: // flags3 bit0x1000
            vm->flags3 = (vm->flags3 & ~0x1000u) |
                         ((static_cast<uint32_t>(payload[0]) << 12) & 0x1000u);
            vm->script_cursor += length;
            break;

        case 308: // 原case7：水平镜像；st01enm脚本1/3/6。
            vm->scale_x = -vm->scale_x;
            vm->flags2 = (vm->flags2 ^ 0x800u) | 8u;
            vm->script_cursor += length;
            break;

        case 309: // 原case8：垂直镜像。
            vm->scale_y = -vm->scale_y;
            vm->flags2 = (vm->flags2 ^ 0x1000u) | 8u;
            vm->script_cursor += length;
            break;

        case 310: // HUD命/Bomb格：独立绘制开关，原版 case 9
            vm->flags2 = (vm->flags2 & ~1u) | (payload[0] & 1u);
            vm->script_cursor += length;
            break;

        case 311: // flags3 bit0x2000
            vm->flags3 = (vm->flags3 & ~0x2000u) |
                         ((*reinterpret_cast<const uint32_t*>(payload) << 13) & 0x2000u);
            vm->script_cursor += length;
            break;

        case 312: // sub_47d910：U/V地址，0 wrap、1 clamp、2 mirror
        {
            uint32_t u = *reinterpret_cast<const uint32_t*>(payload);
            uint32_t v = *reinterpret_cast<const uint32_t*>(payload + 4);
            if (mask & 1) u = anm_vm_get_var(vm, u);
            if (mask & 2) v = anm_vm_get_var(vm, v);
            vm->flags3 = (vm->flags3 & ~15u) | ((u & 3u) << 2) | (v & 3u);
            vm->script_cursor += length;
            break;
        }

        case 315:
            vm->flags3=(vm->flags3&~0x8000000u)|((uint32_t(payload[0])<<27)&0x8000000u);
            vm->script_cursor+=length;break;
        case 313: // flags3 混合位 0x1c00000 = value << 22
        {
            uint32_t value = *reinterpret_cast<const uint32_t*>(payload);
            if ((mask & 1) != 0)
                value = anm_vm_get_var(vm, value);
            vm->flags3 = (vm->flags3 & ~0x1c00000u) | ((value << 22) & 0x1c00000u);
            vm->script_cursor += length;
            break;
        }

        case 403: // vm+0x527（颜色 A 字节）字节写入（原版 case 0x14）
            *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(vm) + 0x527) = payload[0];
            vm->script_cursor += length;
            break;

        case 404: // 颜色三字节（原版 case 0x15：+0x526/+0x525/+0x524）
        {
            uint8_t* raw_color = reinterpret_cast<uint8_t*>(vm) + 0x524;
            for (int i = 0; i < 3; ++i)
            {
                uint32_t value = *reinterpret_cast<const uint32_t*>(payload + i * 4);
                if (mask & (1u << i)) value = anm_vm_get_var(vm, value);
                raw_color[2 - i] = static_cast<uint8_t>(value);
            }
            vm->script_cursor += length;
            break;
        }

        case 405: // vm+0x52b（第二套颜色的 A 字节，原版 case 0x16）
            *reinterpret_cast<uint8_t*>(reinterpret_cast<uint8_t*>(vm) + 0x52b) = payload[0];
            vm->script_cursor += length;
            break;

        case 406: // 第二套颜色三字节（原版 case 0x17：+0x52a/+0x529/+0x528）
        {
            uint8_t* raw_color = reinterpret_cast<uint8_t*>(vm) + 0x528;
            raw_color[2] = payload[0];
            raw_color[1] = payload[4];
            raw_color[0] = payload[8];
            vm->script_cursor += length;
            break;
        }

        case 421: // flags2 0xc00000/0x3000000 两个字节（原版 case 0x26）
        {
            uint16_t v0 = *reinterpret_cast<const uint16_t*>(payload);
            uint16_t v1 = *reinterpret_cast<const uint16_t*>(payload + 2);
            vm->flags2 = (vm->flags2 & ~0xc00000u) | ((static_cast<uint32_t>(v0) << 22) & 0xc00000u);
            vm->flags2 = (vm->flags2 & ~0x3000000u) | ((static_cast<uint32_t>(v1) << 24) & 0x3000000u);
            vm->script_cursor += length;
            break;
        }

        case 423: // flags2 bit0xe0000
            vm->flags2 = (vm->flags2 & ~0xe0000u) |
                         ((static_cast<uint32_t>(payload[0]) << 17) & 0xe0000u);
            vm->script_cursor += length;
            break;

        case 425:
        case 426:
            (instr->type == 425 ? vm->uv_velocity_u : vm->uv_velocity_v) =
                float_argument(vm, payload, mask, 0);
            vm->flags3 |= 0x4000000u;
            vm->script_cursor += length;
            break;

        case 427: // 478580 class 0x2c/0x2d: interpolate scroll velocity, not offset.
        case 428:
        {
            // Resolve the target before the duration, as in the native dispatch.
            const float target = float_argument(vm, payload, mask, 2);
            int32_t duration = *reinterpret_cast<const int32_t*>(payload);
            if (mask & 1) duration = anm_vm_get_var(vm, duration);
            uint8_t* base = reinterpret_cast<uint8_t*>(vm) +
                            (instr->type == 427 ? 0x34c : 0x37c);
            auto* f = reinterpret_cast<float*>(base);
            auto* i = reinterpret_cast<int32_t*>(base);
            i[10] = duration; // 41f600
            f[2] = f[3] = 0; // 429a70 / 429a60: Hermite tangents
            i[11] = *reinterpret_cast<const int32_t*>(payload + 4); // raw mode
            f[0] = instr->type == 427 ? vm->uv_velocity_u : vm->uv_velocity_v;
            f[1] = target;
            // 41f5d0 resets the clock, preserving current value and timer flags.
            if (!(i[9] & 1)) { i[8] = 0; i[9] |= 1; }
            i[5] = -1;
            i[6] = 0;
            f[7] = 0;
            vm->script_cursor += length;
            break;
        }

        case 431: // flags3 bit0x400
            vm->flags3 = (vm->flags3 & ~0x400u) |
                         ((static_cast<uint32_t>(payload[0]) << 10) & 0x400u);
            vm->script_cursor += length;
            break;

        case 439: // 原版近距alpha开关及距离参数，不经过表达式取值
            vm->flags3 = (vm->flags3 & ~0x40000000u) |
                         ((*reinterpret_cast<const uint32_t*>(payload) << 30) & 0x40000000u);
            vm->near_alpha_start = *reinterpret_cast<const float*>(payload + 4);
            vm->near_alpha_end = *reinterpret_cast<const float*>(payload + 8);
            vm->script_cursor += length;
            break;

        case 437: // flags3 bit0x70
            vm->flags3 = (vm->flags3 & ~0x70u) |
                         ((*reinterpret_cast<const uint32_t*>(payload) << 4) & 0x70u);
            vm->script_cursor += length;
            break;

        case 438: // 478580 class55：直接选坐标原点，不改变图层或缩放模式。
            vm->flags3=(vm->flags3&~0x300000u)|((uint32_t(payload[0])<<20)&0x300000u);
            vm->script_cursor+=length;
            break;

        case 314: { // 478580 class13: rotate local position by the root's Z angle.
            uint32_t value=*reinterpret_cast<const uint32_t*>(payload);
            if(mask&1)value=anm_vm_get_var(vm,value);
            vm->flags3=(vm->flags3&~0x2000000u)|((value<<25)&0x2000000u);
            vm->script_cursor+=length;break;
        }

        case 424: // 原case0x29：运动学调用方按切线设置Z角。
            vm->flags3 = (vm->flags3 & ~0x200u) | ((static_cast<uint32_t>(payload[0]) & 1u) << 9);
            vm->script_cursor += length;
            break;

        case 507: // flags3 bit0x40000
            vm->flags3 = (vm->flags3 & ~0x40000u) |
                         ((static_cast<uint32_t>(payload[0]) << 18) & 0x40000u);
            vm->script_cursor += length;
            break;

        case 606: // 渲染类型 0x14（原版 case 0x49）
            vm->flags2 = (vm->flags2 & 0xd3ffffffu) | 0x50000000u;
            vm->rot_x = vm->sprite_w = *reinterpret_cast<const float*>(payload);
            vm->rot_y = vm->sprite_h = *reinterpret_cast<const float*>(payload + 4);
            vm->script_cursor += length;
            break;

        case 604: // sub_481210 -> 482c10：径向渐变实心圆，半径/分段数。
        case 605: // sub_481210 -> 482e70：无贴图线圆，半径/分段数。
        {
            vm->flags2 = instr->type == 604 ? (vm->flags2 & 0xc7ffffffu) | 0x44000000u
                                           : (vm->flags2 & 0xcbffffffu) | 0x48000000u;
            vm->rot_x = float_argument(vm, payload, mask, 0);
            uint32_t segments = *reinterpret_cast<const uint32_t*>(payload + 4);
            if (mask & 2) segments = anm_vm_get_var(vm, segments);
            vm->frame_counter = segments;
            vm->script_cursor += length;
            break;
        }

        case 614: // sub_482810：梯度三角形的宽/高。
            vm->flags2 = (vm->flags2 & 0xf3ffffffu) | 0x70000000u;
            vm->rot_x = vm->sprite_w = float_argument(vm, payload, mask, 0);
            vm->rot_y = vm->sprite_h = float_argument(vm, payload, mask, 1);
            vm->script_cursor += length;
            break;

        case 611: // 47b4a6 -> 481210 -> 483060：无贴图圆环，半径/线宽/分段数。
        {
            vm->flags2 = (vm->flags2 & 0xcfffffffu) | 0x4c000000u;
            vm->rot_x = float_argument(vm, payload, mask, 0);
            vm->rot_y = float_argument(vm, payload, mask, 1);
            uint32_t segments = *reinterpret_cast<const uint32_t*>(payload + 8);
            if (mask & 4) segments = anm_vm_get_var(vm, segments);
            vm->frame_counter = segments;
            vm->script_cursor += length;
            break;
        }

        case 608: // 渲染类型 0x16（原版 case 0x4b）
            vm->flags2 = (vm->flags2 & 0xdbffffffu) | 0x58000000u;
            vm->rot_x = vm->sprite_w = *reinterpret_cast<const float*>(payload);
            vm->rot_y = vm->sprite_h = *reinterpret_cast<const float*>(payload + 4);
            vm->script_cursor += length;
            break;

        // 410 = 旋转插值器（原版 case 0x1b）：payload[0..3] 持续时间（mask bit0 走变量）、
        // payload[4..7] 类型、payload[8..19] 三个结束值（mask bit4/8/0x10 表示该值走表达式）。
        case 410:
        {
            uint8_t* base = reinterpret_cast<uint8_t*>(vm) + 0x170;
            float* f = reinterpret_cast<float*>(base);
            int32_t* i = reinterpret_cast<int32_t*>(base);
            uint32_t duration = *reinterpret_cast<const uint32_t*>(payload);
            if ((mask & 1) != 0)
                duration = anm_vm_get_var(vm, duration);
            const uint32_t type = *reinterpret_cast<const uint32_t*>(payload + 4);
            f[0] = vm->rot_a;
            f[1] = vm->rot_b;
            f[2] = vm->rot_z;
            f[3] = *reinterpret_cast<const float*>(payload + 8);
            f[4] = *reinterpret_cast<const float*>(payload + 12);
            f[5] = *reinterpret_cast<const float*>(payload + 16);
            f[6] = f[7] = f[8] = 0.0f;
            f[9] = f[10] = f[11] = 0.0f;
            f[12] = f[13] = f[14] = 0.0f;
            i[15] = -1;
            i[16] = 0;
            f[17] = 0.0f;
            i[18] = 0;
            i[19] |= 1;
            i[20] = static_cast<int32_t>(duration);
            i[21] = static_cast<int32_t>(type);
            vm->flags2 |= 4u;
            vm->script_cursor += length;
            break;
        }

        // 412 = 缩放插值器（原版 case 0x1d → sub_4614b0）：payload[0..3] 持续时间、
        // payload[4] 类型、payload[8..15] 两个结束值（mask bit2/bit3 表示走表达式）。
        case 412:
        {
            uint8_t* base = reinterpret_cast<uint8_t*>(vm) + 0x1f8;
            float* f = reinterpret_cast<float*>(base);
            int32_t* i = reinterpret_cast<int32_t*>(base);
            uint32_t duration = *reinterpret_cast<const uint32_t*>(payload);
            if ((mask & 1) != 0)
                duration = anm_vm_get_var(vm, duration);
            const uint32_t type = payload[4];
            f[0] = vm->scale_x;
            f[1] = vm->scale_y;
            f[2] = float_argument(vm, payload, mask, 2);
            f[3] = float_argument(vm, payload, mask, 3);
            f[4] = f[5] = f[6] = f[7] = 0.0f;
            f[8] = f[9] = 0.0f;
            i[10] = -1;
            i[11] = 0;
            f[12] = 0.0f;
            i[13] = 0;
            i[14] |= 1;
            i[15] = static_cast<int32_t>(duration);
            i[16] = static_cast<int32_t>(type);
            vm->flags2 |= 8u;
            vm->script_cursor += length;
            break;
        }

        // 409 = 设置 alpha 插值器（原版 case 0x1a → sub_406630）：
        // payload[0..3] 持续时间、payload[4] 类型、payload[8] 结束 alpha 字节；
        // 起始 alpha 取 VM 当前颜色的 A 字节。
        case 409:
        case 414:
        {
            const bool alt = instr->type == 414;
            uint8_t* base = reinterpret_cast<uint8_t*>(vm) + (alt ? 0x31c : 0x140);
            int32_t* i = reinterpret_cast<int32_t*>(base);
            uint32_t duration = *reinterpret_cast<const uint32_t*>(payload);
            if ((mask & 1) != 0)
                duration = anm_vm_get_var(vm, duration);
            uint32_t type = payload[4];
            uint32_t end = payload[8];
            if ((mask & 4) != 0)
                end = anm_vm_get_var(vm, end);
            const int start = ((alt ? vm->color_alt : vm->color) >> 24) & 0xff;
            i[2] = 0;
            i[3] = 0;
            i[5] = -1;
            i[6] = 0;
            i[7] = 0;
            if((i[9]&1)==0){i[8]=0;i[9]|=1;}
            i[10] = static_cast<int32_t>(duration);
            i[11] = static_cast<int32_t>(type);
            i[0] = start;
            i[1] = uint8_t(end);
            if (alt && (vm->flags2 & 0xe0000u) == 0)
                vm->flags2 = (vm->flags2 & ~0xc0000u) | 0x20000u;
            vm->script_cursor += length;
            break;
        }

        // 408 = 第一套颜色插值器（原版 case 0x19 → sub_47d790，块在 vm+0xe8）。
        // payload：+0 持续时间、+4 类型、+8 结束 R、+0xc 结束 G、+0x10 结束 B；
        // mask bit0/bit2/bit3/bit4 分别表示该参数走变量。
        case 408:
        case 413:
        {
            const bool alt = (instr->type == 413);
            uint8_t* base = reinterpret_cast<uint8_t*>(vm) + (alt ? 0x2c4 : 0xe8);
            float* f = reinterpret_cast<float*>(base);
            int32_t* i = reinterpret_cast<int32_t*>(base);
            uint32_t duration = *reinterpret_cast<const uint32_t*>(payload);
            if ((mask & 1) != 0)
                duration = anm_vm_get_var(vm, duration);
            const uint32_t type = payload[4];
            uint32_t r = *reinterpret_cast<const uint32_t*>(payload + 8);
            if ((mask & 4) != 0)
                r = anm_vm_get_var(vm, r);
            uint32_t g = *reinterpret_cast<const uint32_t*>(payload + 12);
            if ((mask & 8) != 0)
                g = anm_vm_get_var(vm, g);
            uint32_t b = *reinterpret_cast<const uint32_t*>(payload + 16);
            if ((mask & 0x10) != 0)
                b = anm_vm_get_var(vm, b);
            const uint32_t cur = alt ? vm->color_alt : vm->color;
            i[0] = cur & 0xff;
            i[1] = (cur >> 8) & 0xff;
            i[2] = (cur >> 16) & 0xff;
            i[3] = uint8_t(b);
            i[4] = uint8_t(g);
            i[5] = uint8_t(r);
            f[6] = f[7] = f[8] = 0.0f;
            f[9] = f[10] = f[11] = 0.0f;
            i[15] = -1;
            i[16] = 0;
            f[17] = 0.0f;
            if((i[19]&1)==0){i[18]=0;i[19]|=1;}
            i[20] = static_cast<int32_t>(duration);
            i[21] = static_cast<int32_t>(type);
            vm->script_cursor += length;
            break;
        }

        case 600:
        case 601:
        case 602:
        case 609:
        case 610:
        {
            const uint32_t shape = instr->type == 600 ? 9 : instr->type == 601 ? 0xd :
                instr->type == 602 ? 0xe : instr->type == 609 ? 0x18 : 0x19;
            vm->flags2 = (vm->flags2 & 0x83ffffffu) | (shape << 26);
            const uint32_t count = *reinterpret_cast<const uint32_t*>(payload);
            const uint32_t allocated=mask&1?anm_vm_get_var(vm,count):count;
            // 405d40 replaces the pointer without freeing its predecessor or changing I0.
            vm->draw_buffer_size=allocated*(instr->type>=609?0x30u:0x38u);
            vm->draw_buffer=std::malloc(vm->draw_buffer_size);
            vm->script_cursor += length;
            break;
        }

        case 603: // 原case0x46 / sub_47b380：无贴图矩形，尺寸+0x74/+0x78。
            vm->flags2 = (vm->flags2 & 0xc3ffffffu) | 0x40000000u;
            vm->rot_x = float_argument(vm, payload, mask, 0);
            vm->rot_y = float_argument(vm, payload, mask, 1);
            vm->sprite_w = vm->rot_x;
            vm->sprite_h = vm->rot_y;
            vm->script_cursor += length;
            break;

        default:
            vm->script_cursor += length;
            break;
        }
    }
    return false;
}

void anm_mark_resource_vms(int index)
{
    // 488da0 marks both queues; A0b/A22 retire them in their normal traversal.
    const AnmResource* resource=anm_manager()->resources[index];
    if(!resource)return;
    for (void* head : {anm_manager()->queue_head, anm_manager()->queue_head2})
        for (auto* vm = static_cast<AnmVm*>(head); vm != nullptr;
             vm = static_cast<AnmVm*>(vm->node_next))
            if (vm->anm_index == static_cast<int32_t>(resource->index) ||
                vm->anm_table_index == static_cast<int32_t>(resource->index))
                vm->flags3 = (vm->flags3 & ~0x100u) | 0x80u;
}

void anm_release_resource(int index)
{
    AnmResource* resource = anm_manager()->resources[index];
    if (resource == nullptr) return; // 486fe0: fixed-slot release includes empty slots.
    anm_mark_resource_vms(index);
    for (uint32_t i = 0; i < resource->segment_count; ++i)
        if (resource->segment_textures[i])
            static_cast<IDirect3DTexture9*>(resource->segment_textures[i])->Release();
    std::free(resource->segment_textures);
    std::free(resource->sprites);
    std::free(resource->scripts);
    for(uint32_t i=0;i<resource->segment_count;++i)std::free(resource->segments[i].external_data);
    std::free(resource->segments);
    std::free(resource->vms);
    std::free(resource->file_data);
    std::free(resource);
    anm_manager()->resources[index] = nullptr;
}

void anm_delete_independent(int resource_index)
{
    for(AnmVm* vm=g_independent_head;vm;) {
        AnmVm* next=vm->independent_next;
        if (vm->anm_index == resource_index || vm->anm_table_index == resource_index) anm_vm_free(vm);
        vm=next;
    }
}

// 478580: execute the script, interpolate, produce strip vertices, then advance time.
bool anm_vm_update(AnmVm* vm)
{
    // owner推进的嵌入对象仍持整树；原托管VM的子节点各由自己的A22/A0b队列推进。
    if (!managed_vm(vm)) {
        for(AnmVm* child=vm->child_head;child;) {
            AnmVm* next=child->sibling_next;
            if (anm_vm_update(child))
                anm_vm_free(child);
            child=next;
        }
    }
    return anm_vm_update_self(vm);
}

static bool update_vm_scaled(AnmVm* vm)
{
    if (vm->callback_index == kLoadingTransitionCallback && app_update_loading_transition(vm))
        return true;
    if(vm->callback_index==3 && extra_lightning_update(vm)) {
        return true;
    }
    if(vm->callback_index==7 && extra_maple_update(vm)) {
        return true;
    }
    if(vm->callback_index==2 && extra_charge_update(vm)) {
        return true;
    }
    // 478580: stopped/deleted scripts bypass clocks, motion and interpolation.
    if (vm->script_cursor<0 || (vm->flags2&0x200000u)) return false;
    // 478580 increments +560 independently of ANM script time (+54c).
    // Charge particles use this age to start their second Hermite segment.
    if(vm->elapsed_latch>=1)vm->elapsed_latch=0;
    vm->elapsed_previous=vm->elapsed;
    if(stage::g_speed_scale>0.99f && stage::g_speed_scale<1.01f) {
        ++vm->elapsed;vm->elapsed_fraction+=1.0f;
    } else {
        vm->elapsed_fraction+=stage::g_speed_scale;
        vm->elapsed=int32_t(vm->elapsed_fraction);
    }
    // 4786c0..6e2: raw VMs pause after the elapsed clock; an interrupt bypasses it.
    if(vm->label==0 && (vm->flags3&0x30000u)==0x10000u &&
       stage_session()!=nullptr && (stage_session_flags()&2u))return false;
    if(anm_execute_script(vm))return true;
    if(vm->script_cursor<0)return false;

    // 47bce0 runs before interpolation; 415/416/425/426 share this flag.
    if (vm->flags3&0x4000000u) {
        const float dt=stage::g_speed_scale;
        const float* angular=reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(vm)+0x48);
        float* rotation=&vm->rot_a;
        for (int axis=0;axis<3;++axis) if (angular[axis]!=0) {
            float angle=rotation[axis]+angular[axis]*dt;
            int wraps=0;
            while(angle>3.1415927410125732f){angle-=6.2831854820251465f;if(wraps++>=0x21)break;}
            while(angle< -3.1415927410125732f){angle+=6.2831854820251465f;if(wraps++>=0x21)break;}
            rotation[axis]=angle;vm->flags2|=4;
        }
        if(vm->scale_velocity_x!=0){vm->scale_x+=vm->scale_velocity_x*dt;vm->flags2|=8;}
        if(vm->scale_velocity_y!=0){vm->scale_y+=vm->scale_velocity_y*dt;vm->flags2|=8;}
        if(vm->uv_velocity_u!=0) {
            vm->uv_offset_u+=vm->uv_velocity_u*dt;
            if(vm->uv_offset_u>=2)vm->uv_offset_u-=2;else if(vm->uv_offset_u<0)vm->uv_offset_u+=2;
        }
        if(vm->uv_velocity_v!=0) {
            vm->uv_offset_v+=vm->uv_velocity_v*dt;
            if(vm->uv_offset_v>=2)vm->uv_offset_v-=2;else if(vm->uv_offset_v<0)vm->uv_offset_v+=2;
        }
    }

    // 478580 tail: flags2 bit0x8000 folds the STD camera delta into +0x5f0..8.
    if (vm->flags2 & 0x8000u) stage_background_apply_camera_delta(vm);

    // 47b785: capture after camera delta, before color/transform interpolation.
    if(vm->flags3&0x8000u)update_corner_uv(vm);

    // sub_47c750：每帧从插值块把当前值算回 VM 字段（位置/旋转/缩放）。
    uint8_t* raw = reinterpret_cast<uint8_t*>(vm);
    if (*reinterpret_cast<int32_t*>(raw + 0x0e0) != 0)
    {
        float pos[3];
        interp_eval3(raw + 0x90, pos);
        float* position=vm->flags2&0x400u?reinterpret_cast<float*>(raw+0x4e4):&vm->pos_x;
        std::memcpy(position,pos,sizeof(pos));
    }
    if (*reinterpret_cast<int32_t*>(raw + 0x1c0) != 0)
    {
        float rot[3];
        interp_eval3(raw + 0x170, rot);
        vm->rot_a = rot[0];
        vm->rot_b = rot[1];
        vm->rot_z = rot[2];
        vm->flags2 |= 4u;
    }
    if (*reinterpret_cast<int32_t*>(raw + 0x234) != 0)
    {
        float scale[2];
        interp_eval2(raw + 0x1f8, scale);
        vm->scale_x = scale[0];
        vm->scale_y = scale[1];
        vm->flags2 |= 8u;
    }
    if (*reinterpret_cast<int32_t*>(raw + 0x2bc) != 0)
    {
        float scale[2];
        interp_eval2(raw + 0x280, scale);
        vm->uv_scale_u = scale[0];
        vm->uv_scale_v = scale[1];
        vm->flags2 |= 0x10u;
    }
    // alpha 插值块（vm+0x140，sub_47cf40）：算完写回颜色的 A 字节。
    if (*reinterpret_cast<int32_t*>(raw + 0x168) != 0)
    {
        const uint32_t alpha=uint8_t(alpha_interp_eval(raw+0x140));
        vm->color=(vm->color&0x00ffffffu)|(alpha<<24);
    }
    if (*reinterpret_cast<int32_t*>(raw + 0x344) != 0)
    {
        const uint32_t alpha=uint8_t(alpha_interp_eval(raw+0x31c));
        vm->color_alt=(vm->color_alt&0x00ffffffu)|(alpha<<24);
    }
    // 第一/第二套颜色插值块（vm+0xe8 / vm+0x2c4，sub_47d120）：算完写回 RGB 字节。
    if (*reinterpret_cast<int32_t*>(raw + 0x138) != 0)
        color_interp_apply(raw + 0xe8, &vm->color);
    if (*reinterpret_cast<int32_t*>(raw + 0x314) != 0)
        color_interp_apply(raw + 0x2c4, &vm->color_alt);
    // 47c750 updates velocities after 47bce0 has integrated this frame's UVs.
    // A zero duration leaves the old speed intact; negative durations keep
    // evaluating without advancing the clock, like native 41f640.
    if (*reinterpret_cast<int32_t*>(raw + 0x374) != 0)
        vm->uv_velocity_u = interp_eval1(raw + 0x34c);
    if (*reinterpret_cast<int32_t*>(raw + 0x3a4) != 0)
        vm->uv_velocity_v = interp_eval1(raw + 0x37c);
    update_world_strip(vm); // 47bef0 follows 47c750, before the script clock.
    // 478580 leaves +414 to sprite assignment and the actual drawing entries.
    // 405990 uses MOVSS/ADDSS here: the fractional accumulator is preserved.
    const float speed = stage::g_speed_scale;
    if(vm->script_latch>=1)vm->script_latch=0;
    vm->script_previous=static_cast<int32_t>(vm->time);
    if (speed > 0.99f && speed < 1.01f) {
        ++vm->time;vm->expr_stack_a2+=1;
    } else {
        vm->expr_stack_a2 += speed;
        vm->time = static_cast<uint32_t>(static_cast<int32_t>(vm->expr_stack_a2));
    }
    return false; // 47b877: normal interpolation/clock completion.
}

bool anm_vm_update_self(AnmVm* vm)
{
    // 478580 / 405bb0: inherit the root's slowdown unless bit40000 stops it.
    const float saved=stage::g_speed_scale;
    if(vm->flags3&0x800u)stage::g_speed_scale=1.0f;
    const AnmVm* root=vm;
    while(root->root && !(root->flags3&0x40000u))root=root->root;
    if(root->local_slowdown>0) {
        const __m128 speed=_mm_set_ss(saved);
        const __m128 scaled=_mm_sub_ss(speed,_mm_mul_ss(_mm_set_ss(root->local_slowdown),speed));
        stage::g_speed_scale=_mm_cvtss_f32(_mm_max_ss(_mm_setzero_ps(),scaled));
    }
    const bool ended=update_vm_scaled(vm);
    stage::g_speed_scale=saved;
    return ended;
}





