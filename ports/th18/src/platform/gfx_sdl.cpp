#include "platform/gfx.h"
#include "platform/app.h"
#include "platform/texture_pixels.h"
#include "presentation/anm.h"
#include "resources/anm_file.h"
#include "stage/background.h"
#include "storage/storage.h"
#include "dev/compare.h"
#include "core/app.h"
#include "core/x87.h"
#include <SDL3/SDL.h>
#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#include <GLES3/gl3.h>
#include "platform/web_presentation.h"
#include <atomic>
#include <mutex>
#include <unordered_map>
#else
#include <SDL3/SDL_opengl.h>
#include <SDL3/SDL_opengl_glext.h>
#endif
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "platform/stb/stb_image.h"

namespace {
// Windows exports OpenGL 1.1; SDL resolves the functions used by this renderer.
#define GL_FUNCTIONS(X) \
 X(PFNGLGENBUFFERSPROC,GenBuffers) X(PFNGLDELETEBUFFERSPROC,DeleteBuffers) \
 X(PFNGLBINDBUFFERPROC,BindBuffer) X(PFNGLBUFFERDATAPROC,BufferData) \
 X(PFNGLGENVERTEXARRAYSPROC,GenVertexArrays) X(PFNGLDELETEVERTEXARRAYSPROC,DeleteVertexArrays) \
 X(PFNGLBINDVERTEXARRAYPROC,BindVertexArray) X(PFNGLVERTEXATTRIBPOINTERPROC,VertexAttribPointer) \
 X(PFNGLENABLEVERTEXATTRIBARRAYPROC,EnableVertexAttribArray) X(PFNGLDISABLEVERTEXATTRIBARRAYPROC,DisableVertexAttribArray) \
 X(PFNGLVERTEXATTRIB4FPROC,VertexAttrib4f) X(PFNGLCREATESHADERPROC,CreateShader) \
 X(PFNGLSHADERSOURCEPROC,ShaderSource) X(PFNGLCOMPILESHADERPROC,CompileShader) \
 X(PFNGLGETSHADERINFOLOGPROC,GetShaderInfoLog) X(PFNGLDELETESHADERPROC,DeleteShader) \
 X(PFNGLCREATEPROGRAMPROC,CreateProgram) X(PFNGLATTACHSHADERPROC,AttachShader) \
 X(PFNGLLINKPROGRAMPROC,LinkProgram) X(PFNGLGETPROGRAMINFOLOGPROC,GetProgramInfoLog) \
 X(PFNGLUSEPROGRAMPROC,UseProgram) X(PFNGLDELETEPROGRAMPROC,DeleteProgram) \
 X(PFNGLGETUNIFORMLOCATIONPROC,GetUniformLocation) X(PFNGLUNIFORM1IPROC,Uniform1i) \
 X(PFNGLUNIFORM1FPROC,Uniform1f) X(PFNGLUNIFORM4FPROC,Uniform4f) \
 X(PFNGLUNIFORMMATRIX4FVPROC,UniformMatrix4fv) X(PFNGLGENFRAMEBUFFERSPROC,GenFramebuffers) \
 X(PFNGLDELETEFRAMEBUFFERSPROC,DeleteFramebuffers) X(PFNGLBINDFRAMEBUFFERPROC,BindFramebuffer) \
 X(PFNGLFRAMEBUFFERTEXTURE2DPROC,FramebufferTexture2D) X(PFNGLBLITFRAMEBUFFERPROC,BlitFramebuffer) \
 X(PFNGLGENRENDERBUFFERSPROC,GenRenderbuffers) X(PFNGLDELETERENDERBUFFERSPROC,DeleteRenderbuffers) \
 X(PFNGLBINDRENDERBUFFERPROC,BindRenderbuffer) X(PFNGLRENDERBUFFERSTORAGEPROC,RenderbufferStorage) \
 X(PFNGLFRAMEBUFFERRENDERBUFFERPROC,FramebufferRenderbuffer) \
 X(PFNGLBLENDFUNCSEPARATEPROC,BlendFuncSeparate) X(PFNGLBLENDEQUATIONSEPARATEPROC,BlendEquationSeparate)
#if defined(__EMSCRIPTEN__)
#define DECLARE_GL(type,name) constexpr auto p##name = gl##name;
#else
#define DECLARE_GL(type,name) type p##name;
#endif
GL_FUNCTIONS(DECLARE_GL)
#undef DECLARE_GL

struct Texture {
    GLuint id=0,framebuffer=0;
    int width,height;
    GfxPixelFormat format;
    int references=1;
};
struct Depth {GLuint id;int references=1;};
SDL_GLContext context;
void* window_handle;
Texture *scene, *layer_textures[2], *bound_texture, *draw_target;
Depth* depth_surface;
GLuint program,vertices,vertex_array;
float render_scale=1;
bool reset_pending,interval_one,raster_wait;
uint32_t render_state[256],texture_stage[33],sampler[14],vertex_format;
GfxMatrix transforms[257];
GfxViewport viewport;
GfxRect scissor;
enum Uniform {
    World,View,Projection,TextureMatrix,Viewport,Transformed,TextureTransform,
    FogEnabled,FogRange,FogStart,FogEnd,FogColor,HasTexture,Factor,
    ColorOp,ColorArg1,ColorArg2,AlphaOp,AlphaArg1,AlphaArg2,AlphaTest,AlphaRef,UniformCount
};
GLint uniforms[UniformCount];

#ifdef __EMSCRIPTEN__
constexpr const char* shader_header="#version 300 es\nprecision highp float;\nprecision highp int;\n";
#else
constexpr const char* shader_header="#version 330 core\n";
#endif
constexpr const char* vertex_source=R"GLSL(
layout(location=0) in vec4 position;
layout(location=1) in vec4 color;
layout(location=2) in vec2 texcoord;
#ifdef GL_ES
layout(location=3) in vec2 previousOffset;
uniform float previousWeight;
#endif
uniform mat4 world,view,projection,textureMatrix;
uniform vec4 viewport;
uniform bool transformed,textureTransform,fogEnabled,fogRange;
uniform float fogStart,fogEnd;
out vec4 vertexColor;
out vec2 textureUV;
out float vertexFog;
void main() {
    vec4 eye=view*world*vec4(position.xyz,1.0);
    if(transformed) {
        vec2 point=(position.xy-viewport.xy+0.5)/viewport.zw;
        gl_Position=vec4(point*2.0-1.0,position.z*2.0-1.0,1.0)/position.w;
    } else {
        gl_Position=projection*eye;
        gl_Position.y=-gl_Position.y;
        gl_Position.xy+=gl_Position.w/viewport.zw;
        gl_Position.z=2.0*gl_Position.z-gl_Position.w;
    }
#ifdef GL_ES
    gl_Position.xy += previousWeight * previousOffset * (2.0 / viewport.zw) * gl_Position.w;
#endif
    vertexColor=color.bgra;
    textureUV=textureTransform&&!transformed?(textureMatrix*vec4(texcoord,1.0,0.0)).xy:texcoord;
    float distance=fogRange?length(eye.xyz):abs(eye.z);
    vertexFog=fogEnabled&&!transformed?clamp((fogEnd-distance)/(fogEnd-fogStart),0.0,1.0):1.0;
})GLSL";
constexpr const char* fragment_source=R"GLSL(
in vec4 vertexColor;
in vec2 textureUV;
in float vertexFog;
uniform sampler2D image;
uniform bool hasTexture,alphaTest,fogEnabled;
uniform float alphaRef;
uniform vec4 factor,fogColor;
uniform int colorOp,colorArg1,colorArg2,alphaOp,alphaArg1,alphaArg2;
out vec4 pixel;
vec4 argument(int kind,vec4 texel) {
    return kind==2?texel:kind==3?factor:vertexColor;
}
vec4 combine(int operation,vec4 first,vec4 second) {
    return operation==2?first:operation==3?second:first*second;
}
void main() {
    vec4 texel=hasTexture?texture(image,textureUV):vec4(1.0);
    pixel=combine(colorOp,argument(colorArg1,texel),argument(colorArg2,texel));
    pixel.a=combine(alphaOp,argument(alphaArg1,texel),argument(alphaArg2,texel)).a;
    if(alphaTest&&pixel.a*255.0<alphaRef)discard;
    if(fogEnabled)pixel.rgb=mix(fogColor.rgb,pixel.rgb,vertexFog);
})GLSL";

GLuint compile_shader(GLenum kind,const char* source) {
    GLuint shader=pCreateShader(kind);
    const char* parts[]={shader_header,source};
    pShaderSource(shader,2,parts,nullptr);pCompileShader(shader);
    char message[2048];GLsizei length;
    pGetShaderInfoLog(shader,sizeof(message),&length,message);
    if(length)storage_log("OpenGL shader: %s",message);
    return shader;
}

#ifdef __EMSCRIPTEN__
uint32_t swap_red_blue(uint32_t argb) {
    return (argb&0xff00ff00u)|((argb&0xffu)<<16)|((argb>>16)&0xffu);
}
#endif

// Game pixels are little-endian ARGB. WebGL2 accepts RGBA or the native
// packed texel type for these sized formats; it has no desktop BGRA upload.
void write_pixels(GfxPixelFormat format,int x,int y,int width,int height,const uint32_t* pixels) {
#ifdef __EMSCRIPTEN__
    const size_t count=size_t(width)*height;
    if(format==GfxRgb565 || format==GfxArgb4444) {
        std::vector<uint16_t> packed(count);
        for(size_t i=0;i<count;++i) {
            const uint32_t color=pixels[i];
            if(format==GfxRgb565)
                packed[i]=uint16_t(((color>>8)&0xf800)|((color>>5)&0x7e0)|((color>>3)&0x1f));
            else
                packed[i]=uint16_t(((color>>8)&0xf000)|((color>>4)&0xf00)|(color&0xf0)|(color>>28));
        }
        glTexSubImage2D(GL_TEXTURE_2D,0,x,y,width,height,format==GfxRgb565?GL_RGB:GL_RGBA,
            format==GfxRgb565?GL_UNSIGNED_SHORT_5_6_5:GL_UNSIGNED_SHORT_4_4_4_4,packed.data());
    } else {
        std::vector<uint32_t> rgba(count);
        std::transform(pixels,pixels+count,rgba.begin(),swap_red_blue);
        glTexSubImage2D(GL_TEXTURE_2D,0,x,y,width,height,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
    }
#else
    glTexSubImage2D(GL_TEXTURE_2D,0,x,y,width,height,GL_BGRA,GL_UNSIGNED_BYTE,pixels);
#endif
}

void read_pixels(int x,int y,int width,int height,uint32_t* pixels) {
#ifdef __EMSCRIPTEN__
    glReadPixels(x,y,width,height,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    std::transform(pixels,pixels+size_t(width)*height,pixels,swap_red_blue);
#else
    glReadPixels(x,y,width,height,GL_BGRA,GL_UNSIGNED_BYTE,pixels);
#endif
}

Texture* create_texture(int width,int height,GfxPixelFormat format,const uint32_t* pixels=nullptr) {
    auto* texture=new Texture{0,0,width,height,format};
    glGenTextures(1,&texture->id);glBindTexture(GL_TEXTURE_2D,texture->id);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
    const GLint internal_format=format==GfxArgb4444?GL_RGBA4:
        format==GfxRgb565?GL_RGB565:GL_RGBA8;
#ifdef __EMSCRIPTEN__
    glTexStorage2D(GL_TEXTURE_2D,1,internal_format,width,height);
    if(pixels)write_pixels(format,0,0,width,height,pixels);
#else
    glTexImage2D(GL_TEXTURE_2D,0,internal_format,width,height,0,GL_BGRA,GL_UNSIGNED_BYTE,pixels);
#endif
    return texture;
}

GLuint framebuffer(Texture* texture) {
    if(!texture->framebuffer) {
        pGenFramebuffers(1,&texture->framebuffer);
        pBindFramebuffer(GL_FRAMEBUFFER,texture->framebuffer);
        pFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture->id,0);
    }
    return texture->framebuffer;
}

void bind_scene() {
    pBindFramebuffer(GL_FRAMEBUFFER,framebuffer(draw_target));
    pFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,depth_surface?depth_surface->id:0);
}

void reset_state() {
    std::memset(render_state,0,sizeof(render_state));
    std::memset(texture_stage,0,sizeof(texture_stage));
    std::memset(sampler,0,sizeof(sampler));
    render_state[GfxDepthTest]=true;render_state[GfxDepthWrite]=true;
    render_state[GfxDepthCompare]=GfxLessEqual;render_state[GfxTextureFactor]=0xffffffff;
    texture_stage[GfxColorOperation]=GfxModulate;
    texture_stage[GfxAlphaOperation]=GfxSelectArgument1;
    texture_stage[GfxColorArgument1]=texture_stage[GfxAlphaArgument1]=GfxTexture;
    texture_stage[GfxColorArgument2]=texture_stage[GfxAlphaArgument2]=GfxCurrent;
    for(auto& matrix:transforms) {
        matrix={};matrix._11=matrix._22=matrix._33=matrix._44=1;
    }
    gfx_initialize_anm_state();
}

void create_scene() {
    render_scale=platform_display_scale();
    scene=create_texture(int(640*render_scale),int(480*render_scale),GfxArgb8888);
    draw_target = scene;
    for (Texture*& layer : layer_textures) {
        layer = create_texture(scene->width, scene->height, GfxArgb8888);
        framebuffer(layer);
    }
    auto* depth = gfx_create_depth_surface(scene->width, scene->height);
    gfx_set_depth_surface(depth);
    gfx_release_depth_surface(depth);
    viewport={0,0,uint32_t(scene->width),uint32_t(scene->height),0,1};
    gfx_create_camera_state();
}

void release_scene() {
#ifdef __EMSCRIPTEN__
    web_presentation::begin(false,true);
#endif
    gfx_set_texture(nullptr);
    gfx_set_depth_surface(nullptr);
    gfx_release_camera_state();
    gfx_release_texture(scene);
    for (Texture* layer : layer_textures) gfx_release_texture(layer);
}

void enable(GLenum state,bool value) {if(value)glEnable(state);else glDisable(state);}
float as_float(uint32_t value) {float result;std::memcpy(&result,&value,4);return result;}
void color_uniform(Uniform field,uint32_t color) {
    pUniform4f(uniforms[field],float(color>>16&255)/255,float(color>>8&255)/255,
               float(color&255)/255,float(color>>24)/255);
}
GLenum blend_factor(uint32_t value) {
    const GLenum factors[]={0,GL_ZERO,GL_ONE,GL_SRC_COLOR,GL_ONE_MINUS_SRC_COLOR,
        GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_DST_ALPHA,GL_ONE_MINUS_DST_ALPHA,
        GL_DST_COLOR,GL_ONE_MINUS_DST_COLOR,GL_SRC_ALPHA_SATURATE};
    return factors[value];
}
GLenum blend_operation(uint32_t value) {
    const GLenum operations[]={0,GL_FUNC_ADD,GL_FUNC_SUBTRACT,GL_FUNC_REVERSE_SUBTRACT,GL_MIN,GL_MAX};
    return operations[value];
}
GLenum texture_address(uint32_t value) {
    const GLenum modes[]={0,GL_REPEAT,GL_MIRRORED_REPEAT,GL_CLAMP_TO_EDGE};
    return modes[value];
}
}

bool gfx_init(void* hwnd) {
    window_handle=hwnd;
    context=SDL_GL_CreateContext(platform_sdl_window());
    if(!context){storage_log("OpenGL context: %s",SDL_GetError());return false;}
#ifndef __EMSCRIPTEN__
#define LOAD_GL(type,name) p##name=reinterpret_cast<type>(SDL_GL_GetProcAddress("gl" #name));
    GL_FUNCTIONS(LOAD_GL)
#undef LOAD_GL
#endif
    storage_log("OpenGL: %s / %s",glGetString(GL_VERSION),glGetString(GL_RENDERER));
    program=pCreateProgram();
    GLuint vertex=compile_shader(GL_VERTEX_SHADER,vertex_source),fragment=compile_shader(GL_FRAGMENT_SHADER,fragment_source);
    pAttachShader(program,vertex);pAttachShader(program,fragment);pLinkProgram(program);
    pDeleteShader(vertex);pDeleteShader(fragment);
    char message[2048];GLsizei length;pGetProgramInfoLog(program,sizeof(message),&length,message);
    if(length)storage_log("OpenGL program: %s",message);
    const char* names[]={"world","view","projection","textureMatrix","viewport","transformed","textureTransform",
        "fogEnabled","fogRange","fogStart","fogEnd","fogColor","hasTexture","factor",
        "colorOp","colorArg1","colorArg2","alphaOp","alphaArg1","alphaArg2","alphaTest","alphaRef"};
    for(int i=0;i<UniformCount;++i)uniforms[i]=pGetUniformLocation(program,names[i]);
    pGenBuffers(1,&vertices);pGenVertexArrays(1,&vertex_array);
    glDisable(GL_DITHER);glPixelStorei(GL_UNPACK_ALIGNMENT,1);glPixelStorei(GL_PACK_ALIGNMENT,1);
    x87_set_control(0x007f); // Original D3D CreateDevice changes the main thread's x87 control.
    create_scene();reset_state();
    return true;
}

void gfx_set_display_mode(bool,int,int) {
    const auto& cfg = storage_config();
#ifdef __EMSCRIPTEN__
    // The simulation runs on its 60 Hz clock. RAF controls presentation only.
    const bool sixty_hz = true;
    interval_one = false;
#else
    const auto* desktop = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(platform_sdl_window()));
    const bool sixty_hz = compare_display_refresh(static_cast<int>(desktop->refresh_rate)) == 60;
    interval_one = !compare_enabled() && cfg.data[0x4d] != 3 && sixty_hz;
    SDL_GL_SetSwapInterval(interval_one ? 1 : 0);
#endif
    // 473e69/473d36: this also selects the native frame layout for laser cancellation.
    raster_wait = cfg.data[0x48] == 0 && cfg.data[0x4d] == 2 && sixty_hz;
    reset_pending=true;
}
bool gfx_ready() {
    if(!reset_pending)return true;
    stage_background_release_depth();release_scene();create_scene();stage_background_create_depth();reset_state();
    reset_pending=false;app_context()->runtime_flags|=0x10u;
    return true;
}
void gfx_shutdown() {
    release_scene();pDeleteBuffers(1,&vertices);pDeleteVertexArrays(1,&vertex_array);pDeleteProgram(program);
    SDL_GL_DestroyContext(context);
}
bool gfx_begin() {
    if(reset_pending)return false;
    bind_scene();gfx_begin_anm_frame();return true;
}

static void blit_window(Texture* image) {
    pBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
    glDisable(GL_SCISSOR_TEST);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
    int width,height;SDL_GetWindowSizeInPixels(platform_sdl_window(),&width,&height);
    int draw_width=width,draw_height=height;
    if(width*3>height*4)draw_width=height*4/3;else draw_height=width*3/4;
    const int x=(width-draw_width)/2,y=(height-draw_height)/2;
    pBindFramebuffer(GL_READ_FRAMEBUFFER,framebuffer(image));
    // Scene row zero represents the top, matching ANM uploads and copy RECTs.
    pBlitFramebuffer(0,0,image->width,image->height,x,y+draw_height,x+draw_width,y,GL_COLOR_BUFFER_BIT,GL_NEAREST);
}
void gfx_end() {
    anm_end_batch();
    blit_window(scene);
    int width,height;SDL_GetWindowSizeInPixels(platform_sdl_window(),&width,&height);
    viewport={0,0,uint32_t(width),uint32_t(height),0,1};render_state[GfxScissor]=false;
}
#ifdef __EMSCRIPTEN__
namespace web_presentation {
Identity owner;
const Identity* batch;
bool recording;
Identity identify(const AnmVm* vm) {
    return vm ? Identity{vm, vm->handle, vm->script_index, vm->sprite_index} : Identity{};
}

namespace {
struct Pipeline {
    uint32_t render[256], stages[33], sampling[14], format;
    GfxMatrix world, view, projection, texture_matrix;
    GfxViewport vp;
    GfxRect clip;
    Texture *image, *target;
    Depth* depth;
    void read() {
        std::memcpy(render, render_state, sizeof(render));
        std::memcpy(stages, texture_stage, sizeof(stages));
        std::memcpy(sampling, sampler, sizeof(sampling));
        format = vertex_format;
        world = transforms[GfxWorld];
        view = transforms[GfxView];
        projection = transforms[GfxProjection];
        texture_matrix = transforms[GfxTextureMatrix];
        vp = viewport;
        clip = scissor;
        image = bound_texture;
        target = draw_target;
        depth = depth_surface;
    }
    void apply() const {
        std::memcpy(render_state, render, sizeof(render));
        std::memcpy(texture_stage, stages, sizeof(stages));
        std::memcpy(sampler, sampling, sizeof(sampling));
        vertex_format = format;
        transforms[GfxWorld] = world;
        transforms[GfxView] = view;
        transforms[GfxProjection] = projection;
        transforms[GfxTextureMatrix] = texture_matrix;
        viewport = vp;
        scissor = clip;
        bound_texture = image;
        draw_target = target;
        depth_surface = depth;
    }
};
struct Point {
    float x, y;
};
struct Position {
    float x, y, z, w;
};
Position transform(Position p, const GfxMatrix& m) {
    return {p.x * m._11 + p.y * m._21 + p.z * m._31 + p.w * m._41,
            p.x * m._12 + p.y * m._22 + p.z * m._32 + p.w * m._42,
            p.x * m._13 + p.y * m._23 + p.z * m._33 + p.w * m._43,
            p.x * m._14 + p.y * m._24 + p.z * m._34 + p.w * m._44};
}
Point screen_point(const float* p, const Pipeline& s) {
    if ((s.format & GfxPositionMask) == GfxScreenPosition)
        return {p[0], p[1]};
    const auto clip = transform(transform(transform({p[0], p[1], p[2], 1}, s.world), s.view), s.projection);
    return {s.vp.X + (clip.x / clip.w + 1) * (s.vp.Width * .5f),
            s.vp.Y + (1 - clip.y / clip.w) * (s.vp.Height * .5f)};
}
struct Shape {
    std::vector<Point> points;
    Texture* image = nullptr;
    Identity identity{};
};
struct History {
    std::vector<Shape> before, now;
    size_t draws = 0, previous_draws = 0;
    uint32_t tick = 0;
};
std::unordered_map<const AnmVm*, History> history;
std::mutex reused_lock;
std::vector<const AnmVm*> reused;
std::atomic<bool> tracking{false};
uint32_t tick;
struct Command {
    Pipeline pipeline;
    GfxPrimitive primitive{};
    unsigned count = 0, stride = 0;
    size_t data_offset = 0, motion_offset = 0;
    uint32_t clear_flags = 0, color = 0;
    float depth = 1;
};
std::vector<Command> commands;
std::vector<uint8_t> geometry;
std::vector<Point> motion;
GLuint geometry_vbo, motion_vbo;
GLint weight_uniform;
const Command* replaying;
float previous_weight;
Texture *base[3]{}, *work[3]{};
struct DepthPair {
    Depth *base = nullptr, *work = nullptr;
    uint32_t tick = 0;
};
std::unordered_map<Depth*, DepthPair> depth_copies;

void release_depth_pair(Depth* source, const DepthPair& pair) {
    gfx_release_depth_surface(pair.base);
    gfx_release_depth_surface(pair.work);
    gfx_release_depth_surface(source);
}
Texture* original(int index) {
    return index == 0 ? scene : layer_textures[index - 1];
}
Texture* work_image(Texture* image) {
    for (int i = 0; i < 3; ++i)
        if (image == original(i))
            return work[i];
    return image;
}
void copy_surface(Texture* source, Texture* dest, Depth* source_z = nullptr, Depth* dest_z = nullptr) {
    const GLuint from = framebuffer(source), to = framebuffer(dest);
    glDisable(GL_SCISSOR_TEST);
    pBindFramebuffer(GL_READ_FRAMEBUFFER, from);
    pBindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
    if (source_z) {
        pFramebufferRenderbuffer(GL_READ_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, source_z->id);
        pFramebufferRenderbuffer(GL_DRAW_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, dest_z->id);
    }
    pBlitFramebuffer(0, 0, source->width, source->height, 0, 0, dest->width, dest->height,
                     source_z ? GL_DEPTH_BUFFER_BIT : GL_COLOR_BUFFER_BIT, GL_NEAREST);
}
void clear_commands() {
    for (auto& cmd : commands)
        if (cmd.pipeline.image)
            gfx_release_texture(cmd.pipeline.image);
    commands.clear();
    geometry.clear();
    motion.clear();
}
void clear_targets() {
    for (auto& [source, pair] : depth_copies)
        release_depth_pair(source, pair);
    depth_copies.clear();
    for (int i = 0; i < 3; ++i)
        if (base[i]) {
            gfx_release_texture(base[i]);
            gfx_release_texture(work[i]);
            base[i] = work[i] = nullptr;
        }
    if (geometry_vbo) {
        pDeleteBuffers(1, &geometry_vbo);
        pDeleteBuffers(1, &motion_vbo);
        geometry_vbo = motion_vbo = 0;
    }
}
Command& record_state() {
    auto& c = commands.emplace_back();
    c.pipeline.read();
    if (bound_texture)
        ++bound_texture->references;
    if (depth_surface) {
        auto& d = depth_copies[depth_surface];
        if (!d.base) {
            ++depth_surface->references;
            d.base = static_cast<Depth*>(gfx_create_depth_surface(scene->width, scene->height));
            d.work = static_cast<Depth*>(gfx_create_depth_surface(scene->width, scene->height));
        }
        if (d.tick != tick) {
            copy_surface(draw_target, base[0], depth_surface, d.base);
            d.tick = tick;
        }
    }
    return c;
}
void record_shape(Identity id, const Pipeline& s, const uint8_t* p, unsigned count, unsigned stride,
                  Point* delta) {
    if (!id.vm || !count)
        return;
    auto& h = history[id.vm];
    if (h.tick != tick) {
        h.before.swap(h.now);
        h.previous_draws = h.draws;
        h.draws = 0;
        h.tick = tick;
    }
    const size_t occurrence = h.draws++;
    if (occurrence >= h.now.size())
        h.now.emplace_back();
    auto& shape = h.now[occurrence];
    shape.image = s.image;
    shape.identity = id;
    shape.points.clear();
    shape.points.reserve(count);
    for (unsigned i = 0; i < count; ++i)
        shape.points.push_back(screen_point(reinterpret_cast<const float*>(p + i * stride), s));
    if (occurrence >= h.previous_draws)
        return;
    const auto& old = h.before[occurrence];
    if (old.identity.handle != id.handle || old.identity.script != id.script || old.image != s.image ||
        old.points.size() != count)
        return;
    const float jump = 64 * render_scale;
    Point center_delta{};
    for (unsigned i = 0; i < count; ++i) {
        const float dx = old.points[i].x - shape.points[i].x, dy = old.points[i].y - shape.points[i].y;
        if (!(dx * dx + dy * dy < jump * jump))
            return;
        center_delta.x += dx;
        center_delta.y += dy;
    }
    if (old.identity.sprite != id.sprite) {
        std::fill_n(delta, count, Point{center_delta.x / count, center_delta.y / count});
    } else {
        for (unsigned i = 0; i < count; ++i)
            delta[i] = {old.points[i].x - shape.points[i].x, old.points[i].y - shape.points[i].y};
    }
}
void record_draw(GfxPrimitive type, unsigned primitives, const void* data, unsigned stride, unsigned count) {
    auto& cmd = record_state();
    cmd.primitive = type;
    cmd.count = primitives;
    cmd.stride = stride;
    cmd.data_offset = geometry.size();
    cmd.motion_offset = motion.size();
    const auto* bytes = static_cast<const uint8_t*>(data);
    geometry.insert(geometry.end(), bytes, bytes + size_t(count) * stride);
    motion.resize(motion.size() + count);
    auto* delta = motion.data() + cmd.motion_offset;
    if (batch) {
        for (unsigned i = 0; i < count; i += 6)
            record_shape(batch[i / 6], cmd.pipeline, bytes + i * stride, 6, stride, delta + i);
    } else
        record_shape(owner, cmd.pipeline, bytes, count, stride, delta);
}
void preserve_texture(Texture* image) {
    if (!recording)
        return;
    Texture* before_write = nullptr;
    for (auto& c : commands) {
        if (c.pipeline.image != image)
            continue;
        if (!before_write) {
            before_write = create_texture(image->width, image->height, image->format);
            copy_surface(image, before_write);
        }
        ++before_write->references;
        c.pipeline.image = before_write;
        gfx_release_texture(image);
    }
    if (before_write)
        gfx_release_texture(before_write);
}
} // namespace

void forget(const AnmVm* vm) {
    if (tracking.load(std::memory_order_relaxed)) {
        std::lock_guard lock(reused_lock);
        reused.push_back(vm);
    }
}
void discontinuous_move(const AnmVm* vm) {
    if (!vm || !tracking.load(std::memory_order_relaxed))
        return;
    forget(vm);
    for (auto* child = vm->child_head; child; child = child->sibling_next)
        discontinuous_move(child);
}
void begin(bool capture, bool discontinuity) {
    recording = false;
    if (!capture && !tracking.load(std::memory_order_relaxed))
        return;
    tracking.store(capture, std::memory_order_relaxed);
    clear_commands();
    {
        std::lock_guard lock(reused_lock);
        for (auto vm : reused)
            history.erase(vm);
        reused.clear();
    }
    if (discontinuity || !capture)
        history.clear();
    if (!capture) {
        clear_targets();
        return;
    }
    ++tick;
    std::erase_if(history, [](const auto& item) { return item.second.tick + 1 != tick; });
    std::erase_if(depth_copies, [](const auto& item) {
        if (item.second.tick + 1 == tick)
            return false;
        release_depth_pair(item.first, item.second);
        return true;
    });
    if (!geometry_vbo) {
        pGenBuffers(1, &geometry_vbo);
        pGenBuffers(1, &motion_vbo);
        weight_uniform = pGetUniformLocation(program, "previousWeight");
    }
    for (int i = 0; i < 3; ++i) {
        if (!base[i]) {
            const auto* source = original(i);
            base[i] = create_texture(source->width, source->height, source->format);
            work[i] = create_texture(source->width, source->height, source->format);
        }
        copy_surface(original(i), base[i]);
    }
    bind_scene();
    recording = true;
}
void end() {
    if (!recording)
        return;
    recording = false;
    pBindBuffer(GL_ARRAY_BUFFER, geometry_vbo);
    pBufferData(GL_ARRAY_BUFFER, geometry.size(), geometry.data(), GL_STREAM_DRAW);
    pBindBuffer(GL_ARRAY_BUFFER, motion_vbo);
    pBufferData(GL_ARRAY_BUFFER, motion.size() * sizeof(Point), motion.data(), GL_STREAM_DRAW);
}
bool interpolate(float alpha) {
    if (commands.empty() || recording)
        return false;
    Pipeline saved;
    saved.read();
    for (int i = 0; i < 3; ++i)
        copy_surface(base[i], work[i]);
    for (auto& [key, d] : depth_copies)
        if (d.tick == tick)
            copy_surface(base[0], work[0], d.base, d.work);
    // The Launcher predicts from the current tick by at most one logic frame.
    previous_weight = -alpha;
    for (const Command& c : commands) {
        c.pipeline.apply();
        draw_target = work_image(draw_target);
        bound_texture = work_image(bound_texture);
        if (depth_surface)
            depth_surface = depth_copies.at(depth_surface).work;
        if (c.clear_flags)
            gfx_clear_surface(c.clear_flags, c.color, c.depth);
        else {
            replaying = &c;
            gfx_draw_vertices(c.primitive, c.count, nullptr, c.stride);
            replaying = nullptr;
        }
    }
    blit_window(work[0]);
    saved.apply();
    bind_scene();
    return true;
}
} // namespace web_presentation
#endif
void gfx_present() {
#ifdef __EMSCRIPTEN__
    if (SDL_GL_SwapWindow(platform_sdl_window()))
        EM_ASM({ Module['th18Presented']?.(); });
#else
    SDL_GL_SwapWindow(platform_sdl_window());
#endif
}
bool gfx_raster_wait() {return raster_wait;}
bool gfx_present_interval_one() {return interval_one;}
void gfx_wait_vblank() {} // SDL swap interval owns the portable presentation wait.
float gfx_render_scale() {return render_scale;}
void* gfx_native_window() {return window_handle;}

void gfx_set_render_state(GfxRenderState state,uint32_t value) {render_state[state]=value;}
void gfx_get_render_state(GfxRenderState state,uint32_t* value) {*value=render_state[state];}
void gfx_set_texture_stage(GfxTextureStage state,uint32_t value) {texture_stage[state]=value;}
void gfx_set_sampler_state(GfxSamplerState state,uint32_t value) {sampler[state]=value;}
void gfx_get_sampler_state(GfxSamplerState state,uint32_t* value) {*value=sampler[state];}
void gfx_set_transform(GfxTransform state,const GfxMatrix* value) {transforms[state]=*value;}
void gfx_get_transform(GfxTransform state,GfxMatrix* value) {*value=transforms[state];}
void gfx_set_viewport(const GfxViewport* value) {viewport=*value;}
void gfx_get_viewport(GfxViewport* value) {*value=viewport;}
void gfx_set_scissor(const GfxRect* value) {scissor=*value;}
void gfx_set_vertex_format(uint32_t value) {vertex_format=value;}
void* gfx_anm_target(int index) { return &layer_textures[index]; }
void gfx_set_texture(const void* handle) {
    auto* texture = handle == gfx_anm_target(0) ? layer_textures[0] :
                    handle == gfx_anm_target(1) ? layer_textures[1] : static_cast<Texture*>(const_cast<void*>(handle));
    if(texture)++texture->references;
    if(bound_texture)gfx_release_texture(bound_texture);
    bound_texture=texture;
}
void gfx_release_texture(void* handle) {
    if (handle == gfx_anm_target(0) || handle == gfx_anm_target(1)) return;
    auto* texture=static_cast<Texture*>(handle);
    if(--texture->references)return;
    if(texture->framebuffer)pDeleteFramebuffers(1,&texture->framebuffer);
    glDeleteTextures(1,&texture->id);delete texture;
}
void* gfx_create_depth_surface(uint32_t width,uint32_t height) {
    auto* depth=new Depth;
    pGenRenderbuffers(1,&depth->id);pBindRenderbuffer(GL_RENDERBUFFER,depth->id);
    pRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT16,width,height);
    return depth;
}
void* gfx_get_depth_surface() {if(depth_surface)++depth_surface->references;return depth_surface;}
void gfx_set_depth_surface(void* handle) {
    auto* depth=static_cast<Depth*>(handle);
    if(depth)++depth->references;
    if(depth_surface)gfx_release_depth_surface(depth_surface);
    depth_surface=depth;
}
void gfx_release_depth_surface(void* handle) {
    auto* depth=static_cast<Depth*>(handle);
    if(--depth->references)return;
    pDeleteRenderbuffers(1,&depth->id);delete depth;
}

void gfx_clear_surface(uint32_t flags,uint32_t color,float depth) {
#ifdef __EMSCRIPTEN__
    if(web_presentation::recording) {
        auto& c=web_presentation::record_state();
        c.clear_flags=flags;c.color=color;c.depth=depth;
    }
#endif
    bind_scene();glEnable(GL_SCISSOR_TEST);
    GfxRect area{int32_t(viewport.X),int32_t(viewport.Y),int32_t(viewport.X+viewport.Width),int32_t(viewport.Y+viewport.Height)};
    if(render_state[GfxScissor]) {
        area.left=std::max(area.left,scissor.left);area.top=std::max(area.top,scissor.top);
        area.right=std::min(area.right,scissor.right);area.bottom=std::min(area.bottom,scissor.bottom);
    }
    glScissor(area.left,area.top,area.right-area.left,area.bottom-area.top);
    glDepthMask(GL_TRUE);
#ifdef __EMSCRIPTEN__
    glClearDepthf(depth);
#else
    glClearDepth(depth);
#endif
    glClearColor(float(color>>16&255)/255,float(color>>8&255)/255,float(color&255)/255,float(color>>24)/255);
    glClear((flags&GfxClearColor?GL_COLOR_BUFFER_BIT:0)|(flags&GfxClearDepth?GL_DEPTH_BUFFER_BIT:0));
}

void gfx_clear_area(const GfxRect& area, uint32_t flags, uint32_t color) {
    auto previous = viewport;
    viewport = {uint32_t(area.left), uint32_t(area.top), uint32_t(area.right - area.left),
                uint32_t(area.bottom - area.top), 0, 1};
    gfx_clear_surface(flags, color, 1);
    viewport = previous;
}

void gfx_draw_vertices(GfxPrimitive type,uint32_t count,const void* data,uint32_t stride) {
    const uint32_t vertex_count=type==GfxTriangles?count*3:type==GfxLineStrip?count+1:count+2;
#ifdef __EMSCRIPTEN__
    if(web_presentation::recording)web_presentation::record_draw(type,count,data,stride,vertex_count);
#endif
    bind_scene();glViewport(viewport.X,viewport.Y,viewport.Width,viewport.Height);
#ifdef __EMSCRIPTEN__
    glDepthRangef(viewport.MinZ,viewport.MaxZ);
#else
    glDepthRange(viewport.MinZ,viewport.MaxZ);
#endif
    enable(GL_SCISSOR_TEST,render_state[GfxScissor]!=0);
    glScissor(scissor.left,scissor.top,scissor.right-scissor.left,scissor.bottom-scissor.top);
    enable(GL_DEPTH_TEST,render_state[GfxDepthTest]!=0);
    glDepthMask(render_state[GfxDepthWrite]?GL_TRUE:GL_FALSE);
    glDepthFunc(GL_NEVER+render_state[GfxDepthCompare]-1);
    glDisable(GL_CULL_FACE);
    enable(GL_BLEND,render_state[GfxBlend]!=0);
    const bool separate=render_state[GfxSeparateAlphaBlend]!=0;
    pBlendFuncSeparate(blend_factor(render_state[GfxSourceBlend]),blend_factor(render_state[GfxDestinationBlend]),
        blend_factor(render_state[separate?GfxSourceAlphaBlend:GfxSourceBlend]),
        blend_factor(render_state[separate?GfxDestinationAlphaBlend:GfxDestinationBlend]));
    pBlendEquationSeparate(blend_operation(render_state[GfxBlendOperation]),
        blend_operation(render_state[separate?GfxAlphaBlendOperation:GfxBlendOperation]));
    glBindTexture(GL_TEXTURE_2D,bound_texture?bound_texture->id:0);
    if(bound_texture) {
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,sampler[GfxMinFilter]==GfxPoint?GL_NEAREST:GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,sampler[GfxMagFilter]==GfxPoint?GL_NEAREST:GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,texture_address(sampler[GfxAddressU]));
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,texture_address(sampler[GfxAddressV]));
    }
    pUseProgram(program);
    pUniformMatrix4fv(uniforms[World],1,GL_FALSE,&transforms[GfxWorld]._11);
    pUniformMatrix4fv(uniforms[View],1,GL_FALSE,&transforms[GfxView]._11);
    pUniformMatrix4fv(uniforms[Projection],1,GL_FALSE,&transforms[GfxProjection]._11);
    pUniformMatrix4fv(uniforms[TextureMatrix],1,GL_FALSE,&transforms[GfxTextureMatrix]._11);
    pUniform4f(uniforms[Viewport],float(viewport.X),float(viewport.Y),float(viewport.Width),float(viewport.Height));
    const bool screen=(vertex_format&GfxPositionMask)==GfxScreenPosition;
    pUniform1i(uniforms[Transformed],screen);
    pUniform1i(uniforms[TextureTransform],texture_stage[GfxTextureTransform]==GfxTextureCoordinates2);
    pUniform1i(uniforms[FogEnabled],render_state[GfxFog]!=0);
    pUniform1i(uniforms[FogRange],render_state[GfxRangeFog]!=0);
    pUniform1f(uniforms[FogStart],as_float(render_state[GfxFogStart]));
    pUniform1f(uniforms[FogEnd],as_float(render_state[GfxFogEnd]));
    color_uniform(FogColor,render_state[GfxFogColor]);color_uniform(Factor,render_state[GfxTextureFactor]);
    pUniform1i(uniforms[HasTexture],bound_texture!=nullptr);
    pUniform1i(uniforms[ColorOp],texture_stage[GfxColorOperation]);
    pUniform1i(uniforms[ColorArg1],texture_stage[GfxColorArgument1]);
    pUniform1i(uniforms[ColorArg2],texture_stage[GfxColorArgument2]);
    pUniform1i(uniforms[AlphaOp],texture_stage[GfxAlphaOperation]);
    pUniform1i(uniforms[AlphaArg1],texture_stage[GfxAlphaArgument1]);
    pUniform1i(uniforms[AlphaArg2],texture_stage[GfxAlphaArgument2]);
    pUniform1i(uniforms[AlphaTest],render_state[GfxAlphaTest]!=0);
    pUniform1f(uniforms[AlphaRef],float(render_state[GfxAlphaReference]));
    const GLenum topologies[]={0,GL_POINTS,GL_LINES,GL_LINE_STRIP,GL_TRIANGLES,GL_TRIANGLE_STRIP,GL_TRIANGLE_FAN};
    uintptr_t base=0;
    pBindVertexArray(vertex_array);
#ifdef __EMSCRIPTEN__
    if(const auto* cmd=web_presentation::replaying) {
        pBindBuffer(GL_ARRAY_BUFFER,web_presentation::motion_vbo);
        pEnableVertexAttribArray(3);
        pVertexAttribPointer(3,2,GL_FLOAT,GL_FALSE,0,reinterpret_cast<void*>(cmd->motion_offset*sizeof(web_presentation::Point)));
        pUniform1f(web_presentation::weight_uniform,web_presentation::previous_weight);
        pBindBuffer(GL_ARRAY_BUFFER,web_presentation::geometry_vbo);
        base=cmd->data_offset;
    } else
#endif
    {
#ifdef __EMSCRIPTEN__
        pDisableVertexAttribArray(3);
        pVertexAttrib4f(3,0,0,0,1);
#endif
        pBindBuffer(GL_ARRAY_BUFFER,vertices);
        pBufferData(GL_ARRAY_BUFFER,vertex_count*stride,data,GL_STREAM_DRAW);
    }
    pEnableVertexAttribArray(0);pVertexAttribPointer(0,screen?4:3,GL_FLOAT,GL_FALSE,stride,reinterpret_cast<void*>(base));
    uintptr_t offset=base+(screen?16:12);
    if(vertex_format&GfxVertexColor) {
        pEnableVertexAttribArray(1);pVertexAttribPointer(1,4,GL_UNSIGNED_BYTE,GL_TRUE,stride,reinterpret_cast<void*>(offset));offset+=4;
    } else {pDisableVertexAttribArray(1);pVertexAttrib4f(1,1,1,1,1);}
    if(vertex_format&GfxTextureCoordinates) {
        pEnableVertexAttribArray(2);pVertexAttribPointer(2,2,GL_FLOAT,GL_FALSE,stride,reinterpret_cast<void*>(offset));
    } else {pDisableVertexAttribArray(2);pVertexAttrib4f(2,0,0,0,1);}
    glDrawArrays(topologies[type],0,vertex_count);
}

int32_t gfx_read_scene(uint32_t* pixels,uint32_t& width,uint32_t& height) {
    width=scene->width;height=scene->height;
    pBindFramebuffer(GL_READ_FRAMEBUFFER,framebuffer(scene));
    read_pixels(0,0,width,height,pixels);
    return 0;
}

void gfx_copy_scene_texture(void* handle,const GfxRect& destination,const GfxRect& source,bool opaque) {
    auto* texture=static_cast<Texture*>(handle);
#ifdef __EMSCRIPTEN__
    web_presentation::preserve_texture(texture);
#endif
    const int source_width=source.right-source.left,source_height=source.bottom-source.top;
    const int width=destination.right-destination.left,height=destination.bottom-destination.top;
    std::vector<uint32_t> input(size_t(source_width)*source_height),output(size_t(width)*height);
    pBindFramebuffer(GL_READ_FRAMEBUFFER,framebuffer(opaque && gfx_game_surfaces_prepared() ? layer_textures[1] : scene));
    read_pixels(source.left,source.top,source_width,source_height,input.data());
    for(int y=0;y<height;++y)for(int x=0;x<width;++x) {
        // D3DX_FILTER_POINT maps the destination's integer coordinate; GL's
        // blit uses pixel centres and selects different texels when scaling.
        uint32_t pixel=input[size_t(y*source_height/height)*source_width+x*source_width/width];
        if(opaque)pixel|=0xff000000u;
        if(texture->format==GfxArgb4444)pixel=((pixel>>4)&0x0f0f0f0f)*17u;
        output[size_t(y)*width+x]=pixel;
    }
    glBindTexture(GL_TEXTURE_2D,texture->id);
    write_pixels(texture->format,destination.left,destination.top,width,height,output.data());
    bind_scene();
}
void gfx_set_layer_target(int index) {
    anm_flush_batch();
    gfx_set_texture(nullptr);
    draw_target = index < 0 ? scene : layer_textures[index];
    bind_scene();
    viewport = {0, 0, uint32_t(scene->width), uint32_t(scene->height), 0, 1};
}

namespace {
struct PixelLayout {GfxPixelFormat format;int bytes;};
const PixelLayout layouts[]={{GfxUnknownFormat,0},{GfxArgb8888,4},{GfxUnknownFormat,0},
    {GfxRgb565,2},{GfxUnknownFormat,0},{GfxArgb4444,2},{GfxUnknownFormat,0},{GfxGray8,1}};

uint32_t unpack_pixel(const uint8_t* input,GfxPixelFormat format) {
    if(format==GfxArgb8888) {uint32_t value;std::memcpy(&value,input,4);return value;}
    if(format==GfxGray8)return 0xff000000u|uint32_t(*input)*0x010101u;
    uint16_t value;std::memcpy(&value,input,2);
    if(format==GfxArgb4444)
        return ((uint32_t(value>>12)<<24)|((value>>8&15)<<16)|((value>>4&15)<<8)|(value&15))*17u;
    const uint32_t r=value>>11,g=value>>5&63,b=value&31;
    return 0xff000000u|((r<<3|r>>2)<<16)|((g<<2|g>>4)<<8)|(b<<3|b>>2);
}
void pack_pixel(uint8_t* output,GfxPixelFormat format,uint32_t value) {
    if(format==GfxArgb8888) {std::memcpy(output,&value,4);return;}
    if(format==GfxGray8){*output=uint8_t(value>>16);return;}
    const uint16_t packed=format==GfxArgb4444?
        uint16_t((value>>16&0xf000)|(value>>12&0xf00)|(value>>8&0xf0)|(value>>4&15)):
        uint16_t((value>>8&0xf800)|(value>>5&0x7e0)|(value>>3&31));
    std::memcpy(output,&packed,2);
}
std::vector<uint32_t> expand_pixels(const uint8_t* data,int width,int height,PixelLayout layout) {
    std::vector<uint32_t> result(size_t(width)*height);
    for(size_t i=0;i<result.size();++i)result[i]=unpack_pixel(data+i*layout.bytes,layout.format);
    return result;
}
std::vector<uint8_t> decode_image(const void* data,size_t size,PixelLayout layout,int& width,int& height) {
    int channels;
    uint8_t* decoded=stbi_load_from_memory(static_cast<const stbi_uc*>(data),int(size),&width,&height,&channels,4);
    if(!decoded)return {};
    std::vector<uint8_t> result(size_t(width)*height*layout.bytes);
    for(int i=0;i<width*height;++i) {
        const auto* pixel=decoded+i*4;
        const uint32_t color=uint32_t(pixel[3])<<24|uint32_t(pixel[0])<<16|uint32_t(pixel[1])<<8|pixel[2];
        pack_pixel(result.data()+i*layout.bytes,layout.format,color);
    }
    stbi_image_free(decoded);
    return result;
}

struct Weight {int destination;float value;};
std::vector<std::vector<Weight>> triangle_weights(int source,int destination) {
    // Integrate the two linear halves of each source pixel's tent over each
    // destination cell. MIRROR_U/V extend the edge pixel, rather than wrapping.
    std::vector<std::vector<Weight>> result(source);
    const float scale=float(destination)/source,half_step=0.5f/scale;
    for(int sample=0;sample<source;++sample) {
        for(int half=0;half<2;++half) {
            const float origin=float(sample+half)-0.5f;
            const float lower=std::max(0.0f,origin*scale),upper=std::min(float(destination),(origin+1)*scale);
            for(int pixel=int(std::floor(lower));pixel<upper;++pixel) {
                const float start=std::max(float(pixel),lower),end=std::min(float(pixel+1),upper);
                float slope=origin<0?1.0f:origin+1>=source?0.0f:(end+start)*half_step-origin;
                if(half)slope=1-slope;
                const float weight=(end-start)*slope;
                auto& weights=result[sample];
                if(!weights.empty()&&weights.back().destination==pixel)weights.back().value+=weight;
                else weights.push_back({pixel,weight});
            }
        }
        auto& weights=result[sample];
        weights.erase(std::remove_if(weights.begin(),weights.end(),[](const Weight& w){return w.value<=0.00001f;}),weights.end());
    }
    return result;
}

std::vector<uint8_t> crop_image(const uint8_t* input,int source_width,
                               const GfxRect& source,int width,int height,PixelLayout layout,bool triangle) {
    std::vector<uint8_t> output(size_t(width)*height*layout.bytes);
    const int source_w=source.right-source.left,source_h=source.bottom-source.top;
    if(!triangle) {
        // D3DX_FILTER_NONE copies without rescaling and clears the unused area.
        for(int y=0;y<std::min(height,source_h);++y)
            std::memcpy(output.data()+size_t(y)*width*layout.bytes,
                input+(size_t(y+source.top)*source_width+source.left)*layout.bytes,
                size_t(std::min(width,source_w))*layout.bytes);
        return output;
    }
    auto horizontal=triangle_weights(source_w,width),vertical=triangle_weights(source_h,height);
    std::vector<float> accumulated(size_t(width)*height*4);
    const int masks[4]={layout.format==GfxRgb565?31:layout.format==GfxArgb4444?15:255,
        layout.format==GfxRgb565?63:layout.format==GfxArgb4444?15:255,
        layout.format==GfxRgb565?31:layout.format==GfxArgb4444?15:255,
        layout.format==GfxArgb4444?15:255};
    for(int sy=0;sy<source_h;++sy)for(int sx=0;sx<source_w;++sx) {
        const uint8_t* input_pixel=input+(size_t(sy+source.top)*source_width+sx+source.left)*layout.bytes;
        uint32_t packed=0;std::memcpy(&packed,input_pixel,layout.bytes);
        float channels[4];
        for(int c=0;c<4;++c) {
            const int shift=layout.format==GfxArgb4444?c*4:
                layout.format==GfxRgb565?(c==0?0:c==1?5:11):c*8;
            const int level=(layout.format==GfxRgb565||layout.format==GfxGray8)&&c==3?255:
                layout.format==GfxGray8?packed&255:(packed>>shift)&masks[c];
            channels[c]=level*(1.0f/masks[c]);
        }
        for(const auto& wy:vertical[sy])for(const auto& wx:horizontal[sx]) {
            float* target=accumulated.data()+(size_t(wy.destination)*width+wx.destination)*4;
            const float weight=wx.value*wy.value;
            for(int c=0;c<4;++c)target[c]+=channels[c]*weight;
        }
    }
    for(int i=0;i<width*height;++i) {
        uint32_t color=0;
        for(int c=0;c<4;++c) {
            const int level=std::clamp(int(double(accumulated[size_t(i)*4+c])*masks[c]+0.5),0,masks[c]);
            color|=uint32_t((level*255+masks[c]/2)/masks[c])<<(c*8);
        }
        pack_pixel(output.data()+size_t(i)*layout.bytes,layout.format,color);
    }
    return output;
}
}

int32_t gfx_upload_anm_segment(const AnmSegment& segment,void*& handle) {
    const auto& header=*segment.header;
    const PixelLayout layout=layouts[header.format];
    int width=header.width,height=header.height;
    std::vector<uint8_t> pixels;
    if(!header.has_data&&segment.name[0]!='@') {
        int source_width,source_height;
        auto source=decode_image(segment.external_data,segment.external_size,layout,source_width,source_height);
        if(source.empty()){storage_log("anm: image upload failed %s",segment.name);return -1;}
        gfx_fill_transparent_rgb(source.data(),source_width,source_height,source_width*layout.bytes,layout.format);
        const bool low_res=header.low_res_scale&&render_scale<2;
        if(low_res){width=int(width*render_scale*0.5f);height=int(height*render_scale*0.5f);}
        if(source_width!=header.width||source_height!=header.height||low_res) {
            const int32_t x=int16_t(header.x),y=int16_t(header.y);
            const GfxRect source_rect{x,y,std::min<int32_t>(source_width,x+header.width),std::min<int32_t>(source_height,y+header.height)};
            pixels=crop_image(source.data(),source_width,source_rect,width,height,layout,low_res);
        } else pixels=std::move(source);
        gfx_fill_transparent_rgb(pixels.data(),width,height,width*layout.bytes,layout.format);
    } else {
        const auto* thtx = reinterpret_cast<const AnmThxHeader*>(segment.thtx);
        const bool shrink = thtx && header.low_res_scale && render_scale < 2.0f;
        const auto size = [=](int length) { return shrink ? int(length * render_scale * 0.5f) : length; };
        width = size(header.width);
        height = size(header.height);
        pixels.resize(size_t(width) * height * layout.bytes);
        if (thtx) {
            const uint8_t* source = thtx->data;
            std::vector<uint8_t> reduced;
            const int tile_width = size(thtx->width), tile_height = size(thtx->height);
            if (shrink) {
                // TH18 4864d4: D3DX_FILTER_TRIANGLE | MIRROR_U | MIRROR_V.
                const GfxRect area{0, 0, thtx->width, thtx->height};
                reduced = crop_image(source, thtx->width, area, tile_width, tile_height, layout, true);
                source = reduced.data();
            }
            const size_t row_bytes = size_t(tile_width) * layout.bytes;
            for (int y = 0; y < tile_height; ++y)
                std::memcpy(pixels.data() + size_t(y) * width * layout.bytes, source + y * row_bytes, row_bytes);
        }
    }
    auto expanded=expand_pixels(pixels.data(),width,height,layout);
    handle=create_texture(width,height,layout.format,expanded.data());
    return 0;
}

void gfx_load_texture_image(void* handle,const void* data,size_t size) {
    auto* texture=static_cast<Texture*>(handle);
#ifdef __EMSCRIPTEN__
    web_presentation::preserve_texture(texture);
#endif
    const PixelLayout layout{texture->format,texture->format==GfxArgb8888?4:texture->format==GfxGray8?1:2};
    int width,height;auto pixels=decode_image(data,size,layout,width,height);
    const GfxRect source{0,0,width,height};
    pixels=crop_image(pixels.data(),width,source,texture->width,texture->height,layout,false);
    gfx_fill_transparent_rgb(pixels.data(),texture->width,texture->height,texture->width*layout.bytes,layout.format);
    auto expanded=expand_pixels(pixels.data(),texture->width,texture->height,layout);
    glBindTexture(GL_TEXTURE_2D,texture->id);
    write_pixels(texture->format,0,0,texture->width,texture->height,expanded.data());
}
void gfx_clear_texture(void* handle) {
    auto* texture=static_cast<Texture*>(handle);
#ifdef __EMSCRIPTEN__
    web_presentation::preserve_texture(texture);
#endif
    std::vector<uint32_t> zeros(size_t(texture->width)*texture->height,0u);
    glBindTexture(GL_TEXTURE_2D,texture->id);
    write_pixels(texture->format,0,0,texture->width,texture->height,zeros.data());
}
void gfx_texture_size(const void* handle,uint32_t& width,uint32_t& height) {
    const auto* texture=static_cast<const Texture*>(handle);width=texture->width;height=texture->height;
}
void* gfx_create_text_texture(int width,int height) {return create_texture(width,height,GfxArgb4444);}
void gfx_write_text_texture(const void* handle,const float* uv,const uint16_t* pixels,int stride) {
    const auto* texture=static_cast<const Texture*>(handle);
#ifdef __EMSCRIPTEN__
    web_presentation::preserve_texture(const_cast<Texture*>(texture));
#endif
    const int x=int(uv[0]*texture->width),y=int(uv[1]*texture->height);
    const int width=int(uv[6]*texture->width)-x,height=int(uv[7]*texture->height)-y;
    std::vector<uint32_t> expanded(size_t(width)*height);
    for(int row=0;row<height;++row)for(int column=0;column<width;++column)
        expanded[size_t(row)*width+column]=unpack_pixel(reinterpret_cast<const uint8_t*>(pixels+row*stride+column),GfxArgb4444);
    glBindTexture(GL_TEXTURE_2D,texture->id);
    write_pixels(texture->format,x,y,width,height,expanded.data());
}
