#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "../resources/anm_file.h"

// ANM 运行时（原版 th18.exe 里通称 AnmManager / AnmVm）。
// 本文件只放结构、枚举与已定位的原版函数地址；实现见 anm.cpp（P1）。
//
// 关键地址（均为 th18.exe 内偏移）：
//   sub_486880  anm_get(idx)            取/加载 ANM 资源，等待贴图上传完成
//   sub_4867e0  anm_load_resource       分配 0x13c 资源对象并调用加载
//   sub_4865b0  anm_load_file           读文件、解析段、外部贴图、分配 VM 数组
//   sub_486920  anm_upload_step         每次推进一段贴图上传（另一线程调用）
//   sub_486bc0  anm_upload_segment      单段贴图上传（D3DXCreateTexture + 像素拷贝）
//   sub_487580  anm_copy_surface        把外部 surface 区域拷进 ANM 贴图
//   sub_488260  anm_draw_layer(this, n) 按绘制层 n 遍历队列并逐个绘制
//   sub_481210  anm_draw_vm             按 VM 类型分派到具体绘制函数
//   sub_488350  anm_queue_add(&handle, vm) 把 VM 插入绘制队列，返回句柄
//   sub_488cf0  anm_vm_delete             标记动画树，等待所属队列回收
//   sub_478580  anm_execute_script     ANM 脚本解释器（13KB，见文件末尾说明）
//   sub_4885d0  anm_vm_free            释放 VM、归还对象池
//   sub_41b430  anm_vm_copy            VM 结构拷贝（0x60c 字节）
//   sub_488be0  anm_set_label(vm, id)    设置要等待的 label（解释器命中 op5 后清零）
//   sub_488c60  anm_set_label_float(vm, f) 同上，float 版本
//   sub_47e730  anm_flush_batch        提交当前顶点批次
//   sub_47d910  anm_setup_draw_state   设置纹理/FVF/采样状态

// 本层的指令流表。原版资源 +0x120 存脚本流，+0x11c 的 0x44 字节项是
// 独立的 sprite 表；两种编号不能混用。
struct AnmScriptEntry {
    int32_t id;               // script 编号（op 300 用它在表里找脚本）
    const uint8_t* stream;    // 指令流基址（段基址 + script offset）
    uint32_t segment_index;   // 所属段（贴图从 AnmResource::segment_textures 取）
};

// 486bc0: sprites occupy consecutive slots in segment/file order; file IDs are unused.
struct AnmSpriteEntry {
    uint32_t resource_index;
    uint32_t segment_index;
    uint32_t texture_key;
    float x0, y0, x1, y1;
    float texture_height, texture_width;
    float u0, v0, u1, v1;
    float height, width;
    float texture_scale_x, texture_scale_y;
};

// 一个 ANM 资源（原版 0x13c 字节）。管理器在全局对象的 +0x312072c + idx*4 处存指针。
struct AnmResource {
    uint32_t index;              // +0x000 资源编号（加载时传入）
    uint8_t  pad_004[8];         // +0x004 未用填充（原版 name 在 +0x00c）
    uint8_t  name[0xfc];         // +0x00c 名字缓冲区（FUN_0041b310 sprintf）
    uint8_t* file_data;          // +0x108 整份 ANM 文件数据
    uint8_t* vms;                // +0x10c 按资源内脚本顺序索引的初始 VM 模板
    uint32_t segment_count;      // +0x110
    uint32_t script_count;       // +0x114
    uint32_t sprite_count;       // +0x118
    AnmSpriteEntry* sprites;     // +0x11c 原版 0x44 字节/项，共享直接索引表
    void** segment_textures;     // +0x120 每段一个平台纹理句柄
    AnmSegment* segments;        // +0x124 段信息（原版 0x18 字节/段；本层用 AnmSegment）
    std::atomic<int32_t> upload_state; // +0x128 0 = idle; publishes completed textures and templates.
    AnmScriptEntry* scripts;     // +0x12c 本层已解析的脚本表
    uint8_t  pad_130[4];         // +0x130
    uint32_t ref_count;          // +0x134
    uint8_t  pad_138[4];         // +0x138
};
static_assert(offsetof(AnmResource, name) == 0x00c, "AnmResource::name");
static_assert(offsetof(AnmResource, file_data) == 0x108, "AnmResource::file_data");
static_assert(offsetof(AnmResource, segments) == 0x124, "AnmResource::segments");
static_assert(offsetof(AnmResource, ref_count) == 0x134, "AnmResource::ref_count");
static_assert(sizeof(AnmResource) == 0x13c, "AnmResource size");

// VM 绘制类型：取自 (vm->flags2 +0x534) >> 26 & 0x1f（sub_481210 的 switch）。
enum AnmVmRenderType : uint32_t {
    ANM_TYPE_00 = 0x00,  // 轴对齐 quad；不使用旋转角（47e8f0 + 47dce0）
    ANM_TYPE_01 = 0x01,  // 旋转 quad（sub_47ed50 + sub_47dce0）
    ANM_TYPE_02 = 0x02,  // 同 00（uVar3=0）
    ANM_TYPE_03 = 0x03,  // 同 01
    ANM_TYPE_04 = 0x04,  // sub_47f090 后 sub_47dce0
    ANM_TYPE_05 = 0x05,  // sub_47feb0，结束后把 4 个矩阵分量复位为 1.0
    ANM_TYPE_06 = 0x06,  // sub_47f530
    ANM_TYPE_07 = 0x07,  // 距离雾/透明度衰减（用 DAT_004cd5dc 雾参数）
    ANM_TYPE_08 = 0x08,  // 主精灵绘制 sub_480160
    ANM_TYPE_09 = 0x09,  // sub_480f70
    ANM_TYPE_0B = 0x0b,  // sub_4810d0（带贴图槽切换）
    ANM_TYPE_0C = 0x0c,
    ANM_TYPE_0D = 0x0d,
    ANM_TYPE_0E = 0x0e,
    ANM_TYPE_0F = 0x0f,  // 阴影/叠加：切 blend 后走 sub_480160
    ANM_TYPE_10 = 0x10,  // 单 quad（sub_481d90）
    ANM_TYPE_11 = 0x11,  // 曲线/线（sub_482c10）
    ANM_TYPE_12 = 0x12,  // sub_482e70
    ANM_TYPE_13 = 0x13,  // 无贴图单色圆环（611 -> sub_483060）
    ANM_TYPE_14 = 0x14,  // sub_482b40
    ANM_TYPE_15 = 0x15,  // sub_482b40
    ANM_TYPE_16 = 0x16,  // sub_482b40
    ANM_TYPE_18 = 0x18,  // sub_480a50
    ANM_TYPE_19 = 0x19,  // sub_480a50
    ANM_TYPE_1A = 0x1a,  // sub_482590
    ANM_TYPE_1B = 0x1b,  // sub_482170
    ANM_TYPE_1C = 0x1c,  // sub_482810
};

// 一个 ANM 实例（原版 0x60c 字节）。字段语义按反编译读写位置整理；
// 未确认的偏移保留原偏移号，避免后续实现时靠猜。
struct AnmVm {
    int32_t  saved_time;         // +0x000 op5 中断前的脚本时间，op7 恢复
    float    uv_offset_u;       // +0x004 本层保存原版+0x7c的UV偏移，避免与sprite_w重叠
    float    uv_offset_v;       // +0x008 本层保存原版+0x80的UV偏移
    float    uv_scale_u;        // +0x00c 本层保存原版+0x6c的UV缩放
    float    uv_scale_v;        // +0x010 本层保存原版+0x70的UV缩放
    int32_t  saved_cursor;       // +0x014 op5 中断前的指令位置
    int32_t  draw_layer;         // +0x018 绘制层号（sub_482260 按它过滤）
    int32_t  anm_index;          // +0x01c 所属 ANM 资源编号
    int32_t  anm_table_index;    // +0x020 管理器资源表下标
    int32_t  script_index;       // +0x024 当前 script
    int32_t  sprite_index;       // +0x028 当前 sprite（sub_478580 用它索引指令流）
    int32_t  script_cursor;      // +0x02c 当前指令字节偏移；-1 = 脚本结束（sub_478580）
    float    pos_x;              // +0x030
    float    pos_y;              // +0x034
    float    pos_z;              // +0x038
    float    rot_a;              // +0x03c 旋转角 x（op 401 写，sub_478580 case 0x12）
    float    rot_b;              // +0x040 旋转角 y
    float    rot_z;              // +0x044 主旋转
    uint8_t  pad_048[0x0c];      // +0x048
    float    scale_x;            // +0x054
    float    scale_y;            // +0x058
    float    scale_extra_x;      // +0x05c 原版第二套X缩放
    float    scale_extra_y;      // +0x060 原版第二套Y缩放
    float    scale_velocity_x;   // +0x064
    float    scale_velocity_y;   // +0x068
    uint8_t  pad_06c[4];         // +0x06c UV scale lives at +00c in the port.
    uint8_t  pad_070[0x04];      // +0x070
    float    rot_x;              // +0x074 图元宽/圆半径（611）
    float    rot_y;              // +0x078 图元高/圆环线宽（611）
    // +0x07c 原版未用；本层存当前精灵像素尺寸（绘制 quad 的半宽高）。
    float    sprite_w;           // +0x07c
    float    sprite_h;           // +0x080
    float    origin_x;          // +0x084 op436：精灵局部原点偏移（缩放/旋转之前减去）。
    float    origin_y;          // +0x088
    uint8_t  pad_08c[0xa8];      // +0x08c
    uint32_t ref_count;          // +0x134
    uint8_t  pad_138[0x5c];      // +0x138
    uint32_t flags;              // +0x194 位 0x100/0x200/0x400/0x800/0x1000/0x1800
    uint8_t  pad_198[0x214];     // +0x198
    float    uv[4][2];          // +0x3ac TL, TR, BL, BR; 418/419 use native pixels.
    float    uv_velocity_u;      // +0x3cc op425，sub_47bce0每帧积分
    float    uv_velocity_v;      // +0x3d0 op426
    float    matrix_src[16];     // +0x3d4 变换源（16 float）
    float    matrix_world[16];   // +0x414 传给 GfxWorld 的世界矩阵
    float    texture_matrix[16]; // +0x454 477b00's Texture0 source matrix
    int32_t  label;              // +0x494 等待的 label（sub_488be0 写入，解释器命中 op5 后清零）
    // +0x498 原版未用；本层存当前脚本表项（op 300 设置，绘制时取段号/贴图）。
    const AnmScriptEntry* script; // +0x498
    float    local_slowdown;     // +0x49c port storage for native +0x5c4 (callback_object here)
    uint16_t sprite_id;          // +0x4a0 sprite 编号（short）
    uint16_t script_sprite_id;  // +0x4a2 op300回调映射前的精灵号
    uint32_t frame_counter;      // +0x4a4 脚本变量 10000；圆形图元分段数
    uint8_t  pad_4a8[0x48];      // +0x4a8
    float    screen_corners[4][3]; // +0x4f0 47dce0 writes before viewport rejection
    uint32_t elapsed_flags;     // +0x520 port storage for native +0x570 (node_flags here)
    // 颜色：字节 B@0x524 G@0x525 R@0x526 A@0x527（sub_47c750）。
    uint32_t color;              // +0x524
    uint32_t color_alt;          // +0x528 第二套颜色（混合用），字节序同上
    uint32_t inherited_color;    // +0x52c 绘制时缓存，子 VM 按 /128 继承
    uint8_t  pad_530[0x04];      // +0x530
    uint32_t flags2;             // +0x534 bit0/bit1 为绘制开关；bit26..30 = AnmVmRenderType
    uint32_t flags3;             // +0x538 bit 0x180 隐藏；0x40000 忽略父变换；
                                 // 0x300000 坐标原点；0x1c00000 坐标缩放模式；
                                 // bit 4..6 = 旋转顺序
    // +0x53c 原版是第二颜色插值的中间状态；本层把两个可见标志的判定结果存这里。
    float    near_alpha_start;  // +0x53c op439近距透明阈值
    float    near_alpha_end;    // +0x540
    uint32_t handle;             // +0x544 队列句柄（低位 15 bit 编号 + 高位计数）
    uint32_t handle_mask;        // +0x548 句柄低位掩码
    int32_t  script_previous;    // +0x54c previous script-clock tick
    uint32_t time;               // +0x550 当前时间：sub_478580 用 (int) 与指令 time 比较
    float    expr_stack_a2;      // +0x554
    int32_t  script_latch;       // +0x558
    uint32_t interp_flags;       // +0x55c
    int32_t  elapsed_previous;   // +0x560 timer independent of script jumps/waits
    int32_t  elapsed;            // +0x564
    float    elapsed_fraction;  // +0x568
    int32_t  elapsed_latch;      // +0x56c
    uint32_t node_flags;         // +0x570
    void*    node_self;          // +0x574 绘制队列节点
    void*    node_next;          // +0x578
    void*    node_prev;          // +0x57c
    AnmVm* independent_prev;    // +0x580 端口独立托管链
    AnmVm* independent_next;    // +0x584
    uint32_t independently_managed; // +0x588
    AnmVm* sibling_prev;        // +0x58c 端口子节点链
    AnmVm* sibling_next;        // +0x590
    uint8_t pad_594[4];
    AnmVm* child_head;          // +0x598 子节点链入口（新子节点头插）
    uint8_t pad_59c[0x20];
    AnmVm*   root;              // +0x5bc 位置和旋转继承使用的根 VM
    void*    parent;             // +0x5c0 父 VM（绘制时叠加变换）
    void*    callback_object;    // +0x5c4 Bullet/Laser回指；原+0x5fc在本层用作texture
    void*    draw_buffer;        // +0x5c8 405d40's owned vertex buffer
    uint32_t draw_buffer_size;   // +0x5cc allocation bytes, independent of I0
    uint8_t  pad_5d0[8];         // +0x5d0
    uint32_t callback_index;     // +0x5d8 绘制前回调下标（callbacks 表 0x4b48d0）
    // +0x5dc 原版是绘制后回调下标；本层把绘制队列链表指针存这里。
    AnmVm*   queue_next;         // +0x5dc
    AnmVm** owner_slot;          // +0x5e0 端口持有槽；原生句柄失效在释放时映射为清槽
    uint8_t  pad_5e4[0x08];      // +0x5e4
    uint32_t sprite_callback;    // +0x5ec op300精灵回调（原表0x4b48c0）
    float    extra_x;            // +0x5f0 调用者位置；游戏坐标不预加画面原点
    float    extra_y;            // +0x5f4
    float    extra_z;            // +0x5f8
    // +0x5fc 原版未用；本层存当前平台纹理句柄。
    const void* texture;         // +0x5fc
    float    combined_rotation[3]; // +0x600 4097d0 返回的根旋转合成结果
};
static_assert(sizeof(AnmVm) == 0x60c, "AnmVm 必须是 0x60c 字节（原版每 sprite 一个 VM）");
static_assert(offsetof(AnmVm, matrix_src) == 0x3d4, "AnmVm::matrix_src");
static_assert(offsetof(AnmVm, label) == 0x494, "AnmVm::label");
static_assert(offsetof(AnmVm, color) == 0x524, "AnmVm::color");
static_assert(offsetof(AnmVm, flags2) == 0x534, "AnmVm::flags2");
static_assert(offsetof(AnmVm, handle) == 0x544, "AnmVm::handle");
static_assert(offsetof(AnmVm, texture_matrix) == 0x454, "AnmVm::texture_matrix");
static_assert(offsetof(AnmVm, scale_velocity_x) == 0x064, "AnmVm::scale_velocity_x");
static_assert(offsetof(AnmVm, scale_extra_y) == 0x060, "AnmVm::scale_extra_y");
static_assert(offsetof(AnmVm, parent) == 0x5c0, "AnmVm::parent");
static_assert(offsetof(AnmVm, extra_x) == 0x5f0, "AnmVm::extra_x");

struct AnmCopyRequest {
    volatile int32_t resource_index; // -1 = empty; 458d86 publishes a copy request.
    uint32_t segment_index;
    int32_t source_x,source_y,source_width,source_height;
    int32_t destination_x,destination_y,destination_width,destination_height;
};
static_assert(sizeof(AnmCopyRequest)==0x28);

struct AnmPrimitiveVertex {
    float x,y,z,rhw;
    uint32_t color;
};

struct AnmScreenVertex {
    float x, y, z, rhw;
    uint32_t color;
    float u, v;
};

inline constexpr uint32_t kAnmHeapSlot = 0x7fff;

struct AnmVmPoolSlot {
    AnmVm vm;
    uint8_t pad_60c[4];
    AnmVmPoolSlot* next_free;   // +0x610
    uint8_t pad_614[8];
    uint8_t occupied;          // +0x61c
    uint8_t pad_61d[3];
    uint32_t index;            // +0x620
};

// 资源表按槽原子发布：加载线程 publish，主线程读取。
struct AnmResourceTable {
    std::atomic<AnmResource*>* slots;

    AnmResource* operator[](int index) const { return slots[index].load(); }
    void publish(int index, AnmResource* resource) { slots[index].store(resource); }
};

// 全局 ANM 管理器（原版 DAT_0051f65c 是包含它的大对象，字段按字节偏移给出）。
struct AnmManager {
    uint8_t  pad_000[0x20];
    AnmCopyRequest copy_requests[4]; // +20/+48/+70/+98; 4731b0 consumes before Present.
    uint32_t raw_script_count;   // +0x0c0 incremented by 477d60
    uint8_t  pad_0c4[4];
    uint32_t draw_state_count;  // +0x0c8, 47dc9f increments every 47d910 call
    uint8_t  pad_0cc[0x14];
    uint32_t draw_count;         // +0x0e0 本帧绘制数
    uint8_t  pad_0e4[0x60c];     // +0x0e4
    void*    queue_head;         // +0x6f0 绘制队列头（节点 = vm+0x574）
    void*    queue_tail;         // +0x6f4
    void*    queue_head2;        // +0x6f8 第二队列（背景/前景层）
    void*    queue_tail2;        // +0x6fc
    AnmVmPoolSlot vm_pool[kAnmHeapSlot]; // +0x700, 0x624 bytes per slot
    uint8_t  pad_31200dc[0x640];
    AnmVmPoolSlot* free_vm_slots; // +0x312071c
    uint8_t  pad_3120720[4];
    AnmResourceTable resources; // +0x312072c 资源表（idx 索引）
    uint8_t  pad_rend[0x310];     // +0x3120730
    uint32_t texture_factor;     // +0x3120e00 缓存的 TEXTUREFACTOR
    uint32_t cached_texture;     // +0x3120e04 缓存的 SetTexture
    uint8_t  fvf_state;          // +0x3120e0a 当前 FVF/顶点格式状态
    uint8_t  tex_stage_state;    // +0x3120e0f 当前 TSS 状态
    const AnmSpriteEntry* cached_sprite; // native +3120e14, shared by 480160/480a50
    uint32_t vertex_buffer;      // +0x3120e18
    uint8_t  pad_batch[0x50];    // +0x3120e1c
    uint32_t batch_pending;      // +0x3120e6c 待提交顶点数
    uint8_t  pad_textured[0x70000c];
    AnmPrimitiveVertex primitive_vertices[0x10000]; // original +3820e7c, 0x140000 bytes
    AnmPrimitiveVertex* primitive_current; // original +3960e7c; flush never rewinds it
    AnmPrimitiveVertex* primitive_first; // original +3960e80; reset by 47e6e0
    uint8_t  pad_tail[0xfabe0];  // Preserve the port's existing trailing-field layout.
    uint32_t queue_id;           // +0x39724ac 句柄计数
    uint8_t  color_r;            // +0x39724b0 全局颜色乘数
    uint8_t  color_g;            // +0x39724b1
    uint8_t  color_b;            // +0x39724b2
    uint8_t  color_a;            // +0x39724b3
};

// 管理器句柄（原版全局对象里含 AnmManager 的那块）。
AnmManager* anm_manager();
void anm_lock();
bool anm_unlock();
void anm_pump_resources();
void anm_shutdown();

// sub_486880: 取（必要时加载）ANM 资源；贴图上传在另一线程，函数内忙等直到完成。
AnmResource* anm_get(int index, const char* name);
// sub_4867e0: 分配并加载资源。
AnmResource* anm_load_resource(int index, const char* name);
// 所有引用VM由各拥有者销毁后卸载该资源，并清管理器的index缓存。
void anm_release_resource(int index);
void anm_mark_resource_vms(int index); // 488da0: mark matching anm/table indices in both queues.
// sub_4865b0: 解析 ANM 文件。
int32_t anm_load_file(AnmResource* res, const char* name);
// sub_486920: 推进一段贴图上传。
// 4860c0 / 4858e0：在既有动态贴图中载入DAT图片，并填充透明边缘RGB。
void anm_load_image(AnmResource* res, uint32_t segment_index, const void* data, size_t size);

// sub_488350: 插入绘制队列。
uint32_t anm_queue_add(AnmVm* vm);
AnmVm* anm_vm_from_handle(uint32_t handle); // 488b40
// sub_488260: 绘制某一层。
void anm_draw_layer(int layer);
// Consecutive screen sprites only; end/foreign primitive flushes preserve order.
// 47e6e0 / 47e730: frame lifetime and an ordered submission boundary.
void anm_begin_batch();
void anm_flush_batch();
void anm_draw_screen_cover(uint32_t color); // 4754e0 in the inherited camera/target.
void anm_end_batch();
// sub_481210: 绘制单个 VM（按类型分派）。
void anm_resize_target_sprites(AnmResource* res);
void anm_draw_vm(AnmVm* vm);
// 480160/480a50 share Texture0 and its sprite-pointer cache.
void anm_apply_texture_transform(AnmVm* vm);
// 480a50: XYZ/diffuse/UV triangle strip, including Maple's direct callback.
void anm_draw_world_strip(AnmVm* vm,const void* vertices,int count);
// sub_47d910；loading406d00在此之后改独立alpha状态，再画effect194。
void anm_apply_blend(AnmVm* vm);
// Original blend-cache writes at 4554c8, 4558da, 4756df and device setup 4743d8.
void anm_reset_blend_cache();
// Shared diffuse-only TSS/FVF contract of 481d90..483060 and 406090.
void anm_prepare_untextured();
// 481d20：原生坐标四角，尚未经过Scene裁剪/合成；type0/2/3不旋转、type1旋转。
void anm_vm_corners(AnmVm* vm, float corners[4][2]);
// sub_4065a0：脚本位置、调用者位置、附加偏移与根变换合成到640x480场景坐标。
void anm_vm_scene_position(const AnmVm* vm, float position[3]);
float anm_vm_rotation_z(AnmVm* vm); // 4097d0: accumulated rotation, including the root when inherited.
void anm_vm_native_position(const AnmVm* vm, float position[3]);

// sub_478580: VM 复位。
void anm_vm_reset(AnmVm* vm);
// sub_477b00: 设置 sprite（op 300 调用）。脚本表项 0x44 字节/项，按 sprite id
//   在资源脚本表里查表项，把 UV/尺寸/角度写进 VM；找不到就保持原状。
void anm_set_sprite(AnmVm* vm, AnmResource* res, int sprite);
// sub_488be0: 设置 vm->label(+0x494)。解释器进入时若 label 非 0，就在当前脚本流里
//   找 type 5 且 payload(float) == label 的指令跳过去，然后清 label 和 flags2 的 0x4000 位。
//   游戏逻辑用它在动画之间切换（原版大量调用 sub_488be0）。
void anm_set_label(AnmVm* vm, int label);
void anm_set_draw_layer(AnmVm* vm, int layer);
void anm_set_layer(AnmVm* vm, int layer); // 4066b0: layer, origin and coordinate mode
// sub_488c60：中断后立即执行根 VM 及其子 VM。
void anm_interrupt(AnmVm* vm, int label);
// sub_4890b0/489230：按脚本号查找子 VM（index 为同号的第几个）。
AnmVm* anm_find_child(AnmVm* vm, int script, int index = 0);
// sub_478580: ANM 脚本解释器（原版 13086 字节，最大的单个函数）。
//   vm->+0x2c 是当前指令的字节偏移；解释器从 sprite 的指令流基址
//   （资源 +0x120 表[sprite_index] 指向的指令流）加该偏移取指令，循环执行
//   `while (instr->time <= vm->time)`，每条执行后 vm->+0x2c += instr->length。
//   解释器里出现的指令语义（已确认部分，type 为 AnmInstr::type）：
//     2   结束脚本：vm->+0x2c = -1
//     3/4 脚本结束/等待：清 +0x534 bit0，进入等待状态
//     5   跳转/循环标记：与 vm->+0x494(float) 比较决定跳转目标
//     6   表达式求值：sub_402a60 压栈，参数 mask bit0 时用 sub_4781e0 取值
//     7   脚本起始：sub_418c40(vm+0x54c, *vm, vm[1])
//     100 赋值：sub_4781e0 取值、sub_478480 取变量地址后写入
//     0x65..0x83、0xc9.. 等为各类属性/变换/精灵指令
//   表达式栈：vm+0x54c（sub_402a60 操作）与 vm+0x560（sub_402a80 复位）。
//   变量访问：sub_4781e0(vm, id) 读、sub_478480(vm, &id, mask) 取地址。
bool anm_execute_script(AnmVm* vm);

// 脚本变量访问：ANM 指令的参数表达式用 id 引用 VM 字段。
// sub_4781e0(vm, id) 返回变量值；sub_478480(vm, &id, mask) 返回变量地址（写入用）。
// id 映射（TH18，0x2710 = 10000 起）：
//   10000 -> +0x4a4  frame_counter
//   0x2711 -> +0x4a8   0x2712 -> +0x4ac   0x2713 -> +0x4b0
//   0x2714 -> +0x4b4 (float)  0x2715 -> +0x4b8  0x2716 -> +0x4bc  0x2717 -> +0x4c0
//   0x2718 -> +0x4d0   0x2719 -> +0x4d4
//   0x2726 -> sub_4615a0(&DAT_004cf280, vm->+0x4e0)   随机值/全局表
//   0x272b -> +0x4d8 (float)  0x272c -> +0x4dc  0x272d -> +0x4e0
//   0x2731 -> +0x4c4 (float)  0x2732 -> +0x4c8  0x2733 -> +0x4cc
uint32_t anm_vm_get_var(AnmVm* vm, uint32_t id);
uint32_t* anm_vm_var_ptr(AnmVm* vm, uint32_t* id, uint8_t mask);

// 资源里脚本 index 的 VM 模板。
inline AnmVm* anm_vm_at(AnmResource* res, int index)
{
    return reinterpret_cast<AnmVm*>(res->vms) + index;
}

// 489320: 从池头取 VM；池空才分配低位为 0x7fff 的堆 VM。
AnmVm* anm_vm_alloc(AnmResource* res);
// 由调用者推进的原版内嵌 VM 不占池槽，也不取得队列句柄。
AnmVm* anm_vm_alloc_raw(AnmResource* res);
// 4885d0: 摘出绘制队列并归还池槽；堆 VM 直接释放。
void anm_vm_free(AnmVm* vm);
void anm_vm_delete(AnmVm* vm); // 488d50 marks the tree; A0b/A22 reclaim it.
void anm_vm_retire(AnmVm*& slot);
void anm_set_tree_visible(AnmVm* vm, bool visible); // 488ef0 / 488f20
// 已入队的原托管VM交给A22/A0b；空slot为管理器持有的独立根。
void anm_manage_vm(AnmVm* vm, AnmVm** owner_slot);
// 477d60：嵌入VM从原始指令流执行，重置两组时钟、清flags2 bit0后首次推进，
// 保留预装回调并处理flags3的30000状态；模板复制另走anm_vm_bind_script。
void anm_vm_set_script(AnmVm* vm, AnmResource* res, int script_id);
// True only when this call returns 1 from native 478580; stopped VMs return false.
bool anm_vm_update_self(AnmVm* vm); // without the port owner's child-tree walk
// 407420：复制执行过-1帧的模板，清除旧脚本状态，第0帧由调用者推进。
void anm_vm_bind_script(AnmVm* vm, AnmResource* res, int script_id);
// 原458480→487580：取text59当前精灵区域，复制场景游戏区并将alpha置255。
void anm_copy_game_region(AnmVm* target);
void anm_queue_game_region(AnmVm* target); // 458bd0/458d86: PracticeClear's deferred copy.
bool anm_copy_pending(); // 442539 waits only for the first request slot.
void anm_process_copy_requests(); // 4731b0, after EndScene and before Present.

// 设脚本时立即执行第 0 帧。以后每帧推进根 VM 一次，子 VM 由此递归推进；
// anm_set_label / anm_vm_free 同样作用于它用 op500 创建的子 VM。
bool anm_vm_update(AnmVm* vm);
// op506的独立发射VM由原第一队列A0x22推进，场景卸载时按资源销毁。
void anm_delete_independent(int resource_index);
// 原版 ANM/STD 共用的0x58字节三向量插值块及缓动函数。
void interp_eval3(uint8_t* base, float out[3]);
void interp_eval2(uint8_t* base, float out[2]);
float interp_eval1(uint8_t* base);
float easing_ratio(uint32_t type, float time, float duration);

// 屏幕尺寸（正交投影用；原版全局 DAT_0056aca0 是屏幕宽高缩放）。
void anm_set_screen(float width, float height);


